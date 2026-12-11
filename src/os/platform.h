// The seam between the portable pipeline and the OS.
//
// QNX implementation (src/os/qnx): native message passing with a
// fixed-priority channel, pulses, TimerTimeout kernel timeouts, a resource
// manager at /dev/clearview, HAM, TraceEvent, slog2, SCHED_FIFO.
// Host implementation (src/os/host): Unix-domain sockets, a polled
// shared-memory state board, a fork/exec supervisor and a CSV trace file,
// so the whole pipeline runs and is tested on Linux before the SDK arrives.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "../core/frame_ring.h"
#include "../core/types.h"

namespace clearview::platform {

int64_t now_ns();  // CLOCK_MONOTONIC

// Run the calling thread SCHED_FIFO at `priority`. Returns false (and the
// thread keeps its normal policy) if the OS refuses.
bool set_realtime(int priority);

void log_info(const char* who, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void log_error(const char* who, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

// Latency evidence. QNX: TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, ...) so the
// markers land in the tracelogger .kev beside kernel scheduling events.
// Host: one CSV line per event in $CLEARVIEW_TRACE (if set).
enum TracePoint : int {
    kTraceFrameIn = 1,      // a = frame_seq          cv-scope published a frame
    kTraceReadStart = 2,    // a = frame_seq          cv-reader picked it up
    kTraceReadDone = 3,     // a = frame_seq, b = us  cv-reader finished inference
    kTraceGateDecide = 4,   // a = frame_seq, b = mode
    kTraceGateSay = 5,      // a = frame_seq, b = utterance
    kTraceGateTimeout = 6,  // a = consecutive timeouts
    kTraceVoiceStart = 7,   // a = say_seq, b = utterance   cv-voice began playback
    kTraceReaderDown = 8,
};
void trace(TracePoint p, uint32_t a = 0, uint32_t b = 0);
// Frame-to-warning latency for one spoken line: capture of the triggering frame
// to the moment playback starts. Encoded separately because 32-bit trace args
// cannot carry absolute nanoseconds.
void trace_latency(TracePoint p, uint64_t seq, int64_t latency_ns);

// ---- cv-reader -> cv-gate: one Reading per inferred frame ------------------

struct GateEvent {
    enum Kind { kReading, kReaderDown, kTimeout, kInterrupted, kError } kind = kTimeout;
    Reading reading;
};

class GateServer {
public:
    virtual ~GateServer() = default;
    virtual bool open(std::string* err) = 0;
    // Block until a reading or pulse arrives or `deadline_ns` (absolute,
    // CLOCK_MONOTONIC) passes. QNX: TimerTimeout + MsgReceive.
    virtual GateEvent receive(int64_t deadline_ns) = 0;
    static std::unique_ptr<GateServer> make();
};

class GateClient {
public:
    virtual ~GateClient() = default;
    virtual bool connect(std::string* err) = 0;
    // Synchronous: returns once the gate has taken the reading (QNX MsgSend).
    virtual bool send(const Reading& r) = 0;
    // True once the gate has refused this process as not its reader (QNX: EPERM):
    // a newer reader owns the endpoint, so this one should exit.
    virtual bool superseded() const { return false; }
    static std::unique_ptr<GateClient> make();
};

// ---- cv-scope -> cv-reader, cv-monitor: the frame ring and "frame N is in it" ----

class FrameLink {
public:
    virtual ~FrameLink() = default;
    // cv-scope: create the ring and offer it to clients. QNX: an anonymous shm object;
    // each client asks cv-scope's named channel for it and gets a handle made for its
    // own pid (shm_create_handle) after a secpol type check. Host: a named shm object.
    virtual bool offer(FrameRing& ring, int width, int height, int slots, std::string* err) = 0;
    virtual void ring(uint64_t frame_seq) = 0;  // QNX MsgSendPulse to the reader, never blocks
    // cv-reader (bell = true: frames ring this process) and cv-monitor: map the ring read-only.
    virtual bool join(FrameRing& ring, bool bell, std::string* err) = 0;
    // cv-scope restarted: map its new ring. True if `ring` changed.
    virtual bool rejoin(FrameRing& ring) = 0;
    virtual bool wait(int64_t timeout_ns, uint64_t* frame_seq) = 0;
    static std::unique_ptr<FrameLink> make(const std::string& ring_name);
};

// ---- cv-gate -> monitor, voice: the published GateState ---------------------

class StateBoard {
public:
    virtual ~StateBoard() = default;
    virtual bool serve(std::string* err) = 0;      // gate side (QNX: resmgr /dev/clearview)
    virtual void publish(const GateState& s) = 0;
    virtual bool attach(std::string* err) = 0;     // client side
    // Returns true with a state newer than `after_seq`, false on timeout.
    virtual bool next(GateState& out, uint64_t after_seq, int timeout_ms) = 0;
    static std::unique_ptr<StateBoard> make();
};

// ---- reader heartbeat (QNX HAM) ---------------------------------------------

class Heartbeat {
public:
    virtual ~Heartbeat() = default;
    // Two missed beats and the process is killed, so its restart path takes over
    // (QNX: HAM notify-signal SIGKILL; with --hb-broker the cv-ham broker owns the entity).
    virtual bool start(const char* entity, int64_t period_ns, std::string* err) = 0;
    virtual void beat() = 0;
    static std::unique_ptr<Heartbeat> make();
};

}  // namespace clearview::platform
