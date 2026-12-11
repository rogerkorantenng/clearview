// Host-only: decode any video with OpenCV, scale to the ring size, pace at
// the file's frame rate (times `speed`). Not built for QNX, where frames come
// from libcamapi.
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include "../../apps/frame_source.h"

namespace clearview {

namespace {

class VideoSource : public FrameSource {
public:
    VideoSource(std::string p, int w, int h, bool loop, double speed)
        : path_(std::move(p)), w_(w), h_(h), loop_(loop), speed_(speed), pacer_(0) {}
    bool open(std::string* err) override {
        if (!cap_.open(path_)) {
            if (err) *err = "cannot open video " + path_;
            return false;
        }
        double fps = cap_.get(cv::CAP_PROP_FPS);
        if (!(fps > 1 && fps < 240)) fps = 25;
        fps_ = fps;
        pacer_ = Pacer(speed_ > 0 ? fps * speed_ : 0);
        if (w_ <= 0) w_ = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_WIDTH));
        if (h_ <= 0) h_ = static_cast<int>(cap_.get(cv::CAP_PROP_FRAME_HEIGHT));
        return true;
    }
    int width() const override { return w_; }
    int height() const override { return h_; }
    double fps() const { return fps_; }
    bool next(uint8_t* rgb, int stride) override {
        cv::Mat bgr;
        if (!cap_.read(bgr) || bgr.empty()) {
            if (!loop_) return false;
            cap_.set(cv::CAP_PROP_POS_FRAMES, 0);
            pacer_.reset();
            if (!cap_.read(bgr) || bgr.empty()) return false;
        }
        pacer_.wait();
        cv::Mat dst(h_, w_, CV_8UC3, rgb, static_cast<size_t>(stride));
        if (bgr.cols != w_ || bgr.rows != h_) {
            cv::Mat scaled;
            cv::resize(bgr, scaled, cv::Size(w_, h_), 0, 0, cv::INTER_AREA);
            cv::cvtColor(scaled, dst, cv::COLOR_BGR2RGB);
        } else {
            cv::cvtColor(bgr, dst, cv::COLOR_BGR2RGB);
        }
        return true;
    }

private:
    std::string path_;
    int w_, h_;
    bool loop_;
    double speed_;
    double fps_ = 25;
    Pacer pacer_;
    cv::VideoCapture cap_;
};

}  // namespace

std::unique_ptr<FrameSource> make_video_source(const std::string& path, int w, int h, bool loop, double speed) {
    return std::make_unique<VideoSource>(path, w, h, loop, speed);
}

}  // namespace clearview
