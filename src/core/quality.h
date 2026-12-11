// Can the gate trust this picture at all? Cheap, model-free checks on the
// centre of the frame (the laparoscope vignette is ignored): dark, smoke,
// blur. Thresholds come from tools/train/calibrate_quality.py.
#pragma once

#include <cstdint>

#include "types.h"

namespace clearview {

struct QualityConfig {
    float dark_luma = 0.09f;        // mean luminance below this: too dark
    float smoke_haze = 0.30f;       // dark channel above this...
    float smoke_contrast = 0.09f;   // ...with contrast below this: smoke or fog
    float blur_sharpness = 0.015f;  // mean |Laplacian| below this: fogged / blurred
    float glare_white = 0.96f;      // luminance above this counts as glare
    float centre = 0.70f;           // fraction of width/height analysed
    int grid_w = 240;               // analysis grid (downsampled; fine enough to see blur)
    // Smoke rarely fills the frame evenly: also look at a 4x3 grid of tiles.
    // Values from tools/train/view_check_eval.py on validation frames (eval/view_check_val.json):
    // the best recall with at most 0.5% flags on untouched, non-dark real frames.
    float tile_haze = 0.25f;
    float tile_contrast = 0.06f;
    int smoke_tiles = 6;            // this many smoky tiles of 12: smoke
};

constexpr int kTilesX = 4, kTilesY = 3;
struct QualityDetail {              // for calibration tools only
    float tile_haze[kTilesX * kTilesY];
    float tile_contrast[kTilesX * kTilesY];
};

// rgb: packed 8-bit R,G,B rows of `stride` bytes.
Quality assess_quality(const uint8_t* rgb, int w, int h, int stride, const QualityConfig& cfg = QualityConfig(),
                       QualityDetail* detail = nullptr);

// A stuck camera or capture path keeps delivering the same picture with fresh
// timestamps. Live laparoscopic video always changes a little (sensor noise,
// breathing, the scope in a hand), so a long run of near-identical frames is a
// fault, not a calm moment. Stateful; one per frame stream.
class FreezeDetector {
public:
    // min_change: real clips change by >= 0.0024 per 100 ms (eval/replay, change field).
    // exact_s: a picture whose sample grid is bit-identical to the previous frame (a stuck
    // capture path re-sending one buffer; a live sensor never repeats exactly) counts as frozen
    // after this long, instead of freeze_s.
    explicit FreezeDetector(double freeze_s = 1.0, float min_change = 0.0008f, double exact_s = 0.2)
        : freeze_s_(freeze_s), min_change_(min_change), exact_s_(exact_s) {}
    // Returns true while the picture counts as frozen. Also returns the mean
    // absolute luminance change from the previous frame in *change (0..1).
    bool update(const uint8_t* rgb, int w, int h, int stride, int64_t t_ns, float* change = nullptr);

private:
    static constexpr int kGw = 48, kGh = 27;
    double freeze_s_;
    float min_change_;
    double exact_s_;
    int64_t exact_since_ = 0;
    bool have_prev_ = false;
    float prev_[kGw * kGh] = {};
    int64_t still_since_ = 0;
};

}  // namespace clearview
