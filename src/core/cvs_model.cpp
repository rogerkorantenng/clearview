#include "cvs_model.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>

#ifdef CLEARVIEW_WITH_ORT
#include <onnxruntime_cxx_api.h>
#endif

namespace clearview {

void preprocess_rgb(const uint8_t* rgb, int w, int h, int stride, float* chw, int ow, int oh) {
    static const float mean[3] = {0.485f, 0.456f, 0.406f};
    static const float inv_std[3] = {1.f / 0.229f, 1.f / 0.224f, 1.f / 0.225f};

    // Step 1: integer box average when the source is at least twice the target,
    // so a 1280x720 camera frame and a 455x256 training jpeg land close together.
    // Python twin: F.avg_pool2d(k, k) (floor sizes) in tools/train/dataset.py.
    const int k = std::max(1, std::min(w / ow, h / oh));
    const int bw = w / k, bh = h / k;
    thread_local std::vector<float> box;
    box.resize(static_cast<size_t>(bw) * bh * 3);
    const float inv = 1.f / (255.f * k * k);
    for (int y = 0; y < bh; ++y) {
        for (int x = 0; x < bw; ++x) {
            float s[3] = {0, 0, 0};
            for (int dy = 0; dy < k; ++dy) {
                const uint8_t* p = rgb + static_cast<size_t>(y * k + dy) * stride + 3 * x * k;
                for (int dx = 0; dx < k; ++dx, p += 3) {
                    s[0] += p[0];
                    s[1] += p[1];
                    s[2] += p[2];
                }
            }
            float* d = &box[(static_cast<size_t>(y) * bw + x) * 3];
            d[0] = s[0] * inv;
            d[1] = s[1] * inv;
            d[2] = s[2] * inv;
        }
    }

    // Step 2: bilinear, half-pixel centres, as torch interpolate(align_corners=False, antialias=False).
    const float sx = static_cast<float>(bw) / ow, sy = static_cast<float>(bh) / oh;
    const size_t plane = static_cast<size_t>(ow) * oh;
    for (int y = 0; y < oh; ++y) {
        float fy = std::max(0.f, (y + 0.5f) * sy - 0.5f);
        const int y0 = std::min(static_cast<int>(fy), bh - 1);
        const int y1 = std::min(y0 + 1, bh - 1);
        const float wy = fy - y0;
        const float* r0 = &box[static_cast<size_t>(y0) * bw * 3];
        const float* r1 = &box[static_cast<size_t>(y1) * bw * 3];
        for (int x = 0; x < ow; ++x) {
            float fx = std::max(0.f, (x + 0.5f) * sx - 0.5f);
            const int x0 = std::min(static_cast<int>(fx), bw - 1);
            const int x1 = std::min(x0 + 1, bw - 1);
            const float wx = fx - x0;
            for (int c = 0; c < 3; ++c) {
                const float a = r0[3 * x0 + c] * (1 - wx) + r0[3 * x1 + c] * wx;
                const float b = r1[3 * x0 + c] * (1 - wx) + r1[3 * x1 + c] * wx;
                const float v = a * (1 - wy) + b * wy;
                chw[c * plane + static_cast<size_t>(y) * ow + x] = (v - mean[c]) * inv_std[c];
            }
        }
    }
}

#ifdef CLEARVIEW_WITH_ORT

struct CvsModel::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "cv-reader"};
    std::unique_ptr<Ort::Session> session;
    Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::string in_name, out_name;
};

CvsModel::CvsModel() : impl_(new Impl), input_(static_cast<size_t>(3) * kModelW * kModelH) {}
CvsModel::~CvsModel() = default;

bool CvsModel::load(const std::string& path, int threads, std::string* err) {
    try {
        Ort::SessionOptions so;
        so.SetIntraOpNumThreads(threads);
        so.SetInterOpNumThreads(1);
        // ORT pool threads busy-spin between runs by default. They inherit the
        // reader's SCHED_FIFO priority and would starve everything below it.
        so.AddConfigEntry("session.intra_op.allow_spinning", "0");
        so.AddConfigEntry("session.inter_op.allow_spinning", "0");
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        impl_->session.reset(new Ort::Session(impl_->env, path.c_str(), so));
        Ort::AllocatorWithDefaultOptions alloc;
        impl_->in_name = impl_->session->GetInputNameAllocated(0, alloc).get();
        impl_->out_name = impl_->session->GetOutputNameAllocated(0, alloc).get();
        auto shape = impl_->session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        if (shape.size() != 2 || shape[1] != kModelOutputs) {
            if (err) *err = "model output is not [N,5]";
            return false;
        }
    } catch (const Ort::Exception& e) {
        if (err) *err = e.what();
        return false;
    }
    return true;
}

bool CvsModel::run_tensor(const float* chw, ModelOutput& out, std::string* err) {
    if (!impl_->session) {
        if (err) *err = "model not loaded";
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    try {
        const int64_t shape[4] = {1, 3, kModelH, kModelW};
        Ort::Value in = Ort::Value::CreateTensor<float>(impl_->mem, const_cast<float*>(chw),
                                                        static_cast<size_t>(3) * kModelW * kModelH, shape, 4);
        const char* in_names[] = {impl_->in_name.c_str()};
        const char* out_names[] = {impl_->out_name.c_str()};
        auto res = impl_->session->Run(Ort::RunOptions{nullptr}, in_names, &in, 1, out_names, 1);
        const float* p = res[0].GetTensorData<float>();
        for (int i = 0; i < kModelOutputs; ++i) out.p[i] = p[i];
    } catch (const Ort::Exception& e) {
        if (err) *err = e.what();
        return false;
    }
    out.micros = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
    return true;
}

#else  // built without ONNX Runtime: the reader refuses to run rather than invent numbers

struct CvsModel::Impl {};
CvsModel::CvsModel() : impl_(new Impl), input_(static_cast<size_t>(3) * kModelW * kModelH) {}
CvsModel::~CvsModel() = default;
bool CvsModel::load(const std::string&, int, std::string* err) {
    if (err) *err = "built without ONNX Runtime";
    return false;
}
bool CvsModel::run_tensor(const float*, ModelOutput&, std::string* err) {
    if (err) *err = "built without ONNX Runtime";
    return false;
}

#endif

void CvsModel::prepare(const uint8_t* rgb, int w, int h, int stride) {
    preprocess_rgb(rgb, w, h, stride, input_.data());
}

bool CvsModel::infer(ModelOutput& out, std::string* err) { return run_tensor(input_.data(), out, err); }

bool CvsModel::run(const uint8_t* rgb, int w, int h, int stride, ModelOutput& out, std::string* err) {
    const auto t0 = std::chrono::steady_clock::now();
    preprocess_rgb(rgb, w, h, stride, input_.data());
    if (!run_tensor(input_.data(), out, err)) return false;
    out.micros = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
    return true;
}

}  // namespace clearview
