// Message types, pulse codes and well-known paths shared by the QNX processes.
#pragma once

#include <sys/iomsg.h>
#include <sys/neutrino.h>

namespace clearview::platform {

// Above _IO_MAX so a stray I/O message can never be mistaken for a reading.
constexpr uint16_t kMsgReading = _IO_MAX + 0x43;
// cv-reader -> cv-ham broker, once per loop. Carries no pid: the broker reads the
// sender's pid and secpol type from the kernel (_msg_info), never from the message.
constexpr uint16_t kMsgBeat = _IO_MAX + 0x44;
struct WireBeat {
    uint16_t type;  // kMsgBeat
    uint16_t subtype;
    uint32_t seq;
};

// cv-reader / cv-monitor -> cv-scope: "give me the frame ring". The reply is an
// shm_handle_t made for the sender's pid only (shm_create_handle), so the ring has
// no name anywhere a login could pre-create or replace it.
constexpr uint16_t kMsgRingAsk = _IO_MAX + 0x45;
struct WireRingAsk {
    uint16_t type;  // kMsgRingAsk
    uint16_t subtype;
};

constexpr int kPulseReaderDown = _PULSE_CODE_MINAVAIL + 1;  // from HAM, to cv-gate
constexpr int kPulseFrame = _PULSE_CODE_MINAVAIL + 2;       // from cv-scope, to cv-reader

// Endpoints ("pid chid") live in a directory only the clearview services can write:
// root-owned, group `sensor` (521, the services' shared gid), mode 1770, made by
// cv-start.sh. Never /dev/shmem: it is 1777, so any login could plant or pre-create
// a file there. CLEARVIEW_RUN_DIR overrides the directory (tests).
constexpr const char* kRunDirDefault = "/var/run/clearview";
constexpr const char* kGateEndpoint = "gate.ep";
constexpr const char* kReaderEndpoint = "reader.ep";
constexpr const char* kScopeEndpoint = "scope.ep";  // cv-scope's ring-handle channel
// cv-ham --broker: the reader beats here (a message) and cv-ham beats HAM, so cv_reader_t needs no HAM access.
constexpr const char* kBeatBrokerEndpoint = "hb.ep";
constexpr const char* kStatePath = "/dev/clearview/state";    // binary GateState, blocking reads
constexpr const char* kStatusPath = "/dev/clearview/status";  // one line of text: `cat` it

// Publishes "pid chid" as `name` in the run directory (qnx_platform.cpp).
bool write_endpoint(const char* name, int chid);
// Reads one back, refusing it unless the directory is root-owned and not world-writable
// and the file is a regular file of one of our groups, writable only by its owner.
bool read_endpoint(const char* name, pid_t* pid, int* chid);

// Trace event numbers for the combined latency events: USERFIRST + this + point.
constexpr int kTraceLatencyBase = 100;

}  // namespace clearview::platform
