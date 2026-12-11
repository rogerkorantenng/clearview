#include "gate.h"

#include <algorithm>
#include <cmath>

namespace clearview {

namespace {

constexpr double kNs = 1e9;

double secs(int64_t ns) { return static_cast<double>(ns) / kNs; }

float ema_step(float ema, float x, double dt, double tau) {
    if (dt <= 0) return ema;
    const double a = 1.0 - std::exp(-dt / tau);
    return static_cast<float>(ema + a * (x - ema));
}

bool view_flags_bad(uint8_t f) {
    return (f & (kQualityDark | kQualitySmoke | kQualityBlur | kQualityFrozen)) != 0;
}

BlindReason reason_for(uint8_t f) {
    if (f & kQualityFrozen) return BlindReason::kFrozen;
    if (f & kQualityDark) return BlindReason::kDark;
    if (f & kQualitySmoke) return BlindReason::kSmoke;
    if (f & kQualityBlur) return BlindReason::kBlur;
    return BlindReason::kNone;
}

}  // namespace

Gate::Gate(const GateConfig& cfg) : cfg_(cfg) {}

bool Gate::on_reading(const Reading& r, int64_t now) {
    if (r.magic != kReadingMagic) return false;
    const GateState before = st_;
    st_.readings++;
    last_any_arrival_ns_ = now;

    const double age = secs(now - r.t_capture_ns);
    if (age > cfg_.max_reading_age_s || age < -cfg_.max_future_s ||
        (have_reading_ && r.t_capture_ns <= last_fresh_capture_ns_)) {
        // Late or out of order: never let stale pixels vouch for the field.
        st_.late_readings++;
        late_run_++;
        decide(now, r.t_capture_ns);
        return publish(before);
    }
    late_run_ = 0;

    const int64_t t = r.t_capture_ns;  // data-driven timing: replays are deterministic
    const double gap = have_reading_ ? secs(t - last_fresh_capture_ns_) : 0.0;
    if (have_reading_ && gap >= cfg_.gap_reset_s) reset_pending_ = true;  // picture loss or reader gap
    const double dt = std::fmin(cfg_.max_frame_dt_s, gap);
    const bool first = !have_reading_;
    have_reading_ = true;
    last_fresh_capture_ns_ = t;
    last_fresh_arrival_ns_ = now;

    if (reader_down_) {
        reader_down_ = false;
        reader_back_since_ = now;
    }

    // Backup to the reader's FreezeDetector: on live video the model's outputs
    // never repeat exactly, so identical readings mean a stuck input.
    Reading rq = r;
    const float pv[5] = {r.p[0], r.p[1], r.p[2], r.p_clipper, r.p_scissors};
    if (std::equal(pv, pv + 5, last_p_)) {
        // Suspicion: a single repeat already means the picture may be stuck. Drop every latch
        // now (nothing stays "established" over a possibly frozen picture), then call it
        // frozen after identical_readings_s.
        if (identical_since_ == 0) {
            identical_since_ = t;
            reset_pending_ = true;
        }
        if (secs(t - identical_since_) >= cfg_.identical_readings_s) rq.q.flags |= kQualityFrozen;
    } else {
        identical_since_ = 0;
    }
    std::copy(pv, pv + 5, last_p_);
    update_view(rq, t);
    if (reset_pending_) {
        reset_evidence();
        reset_pending_ = false;
    }
    if (first) {
        // Evidence starts from nothing: one good frame never latches anything.
        intent_ema_clip_ = r.p_clipper;
        intent_ema_cut_ = r.p_scissors;
    }
    update_criteria(r, first ? 0.0 : dt, !view_flags_bad(rq.q.flags), t);
    update_intent(r, dt, t);

    st_.frame_seq = r.frame_seq;
    st_.t_capture_ns = t;
    st_.reader_flags = r.reader_flags;
    decide(now, t);
    st_.seq++;  // every on-time reading is news for the monitor
    return true;
}

bool Gate::on_tick(int64_t now) {
    if (!have_reading_ && !reader_down_) return false;
    const GateState before = st_;
    decide(now, 0);
    return publish(before);
}

bool Gate::on_reader_down(int64_t now) {
    const GateState before = st_;
    if (!reader_down_) st_.reader_restarts++;
    reader_down_ = true;
    reset_pending_ = true;  // nothing seen before the crash carries over
    reader_back_since_ = 0;
    decide(now, 0);
    return publish(before);
}

int64_t Gate::next_deadline_ns() const {
    if (!have_reading_) return 0;
    return last_fresh_capture_ns_ + static_cast<int64_t>(cfg_.stale_after_s * kNs);
}

bool Gate::update_view(const Reading& r, int64_t t) {
    const bool bad = view_flags_bad(r.q.flags);
    if (bad) {
        view_good_since_ = 0;
        if (view_bad_since_ == 0) view_bad_since_ = t;
        view_bad_reason_ = reason_for(r.q.flags);
        // A frozen picture is not a passing smudge: blind at once, no bad_view_s grace.
        if (!view_blind_ && ((r.q.flags & kQualityFrozen) || secs(t - view_bad_since_) >= cfg_.bad_view_s))
            view_blind_ = true;
    } else {
        view_bad_since_ = 0;
        if (view_good_since_ == 0) view_good_since_ = t;
        if (view_blind_ && secs(t - view_good_since_) >= cfg_.good_view_s) {
            view_blind_ = false;
            view_bad_reason_ = BlindReason::kNone;
        }
    }
    return view_blind_;
}

void Gate::reset_evidence(bool count) {
    for (int c = 0; c < kNumCriteria; ++c) {
        ema_[c] = 0;
        above_good_s_[c] = below_good_s_[c] = since_refresh_s_[c] = 0;
        st_.crit[c] = CritState::kNotSeen;
        st_.seen_at_ns[c] = 0;
        st_.evidence[c] = 0;
    }
    if (count) evidence_resets_++;
    st_.evidence_resets = evidence_resets_;
    st_.missing_mask = (1u << kNumCriteria) - 1;
    st_.unsure_mask = 0;
}

void Gate::update_criteria(const Reading& r, double dt, bool frame_ok, int64_t t) {
    for (int c = 0; c < kNumCriteria; ++c) {
        if (!frame_ok) {
            // Smoke, dark, blur or a frozen picture says nothing about anatomy.
            // It does not add evidence, and it breaks any run of evidence in progress:
            // "seen" needs confirm_s of consecutive good frames.
            above_good_s_[c] = 0;
            below_good_s_[c] = 0;
            st_.evidence[c] = ema_[c];
            continue;
        }
        ema_[c] = ema_step(ema_[c], r.p[c], dt, cfg_.crit_tau_s);
        const float e = ema_[c];
        st_.evidence[c] = e;
        above_good_s_[c] = e >= cfg_.crit_hi[c] ? above_good_s_[c] + dt : 0;
        below_good_s_[c] = e <= cfg_.crit_lo[c] ? below_good_s_[c] + dt : 0;

        if (st_.crit[c] == CritState::kSeen) {
            if (e >= cfg_.crit_hi[c]) {
                since_refresh_s_[c] = 0;
                st_.seen_at_ns[c] = t;  // re-confirmed on this frame
            } else {
                since_refresh_s_[c] += dt;
            }
            if (below_good_s_[c] >= cfg_.revoke_s) {
                // A clear, sustained contrary view.
                st_.crit[c] = CritState::kNotSeen;
                st_.seen_at_ns[c] = 0;
            } else if (since_refresh_s_[c] >= cfg_.refresh_s) {
                // Not seen again for a long stretch of good frames: must be shown again.
                st_.crit[c] = CritState::kUnsure;
                st_.seen_at_ns[c] = 0;
            }
            if (st_.crit[c] != CritState::kSeen) above_good_s_[c] = 0;
            continue;
        }
        if (above_good_s_[c] >= cfg_.confirm_s) {
            st_.crit[c] = CritState::kSeen;
            st_.seen_at_ns[c] = t;
            since_refresh_s_[c] = 0;
        } else {
            st_.crit[c] = e > cfg_.crit_lo[c] ? CritState::kUnsure : CritState::kNotSeen;
        }
    }
}

void Gate::update_intent(const Reading& r, double dt, int64_t t) {
    intent_ema_clip_ = ema_step(intent_ema_clip_, r.p_clipper, dt, cfg_.intent_tau_s);
    intent_ema_cut_ = ema_step(intent_ema_cut_, r.p_scissors, dt, cfg_.intent_tau_s);
    const float m = std::fmax(intent_ema_clip_, intent_ema_cut_);
    st_.intent_evidence = m;
    if (!intent_on_) {
        if (m >= cfg_.intent_on) {
            intent_on_ = true;
            intent_low_since_ = 0;
            warned_this_intent_ = false;
        }
    } else if (m < cfg_.intent_off) {
        if (intent_low_since_ == 0) intent_low_since_ = t;
        if (secs(t - intent_low_since_) >= cfg_.intent_hold_s) intent_on_ = false;
    } else {
        intent_low_since_ = 0;
    }
    if (intent_on_) {
        last_intent_ns_ = t;
        st_.intent = intent_ema_cut_ > intent_ema_clip_ ? Instrument::kScissors : Instrument::kClipper;
    } else {
        st_.intent = Instrument::kNone;
    }
}

void Gate::decide(int64_t now, int64_t t_capture) {
    uint8_t missing = 0, unsure = 0;
    for (int c = 0; c < kNumCriteria; ++c) {
        if (st_.crit[c] != CritState::kSeen) missing |= 1u << c;
        if (st_.crit[c] == CritState::kUnsure) unsure |= 1u << c;
    }
    st_.missing_mask = missing;
    st_.unsure_mask = unsure;

    BlindReason why = BlindReason::kNone;
    if (reader_down_) {
        why = BlindReason::kReaderDown;
    } else if (!have_reading_) {
        st_.mode = Mode::kStarting;
        st_.blind = BlindReason::kNone;
        st_.t_decided_ns = now;
        return;
    } else {
        const bool arriving = secs(now - last_any_arrival_ns_) <= 2 * cfg_.stale_after_s;
        const bool stale = secs(now - last_fresh_capture_ns_) > cfg_.stale_after_s;
        if (arriving && (late_run_ >= cfg_.late_run_to_blind || (stale && late_run_ > 0)))
            why = BlindReason::kLate;  // readings still come, but too old to trust
        else if (stale)
            why = BlindReason::kNoSignal;
    }
    if (why == BlindReason::kNone && view_blind_) {
        why = view_bad_reason_;
    }

    st_.degraded = reader_down_ || (st_.reader_flags & kReaderNoWatchdog) ||
                   (reader_back_since_ != 0 && secs(now - reader_back_since_) < cfg_.reader_recover_s);
    if (!reader_down_ && reader_back_since_ != 0 && !st_.degraded) reader_back_since_ = 0;

    if (why != BlindReason::kNone) {
        set_blind(why, now);
        st_.t_decided_ns = now;
        return;
    }

    blind_spoken_this_episode_ = false;
    st_.blind = BlindReason::kNone;
    if (intent_on_ && missing != 0) {
        st_.mode = Mode::kWarn;
        const bool new_gap = (missing & ~last_warn_mask_) != 0;
        const bool may_repeat = last_warn_say_ns_ < 0 || secs(now - last_warn_say_ns_) >= cfg_.warn_repeat_s;
        if (!warned_this_intent_ || (new_gap && may_repeat)) {
            say(st_.intent == Instrument::kScissors ? Utterance::kHoldCut : Utterance::kHoldMissing, missing,
                now, t_capture);
            st_.warnings++;
            warned_this_intent_ = true;
            last_warn_mask_ = missing;
            last_warn_say_ns_ = now;
        }
    } else if (missing == 0) {
        st_.mode = Mode::kClear;
    } else {
        st_.mode = Mode::kWatching;
    }
    if (!intent_on_) last_warn_mask_ = 0;
    st_.t_decided_ns = now;
}

void Gate::set_blind(BlindReason why, int64_t now) {
    // Any loss of trustworthy video (no picture, frozen, dark, smoke, blur, late,
    // reader down) invalidates every latch, and nothing seen while blind counts:
    // after recovery each criterion must be re-observed on fresh frames.
    const bool entering = st_.mode != Mode::kBlind;
    reset_evidence(entering);
    if (entering) {
        blind_since_ = now;
        blind_spoken_this_episode_ = false;
    }
    const bool reason_changed = st_.blind != why;
    st_.mode = Mode::kBlind;
    st_.blind = why;

    if (why == BlindReason::kReaderDown) {
        if (!blind_spoken_this_episode_ || reason_changed) {
            say(Utterance::kReaderDown, 0, now, 0);
            blind_spoken_this_episode_ = true;
        }
        return;
    }
    if (blind_spoken_this_episode_) return;
    const bool long_enough = secs(now - blind_since_) >= cfg_.blind_speak_after_s;
    const bool instrument_near =
        last_intent_ns_ >= 0 && secs(now - last_intent_ns_) <= cfg_.blind_speak_if_intent_s;
    const bool may_repeat = last_blind_say_ns_ < 0 || secs(now - last_blind_say_ns_) >= cfg_.blind_repeat_s;
    if ((long_enough || instrument_near) && (may_repeat || instrument_near)) {
        say(Utterance::kCantSee, 0, now, 0);
        blind_spoken_this_episode_ = true;
        last_blind_say_ns_ = now;
    }
}

void Gate::say(Utterance u, uint8_t mask, int64_t now, int64_t t_capture) {
    st_.say = u;
    st_.say_missing_mask = mask;
    st_.say_seq++;
    st_.t_say_ns = now;
    st_.t_say_capture_ns = t_capture != 0 ? t_capture : last_fresh_capture_ns_;
}

bool Gate::publish(const GateState& b) {
    bool changed = b.mode != st_.mode || b.blind != st_.blind || b.say_seq != st_.say_seq ||
                   b.degraded != st_.degraded || b.intent != st_.intent || b.missing_mask != st_.missing_mask ||
                   b.late_readings != st_.late_readings;
    for (int c = 0; c < kNumCriteria; ++c) changed = changed || b.crit[c] != st_.crit[c];
    if (changed) st_.seq++;
    return changed;
}

const char* criterion_name(int c) {
    switch (c) {
        case kTwoStructures: return "Two structures";
        case kTriangle: return "Hepatocystic triangle";
        case kPlate: return "Cystic plate";
    }
    return "?";
}

const char* criterion_missing_line(int c) {
    switch (c) {
        case kTwoStructures: return "Two structures not confirmed";
        case kTriangle: return "Triangle not cleared";
        case kPlate: return "Cystic plate not shown";
    }
    return "?";
}

const char* mode_name(Mode m) {
    switch (m) {
        case Mode::kStarting: return "starting";
        case Mode::kWatching: return "watching";
        case Mode::kClear: return "clear";
        case Mode::kWarn: return "warn";
        case Mode::kBlind: return "blind";
    }
    return "?";
}

const char* blind_reason_text(BlindReason b) {
    switch (b) {
        case BlindReason::kNone: return "";
        case BlindReason::kNoSignal: return "No picture";
        case BlindReason::kReaderDown: return "Safety check restarting";
        case BlindReason::kLate: return "Running behind";
        case BlindReason::kDark: return "Too dark";
        case BlindReason::kSmoke: return "Smoke in the field";
        case BlindReason::kBlur: return "Lens fogged or blurred";
        case BlindReason::kFrozen: return "Picture frozen";
        case BlindReason::kGateOffline: return "Safety gate offline";
    }
    return "";
}

}  // namespace clearview
