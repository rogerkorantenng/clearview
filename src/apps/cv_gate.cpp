// cv-gate: the decision process. Highest real-time priority in the system.
//
// It owns no camera and no model. It receives one small Reading per inferred
// frame, keeps the CVS state, and publishes GateState. Every blocking receive
// carries a kernel timeout (TimerTimeout on QNX), so if the reader stalls,
// crashes or falls behind, the gate still wakes on time and fails safe.
#include <csignal>

#include "args.h"
#include "core/gate.h"
#include "os/platform.h"

using namespace clearview;
namespace pf = clearview::platform;

static volatile std::sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

int main(int argc, char** argv) {
    Args a{argc, argv};
    GateConfig cfg;
    cfg.stale_after_s = a.num("--stale-ms", cfg.stale_after_s * 1000) / 1000.0;
    cfg.max_reading_age_s = a.num("--max-age-ms", cfg.max_reading_age_s * 1000) / 1000.0;
    cfg.confirm_s = a.num("--confirm-s", cfg.confirm_s);
    const int prio = static_cast<int>(a.num("--prio", 40));
    const int64_t tick_ns = static_cast<int64_t>(a.num("--tick-ms", 100) * 1e6);

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    if (!pf::set_realtime(prio)) pf::log_info("cv-gate", "SCHED_FIFO %d refused; running at normal priority", prio);

    auto server = pf::GateServer::make();
    auto board = pf::StateBoard::make();
    std::string err;
    if (!server->open(&err) || !board->serve(&err)) {
        pf::log_error("cv-gate", "%s", err.c_str());
        return 1;
    }
    pf::log_info("cv-gate", "up: stale %.0f ms, max reading age %.0f ms", cfg.stale_after_s * 1e3,
                 cfg.max_reading_age_s * 1e3);

    // HAM watches the gate too: two missed 1 s beats and HAM kills it; slm restarts it.
    // The monitor and voice do not depend on this: they show "gate offline" on their
    // own when the published state stops moving.
    auto hb = pf::Heartbeat::make();
    if (!hb->start("cv-gate-hb", 1000 * 1000000LL, &err))
        pf::log_error("cv-gate", "NO HANG WATCHDOG for the gate: %s", err.c_str());

    Gate gate(cfg);
    board->publish(gate.state());
    uint64_t said = 0;
    uint32_t timeouts_in_row = 0;
    while (!g_stop) {
        const int64_t now = pf::now_ns();
        int64_t deadline = now + tick_ns;
        const int64_t stale_at = gate.next_deadline_ns();
        if (stale_at > now && stale_at < deadline) deadline = stale_at;

        const pf::GateEvent ev = server->receive(deadline);
        const int64_t t = pf::now_ns();
        bool changed = false;
        switch (ev.kind) {
            case pf::GateEvent::kReading:
                timeouts_in_row = 0;
                changed = gate.on_reading(ev.reading, t);
                pf::trace(pf::kTraceGateDecide, static_cast<uint32_t>(ev.reading.frame_seq),
                          static_cast<uint32_t>(gate.state().mode));
                break;
            case pf::GateEvent::kReaderDown:
                pf::trace(pf::kTraceReaderDown);
                pf::log_info("cv-gate", "reader down: failing safe until it is back");
                changed = gate.on_reader_down(t);
                break;
            case pf::GateEvent::kTimeout:
                gate.count_timeout();
                pf::trace(pf::kTraceGateTimeout, ++timeouts_in_row);
                changed = gate.on_tick(t);
                break;
            case pf::GateEvent::kInterrupted:
                continue;
            case pf::GateEvent::kError:
                pf::log_error("cv-gate", "receive failed");
                continue;
        }
        const GateState& s = gate.state();
        if (s.say_seq != said) {
            said = s.say_seq;
            pf::trace(pf::kTraceGateSay, static_cast<uint32_t>(s.frame_seq), static_cast<uint32_t>(s.say));
            pf::trace_latency(pf::kTraceGateSay, s.say_seq, s.t_say_ns - s.t_say_capture_ns);
            pf::log_info("cv-gate", "say %d missing 0x%x (%.1f ms after capture)", static_cast<int>(s.say),
                         s.say_missing_mask, (s.t_say_ns - s.t_say_capture_ns) / 1e6);
        }
        (void)changed;
        // Publish on every pass: the monitor and voice treat a state that stops
        // updating as "gate offline", so a hung gate can never look current.
        gate.mark_alive(pf::now_ns());
        board->publish(gate.state());
        hb->beat();
    }
    pf::log_info("cv-gate", "stopping: %u readings, %u late, %u timeouts, %u warnings", gate.state().readings,
                 gate.state().late_readings, gate.state().timeouts, gate.state().warnings);
    return 0;
}
