#include <time.h>

#include <cstdio>

#include "frame_source.h"

namespace clearview {

void Pacer::wait() {
    if (period_ns_ <= 0) return;
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    const int64_t t = static_cast<int64_t>(now.tv_sec) * 1000000000LL + now.tv_nsec;
    if (next_ == 0 || t - next_ > 5 * period_ns_) next_ = t;  // first frame, or we fell far behind
    timespec due{static_cast<time_t>(next_ / 1000000000LL), static_cast<long>(next_ % 1000000000LL)};
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, nullptr);
    next_ += period_ns_;
}

namespace {

class RawSource : public FrameSource {
public:
    RawSource(std::string p, int w, int h, double fps, bool loop)
        : path_(std::move(p)), w_(w), h_(h), loop_(loop), pacer_(fps) {}
    ~RawSource() override {
        if (f_) std::fclose(f_);
    }
    bool open(std::string* err) override {
        f_ = std::fopen(path_.c_str(), "rb");
        if (!f_ && err) *err = "cannot open " + path_;
        return f_ != nullptr;
    }
    int width() const override { return w_; }
    int height() const override { return h_; }
    bool next(uint8_t* rgb, int stride) override {
        pacer_.wait();
        for (int y = 0; y < h_; ++y) {
            if (std::fread(rgb + static_cast<size_t>(y) * stride, 1, static_cast<size_t>(w_) * 3, f_) !=
                static_cast<size_t>(w_) * 3) {
                if (!loop_ || y != 0) return false;
                std::rewind(f_);
                y = -1;
            }
        }
        return true;
    }

private:
    std::string path_;
    int w_, h_;
    bool loop_;
    Pacer pacer_;
    FILE* f_ = nullptr;
};

}  // namespace

std::unique_ptr<FrameSource> make_raw_source(const std::string& path, int w, int h, double fps, bool loop) {
    return std::make_unique<RawSource>(path, w, h, fps, loop);
}

}  // namespace clearview

#ifndef __QNX__
namespace clearview {
// libcamapi exists only on QNX; the host build has no camera path.
std::unique_ptr<FrameSource> make_camapi_source(int, int, int) { return nullptr; }
}  // namespace clearview
#endif
