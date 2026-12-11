// libcamapi frames for cv-scope, event mode: the Sensor Framework delivers a
// pulse per frame on our own channel, we take the buffer, convert it into the
// ring's RGB24 layout and give the buffer back at once.
//
// On the QEMU image, camera unit 2 plays an uncompressed video file through
// the Sensor Framework (file format and sensor config: docs/build.md 3d, still TODO). On a Raspberry Pi 5 the same code reads the CSI or USB camera.
// Run on QNX 8.0 QEMU with file cameras; written from the camera_example2_events sample and the
// camera API headers it uses.
#include <camera/camera_api.h>
#include <errno.h>
#include <string.h>
#include <sys/neutrino.h>

#include <algorithm>
#include <string>

#include "../../apps/frame_source.h"

namespace clearview {

namespace {

constexpr int kPulseData = _PULSE_CODE_MINAVAIL + 7;
constexpr int kPulseStatus = _PULSE_CODE_MINAVAIL + 8;

inline uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

class CamapiSource : public FrameSource {
public:
    CamapiSource(int unit, int w, int h) : unit_(unit), want_w_(w), want_h_(h) {}
    ~CamapiSource() override {
        if (handle_ != CAMERA_HANDLE_INVALID) {
            camera_stop_viewfinder(handle_);
            camera_close(handle_);
        }
    }

    bool open(std::string* err) override {
        if (camera_open(static_cast<camera_unit_t>(unit_), CAMERA_MODE_DREAD | CAMERA_MODE_PREAD | CAMERA_MODE_PWRITE, &handle_) != CAMERA_EOK) {
            if (err) *err = "camera_open unit " + std::to_string(unit_);
            return false;
        }
        // Ask for a 32-bit RGB format; fall back to whatever the unit gives.
        (void)camera_set_vf_property(handle_, CAMERA_IMGPROP_FORMAT, CAMERA_FRAMETYPE_BGR8888);
        if (camera_start_viewfinder(handle_, nullptr, nullptr, nullptr) != CAMERA_EOK) {
            if (err) *err = "camera_start_viewfinder";
            return false;
        }
        // Fixed priority: a pulse otherwise sets the receiving thread to the sender's
        // priority, and the sensor service sends at 10, which on QEMU dragged cv-scope
        // from its 30 down to 10 (seen with pidin on the first target run).
        chid_ = ChannelCreate(_NTO_CHF_PRIVATE | _NTO_CHF_FIXED_PRIORITY);
        coid_ = ConnectAttach(0, 0, chid_, _NTO_SIDE_CHANNEL, 0);
        struct sigevent data_ev, status_ev;
        SIGEV_PULSE_INIT(&data_ev, coid_, -1, kPulseData, nullptr);
        SIGEV_PULSE_INIT(&status_ev, coid_, -1, kPulseStatus, nullptr);
        if (camera_enable_viewfinder_event(handle_, CAMERA_EVENTMODE_READONLY, &data_key_, &data_ev) != CAMERA_EOK) {
            if (err) *err = "camera_enable_viewfinder_event";
            return false;
        }
        (void)camera_enable_status_event(handle_, &status_key_, &status_ev);
        // Ring size: the caller's request if given, else the camera's own.
        camera_buffer_t b;
        if (!wait_buffer(b)) {
            if (err) *err = "no first frame from camera: " + last_err_;
            return false;
        }
        cam_w_ = frame_w(b);
        cam_h_ = frame_h(b);
        if (want_w_ <= 0 || want_h_ <= 0) {
            want_w_ = cam_w_;
            want_h_ = cam_h_;
        }
        camera_return_buffer(handle_, &b);
        return true;
    }

    int width() const override { return want_w_; }
    int height() const override { return want_h_; }

    bool next(uint8_t* rgb, int stride) override {
        camera_buffer_t b;
        if (!wait_buffer(b)) return false;
        convert(b, rgb, stride);
        camera_return_buffer(handle_, &b);  // hand it back before anything slow happens
        return true;
    }

private:
    bool wait_buffer(camera_buffer_t& b) {
        for (;;) {
            struct _pulse p;
            uint64_t ns = 1000000000ULL;  // a camera that says nothing for 1 s is a lost picture
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, nullptr, &ns, nullptr);
            if (MsgReceivePulse(chid_, &p, sizeof p, nullptr) == -1) {
                // ETIMEDOUT: keep waiting; the gate's own deadline reports the loss.
                // EINTR: a fault-injection signal (SIGUSR1/2) landed here.
                if (errno == ETIMEDOUT || errno == EINTR) continue;
                last_err_ = std::string("MsgReceivePulse: ") + strerror(errno);
                return false;
            }
            if (p.code == kPulseData) {
                const camera_error_t e = camera_get_viewfinder_buffers(handle_, data_key_, &b, nullptr);
                if (e != CAMERA_EOK) {
                    last_err_ = "camera_get_viewfinder_buffers: " + std::to_string(static_cast<int>(e));
                    return false;
                }
                return true;
            }
            // status pulses: ignore here; the gate's own deadline covers a stalled camera
        }
    }

    static int frame_w(const camera_buffer_t& b) {
        switch (b.frametype) {
            case CAMERA_FRAMETYPE_RGB8888: return static_cast<int>(b.framedesc.rgb8888.width);
            case CAMERA_FRAMETYPE_BGR8888: return static_cast<int>(b.framedesc.bgr8888.width);
            case CAMERA_FRAMETYPE_YCBYCR: return static_cast<int>(b.framedesc.ycbycr.width);
            case CAMERA_FRAMETYPE_CBYCRY: return static_cast<int>(b.framedesc.cbycry.width);
            default: return 0;
        }
    }
    static int frame_h(const camera_buffer_t& b) {
        switch (b.frametype) {
            case CAMERA_FRAMETYPE_RGB8888: return static_cast<int>(b.framedesc.rgb8888.height);
            case CAMERA_FRAMETYPE_BGR8888: return static_cast<int>(b.framedesc.bgr8888.height);
            case CAMERA_FRAMETYPE_YCBYCR: return static_cast<int>(b.framedesc.ycbycr.height);
            case CAMERA_FRAMETYPE_CBYCRY: return static_cast<int>(b.framedesc.cbycry.height);
            default: return 0;
        }
    }

    // Nearest-neighbour scale + colour conversion into packed RGB24.
    void convert(const camera_buffer_t& b, uint8_t* out, int out_stride) {
        const int sw = frame_w(b), sh = frame_h(b);
        if (sw <= 0 || sh <= 0) return;
        for (int y = 0; y < want_h_; ++y) {
            const int sy = y * sh / want_h_;
            uint8_t* o = out + static_cast<size_t>(y) * out_stride;
            for (int x = 0; x < want_w_; ++x) {
                const int sx = x * sw / want_w_;
                uint8_t r = 0, g = 0, bl = 0;
                switch (b.frametype) {
                    case CAMERA_FRAMETYPE_RGB8888: {
                        const uint8_t* p = b.framebuf + sy * b.framedesc.rgb8888.stride + 4 * sx;
                        r = p[0]; g = p[1]; bl = p[2];
                        break;
                    }
                    case CAMERA_FRAMETYPE_BGR8888: {
                        const uint8_t* p = b.framebuf + sy * b.framedesc.bgr8888.stride + 4 * sx;
                        bl = p[0]; g = p[1]; r = p[2];
                        break;
                    }
                    case CAMERA_FRAMETYPE_YCBYCR:
                    case CAMERA_FRAMETYPE_CBYCRY: {
                        const bool yfirst = b.frametype == CAMERA_FRAMETYPE_YCBYCR;
                        const uint32_t st = yfirst ? b.framedesc.ycbycr.stride : b.framedesc.cbycry.stride;
                        const uint8_t* p = b.framebuf + sy * st + 4 * (sx / 2);
                        const int Y = yfirst ? p[(sx & 1) ? 2 : 0] : p[(sx & 1) ? 3 : 1];
                        const int cb = (yfirst ? p[1] : p[0]) - 128, cr = (yfirst ? p[3] : p[2]) - 128;
                        r = clamp8(Y + ((359 * cr) >> 8));
                        g = clamp8(Y - ((88 * cb + 183 * cr) >> 8));
                        bl = clamp8(Y + ((454 * cb) >> 8));
                        break;
                    }
                    default:
                        break;
                }
                o[3 * x] = r;
                o[3 * x + 1] = g;
                o[3 * x + 2] = bl;
            }
        }
    }

    int unit_;
    int want_w_, want_h_;
    int cam_w_ = 0, cam_h_ = 0;
    camera_handle_t handle_ = CAMERA_HANDLE_INVALID;
    camera_eventkey_t data_key_ = -1, status_key_ = -1;
    int chid_ = -1, coid_ = -1;
    std::string last_err_;
};

}  // namespace

std::unique_ptr<FrameSource> make_camapi_source(int unit, int w, int h) {
    return std::make_unique<CamapiSource>(unit, w, h);
}

}  // namespace clearview
