// The frame reader's model: one ONNX graph, five sigmoid outputs
// (two structures, triangle, plate, clip applier, scissors).
// ONNX Runtime CPU execution provider; same code on QNX and on the host.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace clearview {

constexpr int kModelW = 320;
constexpr int kModelH = 192;
constexpr int kModelOutputs = 5;

// Bilinear resize of packed RGB24 into planar float CHW, ImageNet-normalised.
// Must match tools/train/dataset.py exactly (tests/test_preprocess.cpp checks it).
void preprocess_rgb(const uint8_t* rgb, int w, int h, int stride, float* chw, int out_w = kModelW,
                    int out_h = kModelH);

struct ModelOutput {
    float p[kModelOutputs] = {0, 0, 0, 0, 0};
    uint32_t micros = 0;
};

class CvsModel {
public:
    CvsModel();
    ~CvsModel();
    // threads: intra-op threads for the CPU provider.
    bool load(const std::string& onnx_path, int threads, std::string* err);
    bool run(const uint8_t* rgb, int w, int h, int stride, ModelOutput& out, std::string* err);
    // Two-step form for the reader: prepare() copies what it needs out of the
    // frame (a few ms), so the shared frame can be released before infer().
    void prepare(const uint8_t* rgb, int w, int h, int stride);
    bool infer(ModelOutput& out, std::string* err);
    // For parity tests: run on an already preprocessed tensor.
    bool run_tensor(const float* chw, ModelOutput& out, std::string* err);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<float> input_;
};

}  // namespace clearview
