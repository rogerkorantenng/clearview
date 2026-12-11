// cv-state: print the gate's current state as one JSON line (or follow it with
// --follow). On QNX `cat /dev/clearview/status` gives the same at a glance.
#include <cstdio>
#include <cstring>
#include <ctime>

#include "core/gate.h"
#include "os/platform.h"

using namespace clearview;
namespace pf = clearview::platform;

static void print(const GateState& s, bool have = true) {
    std::printf("{\"seq\":%llu,\"mode\":\"%s\",\"blind\":%d,\"crit\":[%d,%d,%d],\"missing\":%u,\"intent\":%d,"
                "\"degraded\":%s,\"say\":%d,\"say_seq\":%llu,\"frame\":%llu,\"readings\":%u,\"late\":%u,"
                "\"timeouts\":%u,\"restarts\":%u,\"warnings\":%u,\"t_decided\":%lld,\"t_now\":%lld,\"offline\":%s,\"resets\":%u}\n",
                static_cast<unsigned long long>(s.seq), mode_name(s.mode), static_cast<int>(s.blind),
                static_cast<int>(s.crit[0]), static_cast<int>(s.crit[1]), static_cast<int>(s.crit[2]), s.missing_mask,
                static_cast<int>(s.intent), s.degraded ? "true" : "false", static_cast<int>(s.say),
                static_cast<unsigned long long>(s.say_seq), static_cast<unsigned long long>(s.frame_seq), s.readings,
                s.late_readings, s.timeouts, s.reader_restarts, s.warnings, static_cast<long long>(s.t_decided_ns), static_cast<long long>(pf::now_ns()),
                gate_offline(s, have, pf::now_ns()) ? "true" : "false", s.evidence_resets);
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    // --now: print CLOCK_MONOTONIC ns, the clock of t_decided (fault drills mark events with it).
    if (argc > 1 && std::strcmp(argv[1], "--now") == 0) {
        std::printf("%lld\n", static_cast<long long>(pf::now_ns()));
        return 0;
    }
    const bool follow = argc > 1 && std::strcmp(argv[1], "--follow") == 0;
    auto board = pf::StateBoard::make();
    std::string err;
    if (!board->attach(&err)) {
        std::fprintf(stderr, "cv-state: %s\n", err.c_str());
        return 1;
    }
    GateState s;
    uint64_t seen = 0;
    if (!follow) {
        if (!board->next(s, 0, 0) && !board->next(s, 0, 500)) return 2;
        print(s);
        return 0;
    }
    // Follow: print every new state. When none arrives for 250 ms, print the last one
    // again with "offline" re-evaluated (as the monitor does), so a hung or dead gate
    // shows up in the log. After 1.5 s of silence, reopen /dev/clearview/state: a
    // restarted gate is a new server whose state sequence starts again from 0.
    bool have = false;
    int64_t last_new = pf::now_ns();
    for (;;) {
        if (board->next(s, seen, 250)) {
            seen = s.seq;
            have = true;
            last_new = pf::now_ns();
            print(s, have);
            continue;
        }
        if (have) print(s, have);
        {  // a dead server fails the read at once: do not spin
            timespec ts{0, 100000000};
            nanosleep(&ts, nullptr);
        }
        if (pf::now_ns() - last_new > 1500000000LL) {
            board = pf::StateBoard::make();
            if (board->attach(&err)) {
                seen = 0;
                last_new = pf::now_ns();
            } else {
                timespec ts{0, 100000000};
                nanosleep(&ts, nullptr);
            }
        }
    }
}
