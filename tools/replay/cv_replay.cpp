// cv-replay: the reader and the gate in one process over a video file, timed
// by the video's own clock instead of the wall clock. Same model, same
// preprocessing, same gate code as the live pipeline; no IPC, no real time.
// Used for offline evaluation and to check what the gate would have said.
//
//   cv-replay --video clip.mp4 --model m.onnx [--rate 10] [--latency-ms 60] > timeline.jsonl
//   cv-replay --raw - --size 854x480 --fps 30 --raw-step 3 ...      (no OpenCV; QNX build)
// --raw reads packed RGB24 frames from a file or stdin. Each frame in it is every
// --raw-step'th frame of the source video (ffmpeg select='not(mod(n,3))'), so frame
// k is source frame k*step, timed as in --video mode. The same bytes fed to the host
// and the QNX build must give the same timeline.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef CLEARVIEW_OPENCV_VIDEO
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#endif

#include "../../src/apps/args.h"
#include "core/cvs_model.h"
#include "core/gate.h"
#include "core/quality.h"

using namespace clearview;

namespace {

// Gate knobs that tools/eval/replay_vs_raters.py tunes on validation clips.
void apply_config(const Args& a, GateConfig& c) {
    if (const char* v = a.get("--hi")) std::sscanf(v, "%f,%f,%f", &c.crit_hi[0], &c.crit_hi[1], &c.crit_hi[2]);
    if (const char* v = a.get("--lo")) std::sscanf(v, "%f,%f,%f", &c.crit_lo[0], &c.crit_lo[1], &c.crit_lo[2]);
    c.confirm_s = a.num("--confirm-s", c.confirm_s);
    c.refresh_s = a.num("--refresh-s", c.refresh_s);
    c.revoke_s = a.num("--revoke-s", c.revoke_s);
    c.crit_tau_s = a.num("--tau-s", c.crit_tau_s);
}

double field(const char* line, const char* key, int index = 0) {
    const char* p = std::strstr(line, key);
    if (!p) return 0;
    p += std::strlen(key);
    for (int i = 0; i < index; ++i) p = std::strchr(p, ',') + 1;
    return std::strtod(p, nullptr);
}

void print_line(uint64_t idx, int64_t t, const float* p5, const Quality& q, const GateState& s, bool spoke,
                float change, uint32_t micros) {
    std::printf("{\"frame\":%llu,\"t\":%.3f,\"p\":[%.4f,%.4f,%.4f,%.4f,%.4f],\"q\":{\"luma\":%.3f,\"contrast\":%.3f,"
                "\"haze\":%.3f,\"sharp\":%.4f,\"flags\":%u},\"mode\":\"%s\",\"blind\":%d,\"crit\":[%d,%d,%d],"
                "\"ev\":[%.3f,%.3f,%.3f],\"change\":%.5f,\"intent\":%d,\"missing\":%u,\"say\":%d,\"spoke\":%s,"
                "\"infer_us\":%u}\n",
                static_cast<unsigned long long>(idx), (t - 1000000000LL) / 1e9, p5[0], p5[1], p5[2], p5[3], p5[4],
                q.luma, q.contrast, q.haze, q.sharpness, q.flags, mode_name(s.mode), static_cast<int>(s.blind),
                static_cast<int>(s.crit[0]), static_cast<int>(s.crit[1]), static_cast<int>(s.crit[2]), s.evidence[0],
                s.evidence[1], s.evidence[2], change, static_cast<int>(s.intent), s.missing_mask,
                static_cast<int>(s.say), spoke ? "true" : "false", micros);
}

// Re-run only the gate over readings saved by an earlier replay: lets the gate's
// timing be tuned without re-running the model.
int replay_readings(const char* path, const Args& a, double latency_ms) {
    FILE* f = std::fopen(path, "r");
    if (!f) return 1;
    GateConfig cfg;
    apply_config(a, cfg);
    Gate gate(cfg);
    char line[2048];
    uint64_t said = 0;
    while (std::fgets(line, sizeof line, f)) {
        Reading r;
        r.frame_seq = static_cast<uint64_t>(field(line, "\"frame\":"));
        const int64_t t = static_cast<int64_t>(field(line, "\"t\":") * 1e9 + 0.5) + 1000000000LL;
        r.t_capture_ns = t;
        float p5[5];
        for (int k = 0; k < 5; ++k) p5[k] = static_cast<float>(field(line, "\"p\":[", k));
        r.p[0] = p5[0];
        r.p[1] = p5[1];
        r.p[2] = p5[2];
        r.p_clipper = p5[3];
        r.p_scissors = p5[4];
        r.q.flags = static_cast<uint8_t>(field(line, "\"flags\":"));
        gate.on_reading(r, t + static_cast<int64_t>(latency_ms * 1e6));
        const bool spoke = gate.state().say_seq != said;
        said = gate.state().say_seq;
        print_line(r.frame_seq, t, p5, r.q, gate.state(), spoke, static_cast<float>(field(line, "\"change\":")), 0);
    }
    std::fclose(f);
    return 0;
}

}  // namespace

struct Replay {
    CvsModel model;
    Gate gate;
    FreezeDetector freeze;
    double fps = 25, latency_ms = 60;
    uint64_t said = 0;
    explicit Replay(const GateConfig& c) : gate(c) {}

    bool frame(uint64_t idx, const uint8_t* rgb, int w, int h, int stride) {
        const int64_t t = static_cast<int64_t>(idx * 1e9 / fps) + 1000000000LL;
        ModelOutput out;
        std::string err;
        if (!model.run(rgb, w, h, stride, out, &err)) {
            std::fprintf(stderr, "inference: %s\n", err.c_str());
            return false;
        }
        Reading r;
        r.frame_seq = idx;
        r.t_capture_ns = t;
        for (int k = 0; k < 3; ++k) r.p[k] = out.p[k];
        r.p_clipper = out.p[3];
        r.p_scissors = out.p[4];
        r.q = assess_quality(rgb, w, h, stride);
        float change = 0;
        if (freeze.update(rgb, w, h, stride, t, &change)) r.q.flags |= kQualityFrozen;
        gate.on_reading(r, t + static_cast<int64_t>(latency_ms * 1e6));
        const GateState& s = gate.state();
        const bool spoke = s.say_seq != said;
        said = s.say_seq;
        const float p5[5] = {out.p[0], out.p[1], out.p[2], out.p[3], out.p[4]};
        print_line(idx, t, p5, r.q, s, spoke, change, out.micros);
        return true;
    }
};

int main(int argc, char** argv) {
    Args a{argc, argv};
    const char* video = a.get("--video");
    const char* raw = a.get("--raw");
    if (const char* readings = a.get("--readings")) return replay_readings(readings, a, a.num("--latency-ms", 60));
    const char* model_path = a.get("--model", "models/clearview_reader.onnx");
    const double rate = a.num("--rate", 10);  // readings per second, as the reader would manage
    if (!video && !raw) {
        std::fprintf(stderr, "usage: cv-replay --video f.mp4 | --raw f.rgb|- --size WxH --fps F --raw-step N"
                             " [--model m.onnx] [--rate 10] [--threads 4]\n");
        return 1;
    }
    GateConfig cfg;
    apply_config(a, cfg);
    Replay rp(cfg);
    rp.latency_ms = a.num("--latency-ms", 60);  // modelled capture -> gate delay
    std::string err;
    if (!rp.model.load(model_path, static_cast<int>(a.num("--threads", 4)), &err)) {
        std::fprintf(stderr, "model: %s\n", err.c_str());
        return 2;
    }
    if (raw) {
        int w = 854, h = 480;
        if (const char* sz = a.get("--size")) std::sscanf(sz, "%dx%d", &w, &h);
        rp.fps = a.num("--fps", 30);
        const uint64_t step = static_cast<uint64_t>(std::max(1.0, a.num("--raw-step", 1)));
        FILE* f = std::strcmp(raw, "-") == 0 ? stdin : std::fopen(raw, "rb");
        if (!f) {
            std::fprintf(stderr, "cannot open %s\n", raw);
            return 1;
        }
        std::vector<uint8_t> buf(static_cast<size_t>(w) * h * 3);
        for (uint64_t k = 0; std::fread(buf.data(), 1, buf.size(), f) == buf.size(); ++k)
            if (!rp.frame(k * step, buf.data(), w, h, w * 3)) return 3;
        return 0;
    }
#ifdef CLEARVIEW_OPENCV_VIDEO
    cv::VideoCapture cap(video);
    if (!cap.isOpened()) {
        std::fprintf(stderr, "cannot open %s\n", video);
        return 1;
    }
    double fps = cap.get(cv::CAP_PROP_FPS);
    if (!(fps > 0.5 && fps < 240)) fps = 25;
    rp.fps = fps;
    const int step = std::max(1, static_cast<int>(fps / rate + 0.5));
    cv::Mat bgr, rgb;
    uint64_t n = 0;
    while (cap.read(bgr)) {
        const uint64_t idx = n++;
        if (idx % static_cast<uint64_t>(step)) continue;
        cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
        if (!rp.frame(idx, rgb.data, rgb.cols, rgb.rows, static_cast<int>(rgb.step))) return 3;
    }
    return 0;
#else
    (void)rate;
    std::fprintf(stderr, "built without OpenCV video: use --raw\n");
    return 1;
#endif
}
