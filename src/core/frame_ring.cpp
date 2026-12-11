#include "frame_ring.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>
#include <new>

namespace clearview {

namespace {
constexpr size_t align64(size_t n) { return (n + 63) & ~size_t(63); }
}

FrameRing::~FrameRing() {
    unmap();
    if (fd_ >= 0) close(fd_);
}

void FrameRing::unmap() {
    if (base_) munmap(base_, size_);
    base_ = nullptr;
    hdr_ = nullptr;
}

void FrameRing::unlink(const std::string& name) { shm_unlink(name.c_str()); }

bool FrameRing::create(const std::string& name, int width, int height, int slots) {
    shm_unlink(name.c_str());
    // 0640: the reader opens read-only; the security policy decides who may.
    const int fd = shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0640);
    if (fd < 0) return false;
    const bool ok = init(fd, width, height, slots);
    close(fd);
    return ok;
}

bool FrameRing::create_anonymous(int width, int height, int slots) {
#ifdef SHM_ANON
    const int fd = shm_open(SHM_ANON, O_RDWR | O_CREAT, 0600);
    if (fd < 0) return false;
    if (!init(fd, width, height, slots)) {
        close(fd);
        return false;
    }
    fd_ = fd;
    return true;
#else
    (void)width, (void)height, (void)slots;
    return false;
#endif
}

bool FrameRing::init(int fd, int width, int height, int slots) {
    const uint32_t stride = static_cast<uint32_t>(width) * 3;
    const size_t slot_bytes = align64(sizeof(SlotHeader)) + align64(static_cast<size_t>(stride) * height);
    size_ = align64(sizeof(RingHeader)) + slot_bytes * slots;
    if (ftruncate(fd, static_cast<off_t>(size_)) != 0) return false;
    base_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (base_ == MAP_FAILED) {
        base_ = nullptr;
        return false;
    }
    std::memset(base_, 0, size_);
    hdr_ = new (base_) RingHeader();
    hdr_->slots = static_cast<uint32_t>(slots);
    hdr_->width = static_cast<uint32_t>(width);
    hdr_->height = static_cast<uint32_t>(height);
    hdr_->stride = stride;
    hdr_->slot_bytes = static_cast<uint32_t>(slot_bytes);
    hdr_->latest.store(0, std::memory_order_relaxed);
    for (int i = 0; i < slots; ++i) new (slot(i)) SlotHeader();
    std::atomic_thread_fence(std::memory_order_release);
    hdr_->magic = kRingMagic;
    writer_ = true;
    return true;
}

bool FrameRing::open_readonly(const std::string& name) {
    const int fd = shm_open(name.c_str(), O_RDONLY, 0);
    if (fd < 0) return false;
    struct stat st {};
    // Only a ring created by this uid or root is trusted (no foreign object under our name).
    const bool owner_ok = fstat(fd, &st) == 0 && (st.st_uid == geteuid() || st.st_uid == 0 || st.st_gid == getegid()) &&
                          (st.st_mode & S_IWOTH) == 0;
    const bool ok = owner_ok && map_readonly(fd);
    if (ok) {
        name_ = name;
        ino_ = static_cast<unsigned long long>(st.st_ino);
    }
    close(fd);
    return ok;
}

bool FrameRing::map_readonly(int fd) {
    unmap();
    struct stat st {};
    if (fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(RingHeader))) return false;
    size_ = static_cast<size_t>(st.st_size);
    base_ = mmap(nullptr, size_, PROT_READ, MAP_SHARED, fd, 0);
    if (base_ == MAP_FAILED) {
        base_ = nullptr;
        return false;
    }
    hdr_ = static_cast<RingHeader*>(base_);
    const size_t need = align64(sizeof(RingHeader)) + static_cast<size_t>(hdr_->slot_bytes) * hdr_->slots;
    if (hdr_->magic != kRingMagic || hdr_->slots == 0 || need > size_) {
        unmap();
        return false;
    }
    return true;
}

bool FrameRing::replaced() const {
    if (name_.empty()) return false;
    const int fd = shm_open(name_.c_str(), O_RDONLY, 0);
    if (fd < 0) return false;  // gone, not replaced: keep the old mapping until a new one appears
    struct stat st {};
    const bool differs = fstat(fd, &st) == 0 && static_cast<unsigned long long>(st.st_ino) != ino_;
    close(fd);
    return differs;
}

SlotHeader* FrameRing::slot(uint32_t i) const {
    return reinterpret_cast<SlotHeader*>(static_cast<uint8_t*>(base_) + align64(sizeof(RingHeader)) +
                                         static_cast<size_t>(hdr_->slot_bytes) * i);
}

uint8_t* FrameRing::pixels(uint32_t i) const {
    return reinterpret_cast<uint8_t*>(slot(i)) + align64(sizeof(SlotHeader));
}

uint8_t* FrameRing::begin_write(uint64_t frame_seq, int64_t t_capture_ns) {
    writing_ = static_cast<uint32_t>(frame_seq % hdr_->slots);
    SlotHeader* s = slot(writing_);
    s->version.fetch_add(1, std::memory_order_acq_rel);  // now odd
    std::atomic_thread_fence(std::memory_order_release);
    s->frame_seq = frame_seq;
    s->t_capture_ns = t_capture_ns;
    s->width = hdr_->width;
    s->height = hdr_->height;
    s->stride = hdr_->stride;
    return pixels(writing_);
}

void FrameRing::end_write() {
    SlotHeader* s = slot(writing_);
    std::atomic_thread_fence(std::memory_order_release);
    s->version.fetch_add(1, std::memory_order_acq_rel);  // even again
    hdr_->latest.store(s->frame_seq, std::memory_order_release);
}

void FrameRing::publish(const uint8_t* rgb, int src_stride, uint64_t frame_seq, int64_t t_capture_ns) {
    uint8_t* dst = begin_write(frame_seq, t_capture_ns);
    const size_t row = hdr_->stride;
    for (uint32_t y = 0; y < hdr_->height; ++y)
        std::memcpy(dst + y * row, rgb + static_cast<size_t>(y) * src_stride, row);
    end_write();
}

uint64_t FrameRing::latest() const { return hdr_ ? hdr_->latest.load(std::memory_order_acquire) : 0; }

bool FrameRing::peek_latest(FrameView& out, uint64_t& version) const {
    if (!hdr_) return false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const uint64_t seq = hdr_->latest.load(std::memory_order_acquire);
        if (seq == 0) return false;
        const uint32_t i = static_cast<uint32_t>(seq % hdr_->slots);
        const SlotHeader* s = slot(i);
        const uint64_t v = s->version.load(std::memory_order_acquire);
        if (v & 1) continue;  // being written; the writer has moved on
        std::atomic_thread_fence(std::memory_order_acquire);
        out.frame_seq = s->frame_seq;
        out.t_capture_ns = s->t_capture_ns;
        out.width = static_cast<int>(s->width);
        out.height = static_cast<int>(s->height);
        out.stride = static_cast<int>(s->stride);
        out.rgb = pixels(i);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s->version.load(std::memory_order_acquire) != v || out.frame_seq != seq) continue;
        version = v;
        return true;
    }
    return false;
}

bool FrameRing::still_valid(const FrameView& view, uint64_t version) const {
    const uint32_t i = static_cast<uint32_t>(view.frame_seq % hdr_->slots);
    std::atomic_thread_fence(std::memory_order_acquire);
    return slot(i)->version.load(std::memory_order_acquire) == version;
}

}  // namespace clearview
