// Shared message and state types. Plain-old-data only: these structs cross
// process boundaries (QNX MsgSend, POSIX shm) byte for byte.
#pragma once

#include <cstdint>

namespace clearview {

// Model output order follows the datasets (Endoscapes2023, SAGES CVS 2024):
// C1 two structures, C2 hepatocystic triangle, C3 cystic plate.
// The UI shows them by name, in the order a surgeon checks them.
enum Criterion : int {
    kTwoStructures = 0,
    kTriangle = 1,
    kPlate = 2,
    kNumCriteria = 3,
};

enum QualityFlag : uint8_t {
    kQualityDark = 1u << 0,
    kQualitySmoke = 1u << 1,
    kQualityBlur = 1u << 2,
    kQualityGlare = 1u << 3,
    kQualityFrozen = 1u << 4,  // set by FreezeDetector: the picture has stopped changing
};

struct Quality {
    float luma = 0;       // mean luminance, 0..1
    float contrast = 0;   // luminance standard deviation, 0..1
    float sharpness = 0;  // mean absolute Laplacian, 0..1 scale
    float haze = 0;       // mean dark channel, 0..1 (smoke lifts it)
    float glare = 0;      // fraction of near-white pixels
    uint8_t flags = 0;    // QualityFlag bits
    uint8_t smoky_tiles = 0;  // of the 12 centre tiles, how many look like smoke
    uint8_t pad[2] = {0, 0};
};

enum ReaderFlag : uint8_t {
    kReaderNoWatchdog = 1u << 0,  // HAM heartbeat could not be set up: a hang would go unnoticed
};

constexpr uint32_t kReadingMagic = 0x43565244;  // "CVRD"

// cv-reader -> cv-gate, one per inferred frame.
struct Reading {
    uint32_t magic = kReadingMagic;
    uint16_t version = 1;
    uint16_t pad = 0;
    uint64_t frame_seq = 0;
    int64_t t_capture_ns = 0;  // CLOCK_MONOTONIC when the frame entered cv-scope
    int64_t t_read_ns = 0;     // CLOCK_MONOTONIC when inference finished
    float p[kNumCriteria] = {0, 0, 0};
    float p_clipper = 0;
    float p_scissors = 0;
    Quality q;
    uint32_t infer_us = 0;
    uint8_t reader_flags = 0;  // ReaderFlag bits
    uint8_t pad2[3] = {0, 0, 0};
};

enum class Mode : uint8_t {
    kStarting = 0,  // no reading yet
    kWatching,      // dissection under way, CVS not complete, nothing about to be clipped: silent
    kClear,         // all three criteria seen: silent
    kWarn,          // clip or cut is coming and CVS is not established: speak
    kBlind,         // cannot vouch for anything: fail safe
};

enum class BlindReason : uint8_t {
    kNone = 0,
    kNoSignal,    // no reading within the deadline (kernel timeout fired)
    kReaderDown,  // the inference process died; supervisor is restarting it
    kLate,        // readings keep arriving after their deadline
    kDark,
    kSmoke,
    kBlur,
    kFrozen,     // the same picture over and over: a stuck camera or capture path
    kGateOffline,  // never set by the gate; used by the monitor when the gate stops answering
};

enum class CritState : uint8_t {
    kNotSeen = 0,
    kUnsure,  // evidence in the uncertain band: treated as not established
    kSeen,
};

enum class Instrument : uint8_t { kNone = 0, kClipper, kScissors };

enum class Utterance : uint8_t {
    kNone = 0,
    kHoldMissing,   // "Hold the clip. <missing criteria>."
    kHoldCut,       // "Hold the scissors. <missing criteria>."
    kCantSee,       // "I can't see the field."
    kReaderDown,    // "Safety check restarting."
};

constexpr uint32_t kStateMagic = 0x43565354;  // "CVST"

// cv-gate -> monitor/voice (resource manager /dev/clearview on QNX).
struct GateState {
    uint32_t magic = kStateMagic;
    uint16_t version = 1;
    Mode mode = Mode::kStarting;
    BlindReason blind = BlindReason::kNone;
    uint64_t seq = 0;             // bumps on every published change
    uint64_t frame_seq = 0;       // frame behind the latest decision
    int64_t t_capture_ns = 0;
    int64_t t_decided_ns = 0;
    CritState crit[kNumCriteria] = {CritState::kNotSeen, CritState::kNotSeen, CritState::kNotSeen};
    float evidence[kNumCriteria] = {0, 0, 0};
    int64_t seen_at_ns[kNumCriteria] = {0, 0, 0};  // capture time of the last frame that confirmed it (latch or re-sighting)
    Instrument intent = Instrument::kNone;
    float intent_evidence = 0;
    uint8_t missing_mask = 0;     // bit i = criterion i not established
    uint8_t unsure_mask = 0;      // subset of missing_mask that is "can't confirm"
    bool degraded = false;        // reader restarted recently
    Utterance say = Utterance::kNone;
    uint8_t say_missing_mask = 0;
    uint8_t pad[2] = {0, 0};
    uint64_t say_seq = 0;         // bumps once per spoken line
    int64_t t_say_ns = 0;
    int64_t t_say_capture_ns = 0; // capture time of the frame that triggered the line
    uint32_t readings = 0;
    uint32_t late_readings = 0;
    uint32_t timeouts = 0;
    uint32_t reader_restarts = 0;
    uint32_t warnings = 0;
    uint32_t evidence_resets = 0;  // gaps / restarts that threw evidence away
    int64_t t_alive_ns = 0;        // gate loop heartbeat, updated every pass
    uint8_t reader_flags = 0;      // copied from the latest reading (kReaderNoWatchdog...)
    uint8_t pad4[7] = {0, 0, 0, 0, 0, 0, 0};
};

}  // namespace clearview
