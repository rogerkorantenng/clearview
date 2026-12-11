// cv-ham: the reader's heartbeat broker.
//
//   cv-ham --broker [prio]
//
// cv_reader_t runs the model and is the least trusted process, so it gets no HAM access
// at all (a HAM client can detach anyone's entity). cv-ham, in cv_ham_t, attaches itself
// to HAM as "cv-reader-hb" (1 s period, two missed beats = hung) and beats HAM once for
// every beat message the reader sends. When the reader stops beating, HAM sends SIGKILL
// to the reader's pid (a notify-signal action, which HAM delivers as root) and slm
// restarts it.
//
// Who the reader is comes from the kernel, never from the message: MsgReceive fills
// _msg_info with the sender's pid and secpol type_id. A beat is refused (EPERM) unless
//   - the sender's type is cv_reader_t (when a policy is loaded), and
//   - it is the reader already being watched, or that reader has exited.
// So a process in cv_reader_t can at most get itself killed: it cannot point HAM at
// another pid, and while the real reader is alive (hung or not) it cannot take the watch
// over and keep a hung reader from being killed.
//
// The broker locks itself in memory and slm starts it at FIFO 26: above the logins' cap
// (procnto -P 20, so 19) and above the reader (25). At 12 it sat under the cap, and a
// login spinning at FIFO 19 starved it: the healthy reader's beats timed out and HAM
// killed it (measurements/qnx/qemu/hardening/attack-p19-*/slog2.txt).
#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <unistd.h>
#include <ha/ham.h>
#include <pthread.h>
#include <secpol/secpol.h>

#include "../platform.h"
#include "qnx_ids.h"

using namespace clearview::platform;

namespace {

bool alive(pid_t pid) { return pid > 0 && (kill(pid, 0) == 0 || errno != ESRCH); }

class Broker {
public:
    // HAM's missed-beat condition fires once, so each new reader gets a fresh entity
    // whose action names that reader's pid.
    bool watch(pid_t reader) {
        if (e_) ham_detach_self(e_, 0);
        (void)ham_detach_name(0, "cv-reader-hb", 0);  // left behind by a previous broker
        e_ = ham_attach_self("cv-reader-hb", 1000 * 1000000ULL, 1, 2, 0);
        if (!e_) {
            log_error("cv-ham", "ham_attach_self: %s", strerror(errno));
            return false;
        }
        ham_condition_t* c = ham_condition(e_, CONDHBEATMISSEDHIGH, "reader-hung", 0);
        if (!c || !ham_action_notify_signal(c, "sigkill-reader", 0, reader, SIGKILL, 0, 0, 0)) {
            log_error("cv-ham", "condition/action: %s", strerror(errno));
            return false;
        }
        reader_ = reader;
        ham_heartbeat();
        log_info("cv-ham", "watching reader pid %d", static_cast<int>(reader));
        return true;
    }

    // EOK: beat taken. EPERM: refused (wrong type, or another reader is still alive).
    int beat(const _msg_info& info) {
        if (reader_type_ != SECPOL_INVALID_TYPE && info.type_id != reader_type_) {
            log_error("cv-ham", "refused a beat from pid %d: type %u is not cv_reader_t", static_cast<int>(info.pid),
                      static_cast<unsigned>(info.type_id));
            return EPERM;
        }
        if (info.pid == reader_) {
            ham_heartbeat();
            return EOK;
        }
        if (alive(reader_)) {
            log_error("cv-ham", "refused a beat from pid %d: reader %d is still alive", static_cast<int>(info.pid),
                      static_cast<int>(reader_));
            return EPERM;
        }
        return watch(info.pid) ? EOK : EIO;
    }

    void set_reader_type(uint32_t t) { reader_type_ = t; }

private:
    ham_entity_t* e_ = nullptr;
    pid_t reader_ = -1;
    uint32_t reader_type_ = SECPOL_INVALID_TYPE;
};

union BrokerBuf {
    struct _pulse pulse;
    WireBeat beat;
};

int broker(int prio) {
    if (mlockall(MCL_CURRENT | MCL_FUTURE) == -1) log_error("cv-ham", "mlockall: %s", strerror(errno));
    if (prio > 0 && !set_realtime(prio)) log_error("cv-ham", "SCHED_FIFO %d refused", prio);
    Broker b;
    // No policy loaded (development image): every process shares one type, so only the
    // one-reader-at-a-time rule applies.
    const uint32_t reader_type = secpol_get_type_id(nullptr, "cv_reader_t");
    b.set_reader_type(reader_type);
    if (reader_type == SECPOL_INVALID_TYPE) log_info("cv-ham", "no security policy: sender type not checked");
    if (ham_connect(0) == -1) {
        log_error("cv-ham", "ham_connect: %s (is ham running?)", strerror(errno));
        return 1;
    }
    const int chid = ChannelCreate(_NTO_CHF_DISCONNECT);
    if (chid == -1) {
        log_error("cv-ham", "ChannelCreate: %s", strerror(errno));
        return 1;
    }
    if (!write_endpoint(kBeatBrokerEndpoint, chid)) {
        log_error("cv-ham", "%s: %s", kBeatBrokerEndpoint, strerror(errno));
        return 1;
    }
    log_info("cv-ham", "beat broker up, chid %d", chid);
    for (;;) {
        BrokerBuf buf;
        _msg_info info;
        const rcvid_t rcvid = MsgReceive(chid, &buf, sizeof buf, &info);
        if (rcvid == -1) {
            log_error("cv-ham", "MsgReceive: %s", strerror(errno));
            continue;
        }
        if (rcvid == 0) {
            if (buf.pulse.code == _PULSE_CODE_DISCONNECT) ConnectDetach(buf.pulse.scoid);
            continue;
        }
        if (info.msglen < static_cast<ssize_t>(sizeof(WireBeat)) || buf.beat.type != kMsgBeat) {
            MsgError(rcvid, ENOSYS);
            continue;
        }
        const int status = b.beat(info);
        if (status == EOK) MsgReply(rcvid, EOK, nullptr, 0);
        else MsgError(rcvid, status);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--broker") == 0) return broker(argc > 2 ? atoi(argv[2]) : 0);
    fprintf(stderr, "usage: cv-ham --broker [prio]\n");
    return 2;
}
