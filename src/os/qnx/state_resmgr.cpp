// /dev/clearview: the gate's state as a QNX resource manager.
//
//   /dev/clearview/state   binary GateState. read() blocks until the state is
//                          newer than the last one this open() saw, so the voice
//                          and the monitor wake on change with no polling.
//                          O_NONBLOCK returns the current state at once.
//   /dev/clearview/status  one line of text, then EOF:  cat /dev/clearview/status
//
// Runs on its own thread inside cv-gate. The gate thread publishes; this
// thread serves opens and reads at the clients' priority (normal resmgr
// priority inheritance), so a slow display cannot slow the gate.
// Built and run on QNX 8.0 (QEMU quick-start image).
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/resmgr.h>
#include <unistd.h>
#include <secpol/secpol.h>

#include <atomic>

#include <algorithm>
#include <string>
#include <vector>

#include "../../core/gate.h"
#include "../platform.h"
#include "qnx_ids.h"

namespace clearview::platform {

namespace {

struct Waiter {
    rcvid_t rcvid;
    iofunc_ocb_t* ocb;
    // Who was blocked on it: publish() replies only if the rcvid still names this client.
    pid_t pid;
    int32_t tid;
    int32_t scoid;
    int32_t coid;
};

// True if `w.rcvid` is still the read we parked (not retired, not reused by another client).
bool still_waiting(const Waiter& w) {
    struct _msg_info now {};
    return MsgInfo(w.rcvid, &now) != -1 && now.pid == w.pid && now.tid == w.tid && now.scoid == w.scoid &&
           now.coid == w.coid;
}

struct Server {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;  // QNX mutexes inherit priority by default
    GateState state;
    std::vector<Waiter> waiters;
    iofunc_attr_t state_attr, status_attr;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_funcs;
    dispatch_t* dpp = nullptr;
};

Server g_srv;

// The reader's security type, looked up in serve() before the first open can arrive.
// Its policy rule lets it connect to cv_gate_t, which covers this resmgr's channel as
// well as the reading channel, and secpolcompile refuses a relabelled /dev/clearview
// (see clearview.secpol). So the split is made here, on the kernel-stamped client type:
// a cv_reader_t open gets EPERM. With no policy (SECPOL_INVALID_TYPE) every process
// shares one type; then nothing is refused.
std::atomic<uint32_t> g_reader_type{SECPOL_INVALID_TYPE};

int io_open(resmgr_context_t* ctp, io_open_t* msg, RESMGR_HANDLE_T* handle, void* extra) {
    const uint32_t rt = g_reader_type.load(std::memory_order_relaxed);
    if (rt != SECPOL_INVALID_TYPE && rt != secpol_type_id() && ctp->info.type_id == rt) return EPERM;
    return iofunc_open_default(ctp, msg, handle, extra);
}

std::string status_line(const GateState& s) {
    char b[256];
    std::string missing;
    for (int c = 0; c < kNumCriteria; ++c)
        if (s.missing_mask & (1u << c)) {
            if (!missing.empty()) missing += ",";
            missing += criterion_name(c);
        }
    snprintf(b, sizeof b, "mode=%s blind=\"%s\" missing=\"%s\" intent=%d degraded=%d frame=%llu late=%u timeouts=%u\n",
             mode_name(s.mode), blind_reason_text(s.blind), missing.c_str(), static_cast<int>(s.intent),
             s.degraded ? 1 : 0, static_cast<unsigned long long>(s.frame_seq), s.late_readings, s.timeouts);
    return b;
}

int io_read(resmgr_context_t* ctp, io_read_t* msg, iofunc_ocb_t* ocb) {
    int nonblock = 0;
    int status = iofunc_read_verify(ctp, msg, ocb, &nonblock);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    pthread_mutex_lock(&g_srv.lock);
    if (ocb->attr == &g_srv.status_attr) {
        // Text: one line per open, then EOF.
        const std::string line = status_line(g_srv.state);
        pthread_mutex_unlock(&g_srv.lock);
        const off_t off = ocb->offset;
        if (off >= static_cast<off_t>(line.size())) {
            _IO_SET_READ_NBYTES(ctp, 0);
            return EOK;
        }
        const size_t n = std::min(static_cast<size_t>(msg->i.nbytes), line.size() - static_cast<size_t>(off));
        MsgReply(ctp->rcvid, static_cast<long>(n), line.data() + off, n);
        ocb->offset += static_cast<off_t>(n);
        return _RESMGR_NOREPLY;
    }

    // Binary state. ocb->offset holds the last state seq this open() was given.
    if (msg->i.nbytes < sizeof(GateState)) {
        pthread_mutex_unlock(&g_srv.lock);
        return EINVAL;
    }
    if (g_srv.state.seq > static_cast<uint64_t>(ocb->offset) || nonblock) {
        GateState copy = g_srv.state;
        ocb->offset = static_cast<off_t>(copy.seq);
        pthread_mutex_unlock(&g_srv.lock);
        MsgReply(ctp->rcvid, sizeof copy, &copy, sizeof copy);
        return _RESMGR_NOREPLY;
    }
    g_srv.waiters.push_back({ctp->rcvid, ocb, ctp->info.pid, ctp->info.tid, ctp->info.scoid, ctp->info.coid});
    pthread_mutex_unlock(&g_srv.lock);
    return _RESMGR_NOREPLY;
}

int io_close_ocb(resmgr_context_t* ctp, void* reserved, iofunc_ocb_t* ocb) {
    pthread_mutex_lock(&g_srv.lock);
    for (size_t i = 0; i < g_srv.waiters.size();) {
        if (g_srv.waiters[i].ocb == ocb) {
            MsgError(g_srv.waiters[i].rcvid, EBADF);
            g_srv.waiters.erase(g_srv.waiters.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
    pthread_mutex_unlock(&g_srv.lock);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

void* serve_loop(void*) {
    dispatch_context_t* ctp = dispatch_context_alloc(g_srv.dpp);
    for (;;) {
        ctp = dispatch_block(ctp);
        if (!ctp) continue;
        dispatch_handler(ctp);
    }
    return nullptr;
}

class QnxStateBoard : public StateBoard {
public:
    ~QnxStateBoard() override {
        if (fd_ >= 0) close(fd_);
        if (fd_nb_ >= 0) close(fd_nb_);
    }

    bool serve(std::string* err) override {
        // Our own channel, WITHOUT _NTO_CHF_UNBLOCK (dispatch_create() sets it). With it,
        // a client whose read timed out stays REPLY-blocked until the server answers the
        // unblock pulse; on QEMU a SIGSTOPped gate held cv-state, and so the monitor, on
        // the last "established" state for 2.2 s, until HAM killed the gate. Without it,
        // the client's TimerTimeout returns at once and the monitor shows "gate offline".
        // A waiter that timed out leaves its rcvid in `waiters`. The QNX 8.0 kernel retires
        // that rcvid when it releases the client: MsgReply on it fails with ESRCH and never
        // reaches a later message, even the same thread's next send on the same connection
        // (tools/qemu/cv_rcvid_probe.c: 5,000 rounds, measurements/qnx/qemu/hardening/rcvid-probe.txt).
        // Belt and braces: publish() checks each waiter with MsgInfo (same pid, tid, scoid,
        // coid as when it parked) before replying, and drops every waiter after one pass.
        g_reader_type.store(secpol_get_type_id(nullptr, "cv_reader_t"), std::memory_order_relaxed);
        const int chid = ChannelCreate(_NTO_CHF_DISCONNECT);
        g_srv.dpp = chid == -1 ? nullptr : dispatch_create_channel(chid, 0);
        if (!g_srv.dpp) {
            if (err) *err = "dispatch_create failed";
            return false;
        }
        iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_srv.connect_funcs, _RESMGR_IO_NFUNCS, &g_srv.io_funcs);
        g_srv.connect_funcs.open = io_open;
        g_srv.io_funcs.read = io_read;
        g_srv.io_funcs.close_ocb = io_close_ocb;
        // 0444: anyone allowed by the security policy may read; nobody may write.
        iofunc_attr_init(&g_srv.state_attr, S_IFCHR | 0444, nullptr, nullptr);
        iofunc_attr_init(&g_srv.status_attr, S_IFCHR | 0444, nullptr, nullptr);
        resmgr_attr_t rattr{};
        rattr.nparts_max = 1;
        rattr.msg_max_size = 2048;
        if (resmgr_attach(g_srv.dpp, &rattr, kStatePath, _FTYPE_ANY, 0, &g_srv.connect_funcs, &g_srv.io_funcs,
                          &g_srv.state_attr) == -1 ||
            resmgr_attach(g_srv.dpp, &rattr, kStatusPath, _FTYPE_ANY, 0, &g_srv.connect_funcs, &g_srv.io_funcs,
                          &g_srv.status_attr) == -1) {
            if (err) *err = std::string("resmgr_attach: ") + strerror(errno);
            return false;
        }
        pthread_attr_t ta;
        pthread_attr_init(&ta);
        pthread_attr_setdetachstate(&ta, PTHREAD_CREATE_DETACHED);
        // Normal priority; replies to clients inherit theirs. Explicit so it
        // does not inherit the gate thread's SCHED_FIFO 40.
        pthread_attr_setinheritsched(&ta, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&ta, SCHED_RR);
        sched_param sp{};
        sp.sched_priority = 10;
        pthread_attr_setschedparam(&ta, &sp);
        pthread_t tid;
        if (pthread_create(&tid, &ta, serve_loop, nullptr) != EOK) {
            if (err) *err = "resmgr thread";
            return false;
        }
        return true;
    }

    void publish(const GateState& s) override {
        pthread_mutex_lock(&g_srv.lock);
        g_srv.state = s;
        for (const Waiter& w : g_srv.waiters) {
            if (!still_waiting(w)) continue;  // its read timed out: the client is gone from it
            w.ocb->offset = static_cast<off_t>(s.seq);
            MsgReply(w.rcvid, sizeof s, &s, sizeof s);
        }
        g_srv.waiters.clear();
        pthread_mutex_unlock(&g_srv.lock);
    }

    bool attach(std::string* err) override {
        fd_ = open(kStatePath, O_RDONLY);
        fd_nb_ = open(kStatePath, O_RDONLY | O_NONBLOCK);
        if (fd_ < 0 || fd_nb_ < 0) {
            if (err) *err = std::string("open ") + kStatePath + ": " + strerror(errno);
            return false;
        }
        return true;
    }

    bool next(GateState& out, uint64_t after_seq, int timeout_ms) override {
        GateState s;
        if (timeout_ms <= 0) {
            if (read(fd_nb_, &s, sizeof s) != static_cast<ssize_t>(sizeof s)) return false;
        } else {
            // Blocks in the resource manager until the gate publishes; bounded by a kernel timeout.
            uint64_t ns = static_cast<uint64_t>(timeout_ms) * 1000000ULL;
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
            if (read(fd_, &s, sizeof s) != static_cast<ssize_t>(sizeof s)) return false;
        }
        if (s.magic != kStateMagic || s.seq <= after_seq) return false;
        out = s;
        return true;
    }

private:
    int fd_ = -1, fd_nb_ = -1;
};

}  // namespace

std::unique_ptr<StateBoard> StateBoard::make() { return std::make_unique<QnxStateBoard>(); }

}  // namespace clearview::platform
