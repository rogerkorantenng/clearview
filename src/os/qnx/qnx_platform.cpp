// QNX 8.0 implementation of the platform seam.
//
// Built with the SDP 8.0 toolchain and run on the x86_64 QEMU quick-start image.
// Every API used is listed in README.md.
//
//   cv-reader --MsgSend--> cv-gate        fixed-priority channel, kernel timeout on receive
//   cv-scope  --pulse----> cv-reader      "frame N is in the ring", never blocks the camera
//   HAM       --pulse----> cv-gate        "the reader died" (set up by cv-ham)
#include <errno.h>
#include <fcntl.h>
#include <ha/ham.h>
#include <secpol/secpol.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iomsg.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/slog2.h>
#include <sys/stat.h>
#include <sys/trace.h>
#include <time.h>
#include <unistd.h>

#include <string>

#include "../platform.h"
#include "qnx_ids.h"

namespace clearview::platform {

int64_t now_ns() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

bool set_realtime(int priority) {
    sched_param sp{};
    sp.sched_priority = priority;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == EOK;
}

// ---- slog2 -----------------------------------------------------------------

static slog2_buffer_t slog_buffer() {
    static slog2_buffer_t buf = [] {
        slog2_buffer_set_config_t cfg{};
        slog2_buffer_t b = nullptr;
        cfg.buffer_set_name = getprogname();
        cfg.num_buffers = 1;
        cfg.verbosity_level = SLOG2_INFO;
        cfg.buffer_config[0].buffer_name = "clearview";
        cfg.buffer_config[0].num_pages = 4;
        if (slog2_register(&cfg, &b, 0) != 0) b = nullptr;
        return b;
    }();
    return buf;
}

static void vlog(int sev, const char* who, const char* fmt, va_list ap) {
    char line[512];
    vsnprintf(line, sizeof line, fmt, ap);
    if (slog2_buffer_t b = slog_buffer()) slog2f(b, 0, static_cast<uint8_t>(sev), "%s: %s", who, line);
    fprintf(stderr, "%s: %s\n", who, line);
}

void log_info(const char* who, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(SLOG2_INFO, who, fmt, ap);
    va_end(ap);
}

void log_error(const char* who, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(SLOG2_ERROR, who, fmt, ap);
    va_end(ap);
}

// ---- tracelogger user events ------------------------------------------------
// Simple user events: class _NTO_TRACE_USER, event = USERFIRST + point.
// They sit in the same .kev as the kernel's own scheduling and IPC events,
// so the System Profiler shows the whole frame-to-warning path on one timeline.

void trace(TracePoint p, uint32_t a, uint32_t b) {
    (void)TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, _NTO_TRACE_USERFIRST + static_cast<int>(p), static_cast<int>(a),
                     static_cast<int>(b));
}

void trace_latency(TracePoint p, uint64_t seq, int64_t latency_ns) {
    unsigned buf[4] = {static_cast<unsigned>(seq), static_cast<unsigned>(seq >> 32),
                       static_cast<unsigned>(static_cast<uint64_t>(latency_ns)),
                       static_cast<unsigned>(static_cast<uint64_t>(latency_ns) >> 32)};
    (void)TraceEvent(_NTO_TRACE_INSERTCUSEREVENT, _NTO_TRACE_USERFIRST + kTraceLatencyBase + static_cast<int>(p), buf,
                     4u);
}

// ---- endpoints ----------------------------------------------------------------
// The gate, the reader and the beat broker publish "pid chid" so peers can
// ConnectAttach() to a channel created with flags name_attach() does not offer
// (_NTO_CHF_FIXED_PRIORITY). The files live in the clearview run directory
// (qnx_ids.h), never in world-writable /dev/shmem, and a reader checks who could
// have written one before trusting it. secpol still decides who may connect.

static std::string endpoint_path(const char* name) {
    const char* dir = getenv("CLEARVIEW_RUN_DIR");
    return std::string(dir && *dir ? dir : kRunDirDefault) + "/" + name;
}

static bool in_my_groups(gid_t g) {
    if (g == getegid()) return true;
    gid_t groups[64];
    const int n = getgroups(64, groups);
    for (int i = 0; i < n; ++i)
        if (groups[i] == g) return true;
    return false;
}

// Directory: root-owned, nobody outside its group may write. Logged once per process.
static bool run_dir_trusted(const std::string& path) {
    const std::string dir = path.substr(0, path.rfind('/'));
    struct stat st {};
    const bool ok = lstat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0 &&
                    (st.st_mode & S_IWOTH) == 0;
    static bool said = false;
    if (!ok && !said) {
        said = true;
        log_error("endpoint", "%s is missing, not root-owned or world-writable: refusing its endpoints", dir.c_str());
    }
    return ok;
}

bool write_endpoint(const char* name, int chid) {
    const std::string path = endpoint_path(name);
    if (!run_dir_trusted(path)) {
        errno = EACCES;
        return false;
    }
    // Write a private temp file, then rename() it over the old one: a peer sees the
    // old endpoint or the new one, never a half-written line.
    const std::string tmp = path + ".new";
    char line[64];
    const int n = snprintf(line, sizeof line, "%d %d\n", static_cast<int>(getpid()), chid);
    (void)unlink(tmp.c_str());
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0640);
    if (fd < 0) return false;
    const bool ok = fchmod(fd, 0640) == 0 && write(fd, line, static_cast<size_t>(n)) == n;
    close(fd);
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        const int e = errno;
        (void)unlink(tmp.c_str());
        errno = e;
        return false;
    }
    return true;
}

bool read_endpoint(const char* name, pid_t* pid, int* chid) {
    const std::string path = endpoint_path(name);
    if (!run_dir_trusted(path)) return false;
    const int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;
    struct stat st {};
    char buf[64] = {0};
    bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & (S_IWGRP | S_IWOTH)) == 0 &&
              in_my_groups(st.st_gid);
    if (ok) ok = read(fd, buf, sizeof buf - 1) > 0;
    close(fd);
    int p = 0, c = 0;
    if (!ok || sscanf(buf, "%d %d", &p, &c) != 2 || p <= 0) return false;
    *pid = p;
    *chid = c;
    return true;
}

namespace {

struct WireReading {
    uint16_t type;  // kMsgReading
    uint16_t subtype;
    uint32_t pad;
    Reading r;
};

union GateBuf {
    GateBuf() : pulse{} {}  // Reading has member initialisers, so the union needs its own constructor
    struct _pulse pulse;
    WireReading msg;
};

class QnxGateServer : public GateServer {
public:
    bool open(std::string* err) override {
        // Fixed priority: the gate never drops to the reader's priority while
        // handling its message. Disconnect pulses let us free dead clients.
        chid_ = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_DISCONNECT);
        if (chid_ < 0) {
            if (err) *err = std::string("ChannelCreate: ") + strerror(errno);
            return false;
        }
        if (!write_endpoint(kGateEndpoint, chid_)) {
            if (err) *err = std::string("endpoint ") + kGateEndpoint + ": " + strerror(errno);
            return false;
        }
        attach_reader_death_pulse();
        return true;
    }

    // Each gate start subscribes itself to the reader's death, so after slm
    // restarts the gate the pulse goes to the live channel. ham_entity()
    // creates a placeholder if cv-ham has not attached the reader yet.
    void attach_reader_death_pulse() {
        if (ham_connect(0) == -1) {
            log_error("cv-gate", "HAM not reachable: reader deaths will show at the 400 ms timeout instead");
            return;
        }
        ham_entity_t* e = ham_entity_handle(0, "cv-reader", 0);
        if (!e) e = ham_entity("cv-reader", 0, 0);
        char name[48];
        snprintf(name, sizeof name, "tell-gate-%d", static_cast<int>(getpid()));
        ham_condition_t* c = e ? ham_condition(e, CONDDEATH, name, HREARMAFTERRESTART) : nullptr;
        if (!c || !ham_action_notify_pulse(c, "pulse-gate", 0, getpid(), chid_, kPulseReaderDown, 0,
                                           HREARMAFTERRESTART))
            log_error("cv-gate", "could not subscribe to cv-reader death: %s", strerror(errno));
    }

    // Defence in depth beside secpol: with a policy loaded the kernel-stamped sender
    // type must be cv_reader_t, and in any case the sender must be the process that
    // published the reader endpoint.
    bool from_reader(const _msg_info& info) {
        if (reader_type_ != SECPOL_INVALID_TYPE && info.type_id != reader_type_) return false;
        if (info.pid == reader_pid_) return true;
        pid_t pid;
        int chid;
        if (read_endpoint(kReaderEndpoint, &pid, &chid)) reader_pid_ = pid;
        return info.pid == reader_pid_;
    }

    GateEvent receive(int64_t deadline_ns) override {
        for (;;) {
            int64_t rel = deadline_ns - now_ns();
            if (rel < 0) rel = 0;
            uint64_t ns = static_cast<uint64_t>(rel);
            // Kernel-enforced deadline: if nothing arrives in time, MsgReceive
            // returns ETIMEDOUT and the gate fails safe on its own clock.
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, nullptr, &ns, nullptr);
            GateBuf buf;
            struct _msg_info info;
            const rcvid_t rcvid = MsgReceive(chid_, &buf, sizeof buf, &info);
            if (rcvid == -1) {
                if (errno == ETIMEDOUT) return {GateEvent::kTimeout, {}};
                if (errno == EINTR) return {GateEvent::kInterrupted, {}};
                return {GateEvent::kError, {}};
            }
            if (rcvid == 0) {
                switch (buf.pulse.code) {
                    case kPulseReaderDown:
                        return {GateEvent::kReaderDown, {}};
                    case _PULSE_CODE_DISCONNECT:
                        ConnectDetach(buf.pulse.scoid);
                        continue;
                    default:
                        continue;
                }
            }
            if (info.msglen < static_cast<ssize_t>(sizeof(WireReading)) || buf.msg.type != kMsgReading) {
                MsgError(rcvid, ENOSYS);
                continue;
            }
            if (!from_reader(info)) {
                MsgError(rcvid, EPERM);
                log_error("cv-gate", "rejected a reading from pid %d (not the reader)", static_cast<int>(info.pid));
                continue;
            }
            MsgReply(rcvid, EOK, nullptr, 0);  // reader is released at once
            return {GateEvent::kReading, buf.msg.r};
        }
    }

private:
    int chid_ = -1;
    pid_t reader_pid_ = -1;
    // SECPOL_INVALID_TYPE when no policy is loaded (development image): pid check only.
    const uint32_t reader_type_ = secpol_get_type_id(nullptr, "cv_reader_t");
};

class QnxGateClient : public GateClient {
public:
    bool connect(std::string* err) override {
        if (coid_ >= 0) ConnectDetach(coid_);
        coid_ = -1;
        pid_t pid;
        int chid;
        if (!read_endpoint(kGateEndpoint, &pid, &chid)) {
            if (err) *err = "gate endpoint not published yet";
            return false;
        }
        coid_ = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
        if (coid_ < 0 && err) *err = std::string("ConnectAttach gate: ") + strerror(errno);
        return coid_ >= 0;
    }
    bool send(const Reading& r) override {
        if (coid_ < 0 && !connect(nullptr)) return false;
        WireReading m{};
        m.type = kMsgReading;
        m.r = r;
        // A gate that is gone or wedged must not wedge the reader: bound the send.
        uint64_t ns = 100 * 1000000ULL;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
        if (MsgSend(coid_, &m, sizeof m, nullptr, 0) == -1) {
            if (errno == EPERM) superseded_ = true;
            ConnectDetach(coid_);
            coid_ = -1;
            return false;
        }
        return true;
    }

    bool superseded() const override { return superseded_; }

private:
    int coid_ = -1;
    bool superseded_ = false;
};

// The frame ring is an anonymous shared-memory object (no name in /dev/shmem, so no
// login can pre-create, plant or replace it). cv-scope keeps the only descriptor and
// hands each client a read-only handle made for that client's pid alone
// (shm_create_handle), after checking who is asking: with the policy loaded the
// kernel-stamped type must be cv_reader_t or cv_monitor_t; without one the sender must
// share cv-scope's group. Frame pulses go the other way, to the reader's channel.
class QnxFrameLink : public FrameLink {
public:
    explicit QnxFrameLink(std::string) {}

    bool offer(FrameRing& ring, int w, int h, int slots, std::string* err) override {
        if (!ring.create_anonymous(w, h, slots)) {
            if (err) *err = std::string("anonymous frame ring: ") + strerror(errno);
            return false;
        }
        ring_fd_ = ring.fd();
        serve_chid_ = ChannelCreate(_NTO_CHF_DISCONNECT);
        if (serve_chid_ < 0 || !write_endpoint(kScopeEndpoint, serve_chid_)) {
            if (err) *err = std::string("ring channel ") + kScopeEndpoint + ": " + strerror(errno);
            return false;
        }
        pthread_t t;
        if (pthread_create(&t, nullptr, &QnxFrameLink::serve_thread, this) != EOK) {
            if (err) *err = "ring handle thread";
            return false;
        }
        pthread_setname_np(t, "ring-handles");
        return true;
    }

    void ring(uint64_t seq) override {
        if (bell_coid_ < 0) {
            if (now_ns() - last_try_ > 500 * 1000000LL) connect_bell();  // reader (re)starting
            if (bell_coid_ < 0) return;
        }
        // Pulses never block the sender: the camera keeps its own timing.
        if (MsgSendPulse(bell_coid_, -1, kPulseFrame, static_cast<int>(seq)) == -1) {
            ConnectDetach(bell_coid_);
            bell_coid_ = -1;  // reader died; it comes back with a new channel
        }
    }

    bool join(FrameRing& ring, bool bell, std::string* err) override {
        if (bell && bell_chid_ < 0) {
            // Fixed priority: pulses from cv-scope (priority 30) must not lift
            // inference above the voice and the display.
            const int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
            if (chid < 0 || !write_endpoint(kReaderEndpoint, chid)) {
                if (err) *err = std::string("reader channel: ") + strerror(errno);
                if (chid >= 0) ChannelDestroy(chid);
                return false;
            }
            bell_chid_ = chid;
        }
        pid_t pid;
        int chid;
        if (!read_endpoint(kScopeEndpoint, &pid, &chid)) {
            if (err) *err = "cv-scope has not published its ring yet";
            return false;
        }
        if (!map_from(ring, pid, chid, err)) return false;
        scope_pid_ = pid;
        scope_chid_ = chid;
        return true;
    }

    bool rejoin(FrameRing& ring) override {
        pid_t pid;
        int chid;
        if (!read_endpoint(kScopeEndpoint, &pid, &chid)) return false;
        if (pid == scope_pid_ && chid == scope_chid_) return false;  // same cv-scope
        if (!map_from(ring, pid, chid, nullptr)) return false;
        scope_pid_ = pid;
        scope_chid_ = chid;
        return true;
    }

    bool wait(int64_t timeout_ns, uint64_t* seq) override {
        struct _pulse p;
        bool got = false;
        // Drain whatever queued while we were busy: we only want the newest frame.
        for (;;) {
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, nullptr, nullptr, nullptr);  // NULL = poll
            if (MsgReceivePulse(bell_chid_, &p, sizeof p, nullptr) == -1) break;
            if (p.code == kPulseFrame) {
                got = true;
                if (seq) *seq = static_cast<uint64_t>(p.value.sival_int);
            }
        }
        if (got) return true;
        uint64_t ns = static_cast<uint64_t>(timeout_ns < 0 ? 0 : timeout_ns);
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, nullptr, &ns, nullptr);
        if (MsgReceivePulse(bell_chid_, &p, sizeof p, nullptr) == -1) return false;
        if (p.code != kPulseFrame) return false;
        if (seq) *seq = static_cast<uint64_t>(p.value.sival_int);
        return true;
    }

private:
    // Client: ask cv-scope for a handle, open it, map it read-only.
    static bool map_from(FrameRing& ring, pid_t pid, int chid, std::string* err) {
        const int coid = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
        if (coid < 0) {
            if (err) *err = std::string("ConnectAttach cv-scope: ") + strerror(errno);
            return false;
        }
        WireRingAsk ask{};
        ask.type = kMsgRingAsk;
        shm_handle_t handle = 0;
        uint64_t ns = 200 * 1000000ULL;  // a wedged cv-scope must not wedge the caller
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
        const long r = MsgSend(coid, &ask, sizeof ask, &handle, sizeof handle);
        const int e = errno;
        ConnectDetach(coid);
        if (r == -1) {
            if (err) *err = std::string("ring handle refused: ") + strerror(e);
            return false;
        }
        const int fd = shm_open_handle(handle, O_RDONLY);
        if (fd < 0) {
            if (err) *err = std::string("shm_open_handle: ") + strerror(errno);
            return false;
        }
        const bool ok = ring.map_readonly(fd);
        close(fd);
        if (!ok && err) *err = "frame ring header invalid";
        return ok;
    }

    void connect_bell() {
        if (bell_coid_ >= 0) ConnectDetach(bell_coid_);
        bell_coid_ = -1;
        pid_t pid;
        int chid;
        if (read_endpoint(kReaderEndpoint, &pid, &chid)) bell_coid_ = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
        last_try_ = now_ns();
    }

    // Server (cv-scope): one short request at a time; MsgReply never blocks.
    static void* serve_thread(void* self) {
        static_cast<QnxFrameLink*>(self)->serve();
        return nullptr;
    }
    bool may_have_ring(const _msg_info& info) const {
        if (reader_type_ != SECPOL_INVALID_TYPE)
            return info.type_id == reader_type_ || info.type_id == monitor_type_;
        // No policy (development image): the sender must share our group.
        struct _client_info ci {};
        if (ConnectClientInfo(info.scoid, &ci, 0) == -1) return false;
        return ci.cred.euid == 0 || ci.cred.egid == getegid() || ci.cred.rgid == getegid();
    }
    void serve() {
        for (;;) {
            union {
                WireRingAsk ask;
                struct _pulse pulse;
            } m;
            _msg_info info{};
            const rcvid_t rcvid = MsgReceive(serve_chid_, &m, sizeof m, &info);
            if (rcvid == -1) {
                if (errno == EINTR) continue;
                log_error("cv-scope", "ring channel: %s", strerror(errno));
                return;
            }
            if (rcvid == 0) {  // _NTO_CHF_DISCONNECT: a client went away
                if (m.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(m.pulse.scoid);
                continue;
            }
            if (info.msglen < static_cast<decltype(info.msglen)>(sizeof m.ask) || m.ask.type != kMsgRingAsk) {
                MsgError(rcvid, ENOSYS);
                continue;
            }
            if (!may_have_ring(info)) {
                MsgError(rcvid, EPERM);
                log_error("cv-scope", "refused the frame ring to pid %d (type %u)", static_cast<int>(info.pid),
                          static_cast<unsigned>(info.type_id));
                continue;
            }
            shm_handle_t h = 0;
            if (shm_create_handle(ring_fd_, info.pid, O_RDONLY, &h, 0) == -1) {
                const int e = errno;
                MsgError(rcvid, e);
                log_error("cv-scope", "shm_create_handle for pid %d: %s", static_cast<int>(info.pid), strerror(e));
                continue;
            }
            MsgReply(rcvid, EOK, &h, sizeof h);
        }
    }

    int ring_fd_ = -1;
    int serve_chid_ = -1;
    int bell_chid_ = -1;
    int bell_coid_ = -1;
    int64_t last_try_ = 0;
    pid_t scope_pid_ = -1;
    int scope_chid_ = -1;
    const uint32_t reader_type_ = secpol_get_type_id(nullptr, "cv_reader_t");
    const uint32_t monitor_type_ = secpol_get_type_id(nullptr, "cv_monitor_t");
};

class QnxHeartbeat : public Heartbeat {
public:
    ~QnxHeartbeat() override {
        if (e_) ham_detach_self(e_, 0);
    }
    bool start(const char* entity, int64_t period_ns, std::string* err) override {
        // The reader beats through the cv-ham broker when one is running (secpol setup):
        // cv_reader_t then has no HAM access at all, so it cannot detach anyone's watch.
        if (getenv("CLEARVIEW_HB_BROKER")) {  // cv-reader --hb-broker
            for (int i = 0; i < 50 && broker_coid_ < 0; ++i) {
                connect_broker();
                if (broker_coid_ < 0) usleep(100 * 1000);
            }
            if (broker_coid_ < 0) {
                if (err) *err = std::string("beat broker endpoint ") + kBeatBrokerEndpoint + " not published";
                return false;
            }
            return true;
        }
        // The docs require ham_connect() before ham_condition() in a process.
        if (ham_connect(0) == -1) {
            if (err) *err = std::string("ham_connect: ") + strerror(errno);
            return false;
        }
        // A previous incarnation that crashed leaves its self-attached entity behind.
        (void)ham_detach_name(0, entity, 0);
        // low = 1, high = 2 missed beats. Period >= 1 s (HAM rejects shorter ones).
        e_ = ham_attach_self(entity, static_cast<uint64_t>(period_ns), 1, 2, 0);
        if (!e_) {
            if (err) *err = std::string("ham_attach_self: ") + strerror(errno);
            return false;
        }
        // Hung, not dead: two missed beats and HAM sends this process SIGKILL, which turns
        // a hang into a death that slm's restart handles. A notify-signal action, because
        // HAM's execute action (running slay) never fired for a typed, other-uid entity.
        ham_condition_t* c = ham_condition(e_, CONDHBEATMISSEDHIGH, "hung", 0);
        if (!c || !ham_action_notify_signal(c, "sigkill-when-hung", 0, getpid(), SIGKILL, 0, 0, 0)) {
            if (err) *err = std::string("ham condition/action: ") + strerror(errno);
            return false;  // the caller reports this loudly
        }
        return true;
    }
    void beat() override {
        if (broker_coid_ >= 0) {
            WireBeat m{};
            m.type = kMsgBeat;
            m.seq = ++seq_;
            // The broker answers at once; bound the wait so a wedged broker cannot stall inference.
            uint64_t ns = 50 * 1000000ULL;
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, nullptr, &ns, nullptr);
            if (MsgSend(broker_coid_, &m, sizeof m, nullptr, 0) == -1) {
                const int e = errno;
                if (fails_++ % 50 == 0)  // loud but bounded: one line per ~10 s of failures
                    log_error("cv-reader", "beat to broker failed (%d so far): %s", fails_, strerror(e));
                if (e != ETIMEDOUT) {  // broker restarted: reconnect to its new channel
                    ConnectDetach(broker_coid_);
                    broker_coid_ = -1;
                    connect_broker();
                }
            }
            return;
        }
        if (e_) ham_heartbeat();
    }

private:
    void connect_broker() {
        pid_t pid = 0;
        int chid = -1;
        if (read_endpoint(kBeatBrokerEndpoint, &pid, &chid) && pid > 0)
            broker_coid_ = ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0);
    }

    ham_entity_t* e_ = nullptr;
    int broker_coid_ = -1;
    int fails_ = 0;
    uint32_t seq_ = 0;
};

}  // namespace

std::unique_ptr<GateServer> GateServer::make() { return std::make_unique<QnxGateServer>(); }
std::unique_ptr<GateClient> GateClient::make() { return std::make_unique<QnxGateClient>(); }
std::unique_ptr<FrameLink> FrameLink::make(const std::string& ring_name) {
    return std::make_unique<QnxFrameLink>(ring_name);
}
std::unique_ptr<Heartbeat> Heartbeat::make() { return std::make_unique<QnxHeartbeat>(); }
// StateBoard::make() lives in state_resmgr.cpp.

}  // namespace clearview::platform
