// Where frames come from. cv-scope picks one:
//   QNX:  libcamapi (Sensor Framework) -- a real camera, or on QEMU the
//         file-playback camera unit                       (src/os/qnx/camapi_source.cpp)
//   any:  raw RGB24 file, paced at its frame rate         (raw_source.cpp)
//   host: any video file through OpenCV                   (src/os/host/video_source.cpp)
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace clearview {

class FrameSource {
public:
    virtual ~FrameSource() = default;
    virtual bool open(std::string* err) = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
    // Block until the next frame and write it as packed RGB24. false = no more frames.
    virtual bool next(uint8_t* rgb, int stride) = 0;
};

std::unique_ptr<FrameSource> make_raw_source(const std::string& path, int w, int h, double fps, bool loop);
std::unique_ptr<FrameSource> make_video_source(const std::string& path, int w, int h, bool loop, double speed);
std::unique_ptr<FrameSource> make_camapi_source(int unit, int w, int h);

// Pacing helper shared by file sources: sleep until the frame's due time.
class Pacer {
public:
    explicit Pacer(double fps) : period_ns_(fps > 0 ? static_cast<int64_t>(1e9 / fps) : 0) {}
    void wait();
    void reset() { next_ = 0; }

private:
    int64_t period_ns_;
    int64_t next_ = 0;
};

}  // namespace clearview
