// Frame hand-off between cv-scope (writer) and cv-reader (reader) through a
// POSIX shared-memory object. Same code on QNX (shm_open is native there) and
// on the Linux host. One writer; readers never block the writer: each slot
// carries a sequence lock and a reader that loses the race just retries on a
// newer frame. Only small results ever go over message passing.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace clearview {

constexpr uint32_t kRingMagic = 0x43565247;  // "CVRG"

struct RingHeader {
    uint32_t magic;
    uint32_t slots;
    uint32_t width, height, stride;  // RGB24, stride in bytes
    uint32_t slot_bytes;             // header + pixels, 64-byte aligned
    std::atomic<uint64_t> latest;    // frame_seq of the newest complete frame (0 = none)
    uint64_t pad[4];
};

struct SlotHeader {
    std::atomic<uint64_t> version;   // odd while being written
    uint64_t frame_seq;
    int64_t t_capture_ns;
    uint32_t width, height, stride;
    uint32_t pad;
};

struct FrameView {
    const uint8_t* rgb = nullptr;
    int width = 0, height = 0, stride = 0;
    uint64_t frame_seq = 0;
    int64_t t_capture_ns = 0;
};

class FrameRing {
public:
    FrameRing() = default;
    ~FrameRing();
    FrameRing(const FrameRing&) = delete;
    FrameRing& operator=(const FrameRing&) = delete;

    // Writer side: creates (or replaces) a named object (host build, tests).
    bool create(const std::string& name, int width, int height, int slots = 4);
    // Writer side, QNX: an anonymous object with no name in /dev/shmem. Readers get it
    // through a per-pid shm_create_handle() from cv-scope (qnx_platform.cpp, FrameLink).
    bool create_anonymous(int width, int height, int slots = 4);
    int fd() const { return fd_; }  // writer's descriptor (anonymous object only)
    // Reader side: read-only mapping by name (host), or of a descriptor the caller owns.
    bool open_readonly(const std::string& name);
    bool map_readonly(int fd);

    // Writer: copy one RGB24 frame in. Rows are copied, so any source stride works.
    void publish(const uint8_t* rgb, int src_stride, uint64_t frame_seq, int64_t t_capture_ns);
    // Writer: write in place (avoids a copy when the source can render directly).
    uint8_t* begin_write(uint64_t frame_seq, int64_t t_capture_ns);
    void end_write();

    uint64_t latest() const;
    // Reader: point `out` at the newest frame and return the slot version to
    // re-check after use. Returns false if there is no frame yet.
    bool peek_latest(FrameView& out, uint64_t& version) const;
    // Reader: true if the slot behind `view` was not overwritten since peek.
    bool still_valid(const FrameView& view, uint64_t version) const;

    int width() const { return hdr_ ? static_cast<int>(hdr_->width) : 0; }
    int height() const { return hdr_ ? static_cast<int>(hdr_->height) : 0; }

    // Reader: true if the writer has since replaced the object behind `name`
    // (cv-scope restarted). The caller then reopens.
    bool replaced() const;

    static void unlink(const std::string& name);

private:
    SlotHeader* slot(uint32_t i) const;
    uint8_t* pixels(uint32_t i) const;

    bool init(int fd, int width, int height, int slots);
    void unmap();

    void* base_ = nullptr;
    int fd_ = -1;
    size_t size_ = 0;
    RingHeader* hdr_ = nullptr;
    bool writer_ = false;
    std::string name_;
    unsigned long long ino_ = 0;
    uint32_t writing_ = 0;
};

}  // namespace clearview
