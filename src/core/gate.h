// The clip gate: a pure state machine. No I/O, no clocks of its own: every
// call carries "now", so the same code runs under QNX, on the host and in
// unit tests with a fake clock.
#pragma once

#include <cstdint>

#include "types.h"

namespace clearview {

struct GateConfig {
    // Criterion evidence: time-based EMA of the model probability.
    double crit_tau_s = 0.6;
    // Per criterion (two structures, triangle, plate). "Seen" thresholds give 90%
    // specificity on validation frames (tools/train/operating_point.py,
    // eval/operating_point.json): a false "seen" can let a clip pass in silence.
    float crit_hi[kNumCriteria] = {0.770f, 0.785f, 0.820f};  // at or above: supports "seen"
    float crit_lo[kNumCriteria] = {0.520f, 0.535f, 0.570f};  // at or below: supports "not seen"
    // All evidence clocks below count only good-quality, on-time, gap-free frames.
    double confirm_s = 1.5;      // seconds of good frames above hi to latch "seen"
    double refresh_s = 10.0;     // a latch not re-seen above hi for this many good seconds drops to "can't confirm"
    double revoke_s = 3.0;       // good seconds at or below lo that drop a latch to "not seen"
    double max_frame_dt_s = 0.25;  // one reading never counts for more than this
    double gap_reset_s = 0.5;    // a hole in the readings this long (picture loss, reader restart)
                                 // throws away all evidence and every latch: re-confirm after it
    double max_future_s = 0.05;  // a capture stamp this far ahead of now is a broken clock: reject
    double identical_readings_s = 0.2;  // model outputs bit-identical this long: frozen input

    // Clip/cut intent from the instrument head.
    double intent_tau_s = 0.25;
    float intent_on = 0.55f;
    float intent_off = 0.30f;
    double intent_hold_s = 2.0;  // stay in "intent" this long after the evidence drops

    // Deadlines.
    double max_reading_age_s = 0.25;  // a reading older than this is not trusted
    double stale_after_s = 0.40;      // no fresh reading this long -> blind (no signal)
    int late_run_to_blind = 3;        // consecutive late readings -> blind (late)
    double reader_recover_s = 1.0;    // fresh readings this long after a restart clear "degraded"

    // Image quality: bad view for this long -> blind.
    double bad_view_s = 0.5;
    double good_view_s = 0.5;         // and good for this long to come back

    // Speech.
    double blind_speak_after_s = 2.0;      // say "can't see" only if blind lasts this long...
    double blind_speak_if_intent_s = 5.0;  // ...or at once if an instrument was coming in this window
    double blind_repeat_s = 20.0;
    double warn_repeat_s = 4.0;
};

class Gate {
public:
    explicit Gate(const GateConfig& cfg = GateConfig());

    // A reading from cv-reader. Returns true if the published state changed.
    bool on_reading(const Reading& r, int64_t now_ns);
    // Periodic / kernel-timeout tick: checks staleness. Returns true on change.
    bool on_tick(int64_t now_ns);
    // Supervisor says the reader died and is being restarted.
    bool on_reader_down(int64_t now_ns);

    // The caller's kernel timeout fired with nothing received.
    void count_timeout() { st_.timeouts++; }
    // Called on every pass of the gate loop, whether or not anything changed:
    // proves to the monitor and voice that the gate itself is still running.
    void mark_alive(int64_t now_ns) {
        st_.t_alive_ns = now_ns;
        st_.seq++;
    }

    const GateState& state() const { return st_; }
    const GateConfig& config() const { return cfg_; }

    // Deadline the caller should wake by if nothing arrives (absolute, ns).
    int64_t next_deadline_ns() const;

private:
    void update_criteria(const Reading& r, double dt, bool frame_ok, int64_t now);
    void update_intent(const Reading& r, double dt, int64_t now);
    bool update_view(const Reading& r, int64_t now);
    void decide(int64_t now, int64_t t_capture);
    void set_blind(BlindReason why, int64_t now);
    void say(Utterance u, uint8_t mask, int64_t now, int64_t t_capture);
    bool publish(const GateState& before);

    GateConfig cfg_;
    GateState st_;

    bool have_reading_ = false;
    int64_t last_fresh_capture_ns_ = 0;  // capture time of the newest on-time reading
    int64_t last_fresh_arrival_ns_ = 0;
    int64_t last_any_arrival_ns_ = 0;
    int late_run_ = 0;

    void reset_evidence(bool count = true);

    float ema_[kNumCriteria] = {0, 0, 0};
    double above_good_s_[kNumCriteria] = {0, 0, 0};    // consecutive good seconds at or above hi
    double below_good_s_[kNumCriteria] = {0, 0, 0};    // consecutive good seconds at or below lo
    double since_refresh_s_[kNumCriteria] = {0, 0, 0}; // good seconds since a latched criterion was last above hi
    bool reset_pending_ = false;
    float last_p_[5] = {-1, -1, -1, -1, -1};
    int64_t identical_since_ = 0;
    uint32_t evidence_resets_ = 0;

    float intent_ema_clip_ = 0, intent_ema_cut_ = 0;
    bool intent_on_ = false;
    int64_t intent_low_since_ = 0;
    int64_t last_intent_ns_ = -1;

    BlindReason view_bad_reason_ = BlindReason::kNone;
    int64_t view_bad_since_ = 0;
    int64_t view_good_since_ = 0;
    bool view_blind_ = false;

    bool reader_down_ = false;
    int64_t reader_back_since_ = 0;

    int64_t blind_since_ = 0;
    int64_t last_blind_say_ns_ = -1;
    bool blind_spoken_this_episode_ = false;
    int64_t last_warn_say_ns_ = -1;
    uint8_t last_warn_mask_ = 0;
    bool warned_this_intent_ = false;
};

// For the gate's consumers (monitor, voice): true when the gate has not proved
// it is alive within `timeout_s`. A stale state must never be shown as current.
inline bool gate_offline(const GateState& s, bool have_state, int64_t now_ns, double timeout_s = 0.6) {
    return !have_state || s.t_alive_ns == 0 || static_cast<double>(now_ns - s.t_alive_ns) / 1e9 > timeout_s;
}

const char* criterion_name(int c);       // "two structures"
const char* criterion_missing_line(int c);  // "Two structures not shown"
const char* mode_name(Mode m);
const char* blind_reason_text(BlindReason b);

}  // namespace clearview
