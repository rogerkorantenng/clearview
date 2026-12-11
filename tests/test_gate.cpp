#include "core/gate.h"
#include "cv_expect.h"

using namespace clearview;

namespace {

constexpr int64_t kMs = 1000000;

struct Sim {
    Gate g;
    int64_t t = 1000 * kMs;  // capture clock
    uint64_t seq = 0;
    int64_t latency = 40 * kMs;  // capture -> gate arrival
    int spoken = 0;
    uint64_t last_say = 0;

    explicit Sim(GateConfig c = GateConfig()) : g(c) {}

    // Feed readings at 15 Hz for `secs` seconds.
    void run(double secs, float two, float tri, float plate, float clip = 0, float cut = 0, uint8_t flags = 0) {
        const int n = static_cast<int>(secs * 15 + 0.5);
        for (int i = 0; i < n; ++i) {
            Reading r;
            r.frame_seq = ++seq;
            r.t_capture_ns = t;
            // Live model outputs always jitter; bit-identical readings mean a frozen input.
            const float j = 0.0005f * static_cast<float>(static_cast<int>(seq % 3) - 1);
            r.p[kTwoStructures] = two + j;
            r.p[kTriangle] = tri + j;
            r.p[kPlate] = plate + j;
            r.p_clipper = clip;
            r.p_scissors = cut;
            r.q.flags = flags;
            g.on_reading(r, t + latency);
            note();
            t += 1000 * kMs / 15;
        }
    }
    // No readings: only kernel-timeout ticks every 100 ms.
    void silence(double secs) {
        const int n = static_cast<int>(secs * 10 + 0.5);
        for (int i = 0; i < n; ++i) {
            t += 100 * kMs;
            g.on_tick(t);
            note();
        }
    }
    void note() {
        if (g.state().say_seq != last_say) {
            last_say = g.state().say_seq;
            spoken++;
        }
    }
    const GateState& s() const { return g.state(); }
};

}  // namespace

TEST(silent_while_dissecting) {
    Sim m;
    m.run(20, 0.1f, 0.2f, 0.1f);
    CHECK(m.s().mode == Mode::kWatching);
    CHECK(m.spoken == 0);
    CHECK(m.s().missing_mask == 0b111);
}

TEST(names_the_missing_criterion_when_clip_arrives) {
    Sim m;
    m.run(5, 0.9f, 0.9f, 0.1f);  // two structures and triangle shown, plate not
    CHECK(m.s().crit[kTwoStructures] == CritState::kSeen);
    CHECK(m.s().crit[kTriangle] == CritState::kSeen);
    CHECK(m.s().crit[kPlate] == CritState::kNotSeen);
    CHECK(m.spoken == 0);
    m.run(3, 0.9f, 0.9f, 0.1f, 0.95f);
    CHECK(m.s().mode == Mode::kWarn);
    CHECK(m.s().say == Utterance::kHoldMissing);
    CHECK(m.s().say_missing_mask == (1u << kPlate));
    CHECK(m.spoken == 1);  // once per approach, not every frame
}

TEST(scissors_get_their_own_line) {
    Sim m;
    m.run(3, 0.1f, 0.1f, 0.1f);
    m.run(1, 0.1f, 0.1f, 0.1f, 0.0f, 0.95f);
    CHECK(m.s().say == Utterance::kHoldCut);
    CHECK(m.s().intent == Instrument::kScissors);
}

TEST(stays_silent_when_cvs_is_established) {
    Sim m;
    m.run(5, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);
    m.run(5, 0.9f, 0.9f, 0.9f, 0.95f);
    CHECK(m.s().mode == Mode::kClear);
    CHECK(m.spoken == 0);
}

TEST(warning_lands_on_the_frame_that_shows_the_clip) {
    GateConfig c;
    Sim m(c);
    m.run(3, 0.1f, 0.1f, 0.1f);
    const uint64_t before = m.seq;
    m.run(1, 0.1f, 0.1f, 0.1f, 1.0f);
    CHECK(m.spoken == 1);
    // EMA with tau 0.25 s at 15 Hz crosses 0.55 on the 3rd clip frame.
    const int64_t trigger_capture = m.s().t_say_capture_ns;
    const int64_t first_clip_capture = 1000 * kMs + static_cast<int64_t>(before) * (1000 * kMs / 15);
    CHECK(trigger_capture >= first_clip_capture);
    CHECK(trigger_capture - first_clip_capture <= 250 * kMs);
    // Decision is made when that reading arrives: capture + pipeline latency.
    CHECK(m.s().t_say_ns - trigger_capture == m.latency);
}

TEST(blind_when_readings_stop) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    m.silence(0.3);
    CHECK(m.s().mode == Mode::kClear);  // still inside the 0.4 s deadline
    m.silence(0.3);
    CHECK(m.s().mode == Mode::kBlind);
    CHECK(m.s().blind == BlindReason::kNoSignal);
    CHECK(m.spoken == 0);  // no instrument nearby: wait before speaking
    m.silence(2.0);
    CHECK(m.s().say == Utterance::kCantSee);
    CHECK(m.spoken == 1);
    m.silence(5.0);
    CHECK(m.spoken == 1);  // once per episode
}

TEST(blind_speaks_at_once_if_an_instrument_was_coming) {
    Sim m;
    m.run(2, 0.1f, 0.1f, 0.1f);
    m.run(1, 0.1f, 0.1f, 0.1f, 0.95f);
    const int warned = m.spoken;
    m.silence(0.6);
    CHECK(m.s().mode == Mode::kBlind);
    CHECK(m.spoken == warned + 1);
    CHECK(m.s().say == Utterance::kCantSee);
}

TEST(never_clear_on_a_stale_view) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    m.silence(1.0);
    CHECK(m.s().mode != Mode::kClear);
}

TEST(reader_crash_is_reported_and_recovers) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.1f);
    m.g.on_reader_down(m.t);
    m.note();
    CHECK(m.s().mode == Mode::kBlind);
    CHECK(m.s().blind == BlindReason::kReaderDown);
    CHECK(m.s().degraded);
    CHECK(m.s().say == Utterance::kReaderDown);
    CHECK(m.s().reader_restarts == 1);
    m.silence(0.5);
    m.run(0.5, 0.9f, 0.9f, 0.1f);
    CHECK(m.s().mode == Mode::kWatching);
    CHECK(m.s().degraded);  // still within the recovery window
    // Nothing seen before the crash carries over: the view must be shown again.
    CHECK(m.s().crit[kTwoStructures] != CritState::kSeen);
    CHECK(m.s().evidence_resets >= 1);
    m.run(3.0, 0.9f, 0.9f, 0.1f);
    CHECK(!m.s().degraded);
    CHECK(m.s().crit[kTwoStructures] == CritState::kSeen);  // re-confirmed by new readings
}

TEST(late_readings_do_not_count) {
    Sim m;
    m.run(2, 0.1f, 0.1f, 0.1f);
    m.latency = 300 * kMs;  // beyond max_reading_age
    m.run(5, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().crit[kPlate] == CritState::kNotSeen);
    CHECK(m.s().late_readings > 0);
    CHECK(m.s().mode == Mode::kBlind);
    CHECK(m.s().blind == BlindReason::kLate);
    m.latency = 40 * kMs;
    m.run(3, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);
}

TEST(smoke_blinds_and_freezes_evidence) {
    Sim m;
    m.run(2, 0.1f, 0.1f, 0.1f);
    m.run(2, 0.9f, 0.9f, 0.9f, 0, 0, kQualitySmoke);
    CHECK(m.s().mode == Mode::kBlind);
    CHECK(m.s().blind == BlindReason::kSmoke);
    CHECK(m.s().crit[kPlate] == CritState::kNotSeen);
    m.run(1, 0.1f, 0.1f, 0.1f);
    CHECK(m.s().mode == Mode::kWatching);
}

TEST(brief_smoke_does_not_blind) {
    Sim m;
    m.run(2, 0.1f, 0.1f, 0.1f);
    m.run(0.3, 0.1f, 0.1f, 0.1f, 0, 0, kQualitySmoke);
    CHECK(m.s().mode == Mode::kWatching);
}

TEST(unsure_counts_as_missing) {
    Sim m;
    m.run(4, 0.9f, 0.9f, 0.7f);
    CHECK(m.s().crit[kPlate] == CritState::kUnsure);
    m.run(1, 0.9f, 0.9f, 0.7f, 0.95f);
    CHECK(m.s().mode == Mode::kWarn);
    CHECK(m.s().unsure_mask == (1u << kPlate));
}

TEST(latched_criterion_survives_a_camera_move) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    m.run(2, 0.9f, 0.1f, 0.9f);  // view swings away from the triangle
    CHECK(m.s().crit[kTriangle] == CritState::kSeen);
    m.run(5, 0.9f, 0.05f, 0.9f);  // a long, clear contrary view revokes it
    CHECK(m.s().crit[kTriangle] == CritState::kNotSeen);
}

TEST(needs_sustained_evidence_to_latch) {
    Sim m;
    m.run(0.5, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode != Mode::kClear);
}

TEST(repeats_only_when_a_new_gap_opens) {
    Sim m;
    m.run(4, 0.9f, 0.9f, 0.1f);
    m.run(2, 0.9f, 0.9f, 0.1f, 0.95f);
    CHECK(m.spoken == 1);
    m.run(10, 0.9f, 0.9f, 0.1f, 0.95f);
    CHECK(m.spoken == 1);
}

// ---- regressions from the fault probes -----------------------------------------

namespace {
struct Feed {
    Gate g;
    int64_t t = 10 * 1000 * kMs;
    uint64_t seq = 0;
    void at25(float p, float clip, uint8_t flags = 0, bool jitter = true) {
        Reading r;
        r.frame_seq = ++seq;
        r.t_capture_ns = t;
        if (jitter) p += 0.0005f * static_cast<float>(static_cast<int>(seq % 3) - 1);
        r.p[0] = r.p[1] = r.p[2] = p;
        r.p_clipper = clip;
        r.q.flags = flags;
        g.on_reading(r, t + 20 * kMs);
        t += 40 * kMs;
    }
    void silence(double secs) {
        for (int i = 0; i < static_cast<int>(secs * 10); ++i) {
            t += 100 * kMs;
            g.on_tick(t);
        }
    }
};
}  // namespace

TEST(smoke_does_not_complete_the_confirm_window) {  // review B1
    Feed f;
    for (int i = 0; i < 250; ++i) f.at25(0.2f, 0.02f);
    for (int i = 0; i < 30; ++i) f.at25(0.95f, 0.02f);       // 1.2 s high: not yet enough
    for (int i = 0; i < 40; ++i) f.at25(0.1f, 0.02f, kQualitySmoke);  // 1.6 s smoke
    for (int i = 0; i < 15; ++i) f.at25(0.1f, 0.02f);         // clear view, model says absent
    for (int i = 0; i < 25; ++i) f.at25(0.1f, 0.9f);          // clip applier
    CHECK(f.g.state().mode == Mode::kWarn);
    CHECK(f.g.state().crit[kPlate] != CritState::kSeen);
    CHECK(f.g.state().warnings == 1);
}

TEST(picture_loss_does_not_bridge_the_confirm_window) {  // review B1 variant, H1
    Feed f;
    for (int i = 0; i < 250; ++i) f.at25(0.2f, 0.02f);
    for (int i = 0; i < 30; ++i) f.at25(0.95f, 0.02f);
    f.silence(1.6);
    for (int i = 0; i < 15; ++i) f.at25(0.1f, 0.02f);
    for (int i = 0; i < 25; ++i) f.at25(0.1f, 0.9f);
    CHECK(f.g.state().mode == Mode::kWarn);
    CHECK(f.g.state().evidence_resets >= 1);
}

TEST(one_frame_after_a_gap_latches_nothing) {  // review H1 / P1
    Feed f;
    f.at25(0.95f, 0.0f);
    f.at25(0.95f, 0.0f);
    f.silence(2.0);
    f.at25(0.95f, 0.0f);
    CHECK(f.g.state().mode != Mode::kClear);
    for (int c = 0; c < kNumCriteria; ++c) CHECK(f.g.state().crit[c] != CritState::kSeen);
}

TEST(first_good_frame_alone_latches_nothing) {  // review B1, first reading
    Feed f;
    f.at25(0.99f, 0.0f);
    for (int i = 0; i < 40; ++i) f.at25(0.99f, 0.0f, kQualitySmoke);
    CHECK(f.g.state().crit[kPlate] != CritState::kSeen);
}

TEST(ambiguous_evidence_drops_a_latch) {  // review H2 / P3
    Feed f;
    for (int i = 0; i < 75; ++i) f.at25(0.95f, 0.0f);  // 3 s: latches
    CHECK(f.g.state().mode == Mode::kClear);
    uint32_t x = 12345;
    for (int i = 0; i < 25 * 60; ++i) {  // 1 min of p ~ U(0.45, 0.75)
        x = x * 1103515245u + 12345u;
        f.at25(0.45f + 0.3f * ((x >> 8) % 1000) / 1000.f, 0.0f);
    }
    CHECK(f.g.state().mode != Mode::kClear);
    for (int i = 0; i < 25; ++i) f.at25(0.6f, 0.9f);
    CHECK(f.g.state().mode == Mode::kWarn);
}

TEST(frozen_picture_blinds) {  // review H3 / P6 (flag comes from FreezeDetector)
    Feed f;
    for (int i = 0; i < 75; ++i) f.at25(0.95f, 0.0f);
    for (int i = 0; i < 25 * 5; ++i) f.at25(0.95f, 0.0f, kQualityFrozen);
    CHECK(f.g.state().mode == Mode::kBlind);
    CHECK(f.g.state().blind == BlindReason::kFrozen);
}

TEST(future_timestamps_are_rejected) {  // review LOW
    Feed f;
    for (int i = 0; i < 10; ++i) f.at25(0.2f, 0.0f);
    Reading r;
    r.frame_seq = 999;
    r.t_capture_ns = f.t + 30 * 1000 * kMs;
    f.g.on_reading(r, f.t);
    CHECK(f.g.state().late_readings == 1);
    for (int i = 0; i < 10; ++i) f.at25(0.2f, 0.0f);  // later normal readings are still accepted
    CHECK(f.g.state().mode == Mode::kWatching);
}

TEST(reader_without_watchdog_is_degraded) {  // review H6: make heartbeat failure loud
    Feed f;
    Reading r;
    r.t_capture_ns = f.t;
    r.reader_flags = kReaderNoWatchdog;
    f.g.on_reading(r, f.t + 20 * kMs);
    CHECK(f.g.state().degraded);
}

TEST(identical_readings_count_as_frozen) {  // review P6 without a reader-side flag
    Feed f;
    for (int i = 0; i < 75; ++i) f.at25(0.95f, 0.0f);
    for (int i = 0; i < 25 * 3; ++i) f.at25(0.95f, 0.0f, 0, false);  // bit-identical outputs for 3 s
    CHECK(f.g.state().mode == Mode::kBlind);
    CHECK(f.g.state().blind == BlindReason::kFrozen);
}

TEST(consumers_see_a_silent_gate_as_offline) {  // review B3
    Gate g;
    GateState s = g.state();
    CHECK(gate_offline(s, false, 1000 * kMs));  // no state at all
    g.mark_alive(1000 * kMs);
    s = g.state();
    CHECK(!gate_offline(s, true, 1300 * kMs));
    CHECK(gate_offline(s, true, 1700 * kMs));  // stopped publishing for 0.7 s
}

// Outage invalidates latched criteria: after any loss of trustworthy video the
// gate must re-observe every criterion on fresh frames before "established".
TEST(frozen_picture_drops_every_latch) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);
    m.run(3, 0.9f, 0.9f, 0.9f, 0, 0, kQualityFrozen);
    CHECK(m.s().mode == Mode::kBlind);
    m.run(1.0, 0.9f, 0.9f, 0.9f);  // picture back, same view
    CHECK(m.s().mode != Mode::kClear);
    for (int c = 0; c < kNumCriteria; ++c) CHECK(m.s().crit[c] != CritState::kSeen);
    m.run(4.0, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);  // re-confirmed on fresh frames
}

TEST(short_stall_drops_every_latch) {
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);
    m.silence(0.4);  // blind (no signal) but the reading gap stays under gap_reset_s
    CHECK(m.s().mode == Mode::kBlind);
    m.run(1.0, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode != Mode::kClear);
    for (int c = 0; c < kNumCriteria; ++c) CHECK(m.s().crit[c] != CritState::kSeen);
    m.run(4.0, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode == Mode::kClear);
}

TEST(evidence_during_blind_does_not_count) {
    Sim m;
    m.run(2, 0.1f, 0.1f, 0.1f);
    m.run(2, 0.9f, 0.9f, 0.9f, 0, 0, kQualityDark);  // blind
    m.run(0.4, 0.9f, 0.9f, 0.9f);                     // good frames, view still recovering
    m.run(1.2, 0.9f, 0.9f, 0.9f);
    CHECK(m.s().mode != Mode::kClear);
}

TEST(frozen_suspicion_drops_established_at_once) {  // found: 2.06 s of "established" over a frozen picture
    Feed f;
    for (int i = 0; i < 75; ++i) f.at25(0.95f, 0.0f);
    CHECK(f.g.state().mode == Mode::kClear);
    f.at25(0.95f, 0.0f, 0, false);  // first repeat of the previous reading
    f.at25(0.95f, 0.0f, 0, false);  // a second: 40 ms after the picture stopped
    CHECK(f.g.state().mode != Mode::kClear);
    for (int i = 0; i < 6; ++i) f.at25(0.95f, 0.0f, 0, false);  // 0.24 s of identical readings
    CHECK(f.g.state().mode == Mode::kBlind);
    CHECK(f.g.state().blind == BlindReason::kFrozen);
}

TEST(frozen_flag_blinds_without_grace) {
    Feed f;
    for (int i = 0; i < 75; ++i) f.at25(0.95f, 0.0f);
    f.at25(0.95f, 0.0f, kQualityFrozen);
    CHECK(f.g.state().mode == Mode::kBlind);
    CHECK(f.g.state().blind == BlindReason::kFrozen);
}

TEST(seen_time_tracks_the_last_confirming_frame) {  // judge r1: "seen 1:01 ago" read as stale evidence
    Sim m;
    m.run(3, 0.9f, 0.9f, 0.9f);
    const int64_t first = m.s().seen_at_ns[kTriangle];
    CHECK(first > 0);
    m.run(4, 0.9f, 0.9f, 0.9f);  // still in view: every frame re-confirms
    CHECK(m.s().seen_at_ns[kTriangle] > first + 3500 * kMs);
    m.run(4, 0.9f, 0.5f, 0.9f);  // ambiguous view: the latch holds, the time stops moving
    CHECK(m.s().crit[kTriangle] == CritState::kSeen);
    CHECK(m.t - m.s().seen_at_ns[kTriangle] > 1000 * kMs);
}
