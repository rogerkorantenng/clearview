#include "quality.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace clearview {

Quality assess_quality(const uint8_t* rgb, int w, int h, int stride, const QualityConfig& cfg,
                       QualityDetail* detail) {
    Quality q;
    if (!rgb || w < 8 || h < 8) {
        q.flags = kQualityDark;
        return q;
    }
    const int cw = std::max(8, static_cast<int>(w * cfg.centre));
    const int ch = std::max(8, static_cast<int>(h * cfg.centre));
    const int x0 = (w - cw) / 2, y0 = (h - ch) / 2;
    const int gw = std::min(cfg.grid_w, cw);
    const int gh = std::max(4, gw * ch / cw);

    std::vector<float> Y(static_cast<size_t>(gw) * gh), D(Y.size());
    double sum = 0, sum2 = 0;
    int glare = 0;
    for (int gy = 0; gy < gh; ++gy) {
        const int y = y0 + gy * ch / gh;
        const uint8_t* row = rgb + static_cast<size_t>(y) * stride;
        for (int gx = 0; gx < gw; ++gx) {
            const int x = x0 + gx * cw / gw;
            const uint8_t* p = row + 3 * x;
            const float r = p[0] / 255.f, g = p[1] / 255.f, b = p[2] / 255.f;
            const float l = 0.299f * r + 0.587f * g + 0.114f * b;
            Y[gy * gw + gx] = l;
            D[gy * gw + gx] = std::min(r, std::min(g, b));
            sum += l;
            sum2 += static_cast<double>(l) * l;
            if (l >= cfg.glare_white) glare++;
        }
    }
    const double n = static_cast<double>(Y.size());
    q.luma = static_cast<float>(sum / n);
    q.contrast = static_cast<float>(std::sqrt(std::max(0.0, sum2 / n - (sum / n) * (sum / n))));
    q.glare = static_cast<float>(glare / n);

    // Dark channel with a 3x3 minimum: haze and smoke lift it, clear tissue keeps it low.
    double dsum = 0, lap = 0;
    int lapn = 0;
    for (int gy = 0; gy < gh; ++gy) {
        for (int gx = 0; gx < gw; ++gx) {
            float m = 1.f;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int yy = std::clamp(gy + dy, 0, gh - 1), xx = std::clamp(gx + dx, 0, gw - 1);
                    m = std::min(m, D[yy * gw + xx]);
                }
            dsum += m;
            if (gx > 0 && gy > 0 && gx < gw - 1 && gy < gh - 1) {
                const float c = Y[gy * gw + gx];
                const float l = Y[(gy - 1) * gw + gx] + Y[(gy + 1) * gw + gx] + Y[gy * gw + gx - 1] +
                                Y[gy * gw + gx + 1] - 4 * c;
                lap += std::fabs(l);
                lapn++;
            }
        }
    }
    q.haze = static_cast<float>(dsum / n);
    q.sharpness = lapn ? static_cast<float>(lap / lapn) : 0.f;

    // Tiles: mean dark channel and luminance spread per tile.
    double th[kTilesX * kTilesY] = {}, ts[kTilesX * kTilesY] = {}, ts2[kTilesX * kTilesY] = {};
    int tn[kTilesX * kTilesY] = {};
    for (int gy = 0; gy < gh; ++gy)
        for (int gx = 0; gx < gw; ++gx) {
            const int t = (gy * kTilesY / gh) * kTilesX + gx * kTilesX / gw;
            th[t] += D[gy * gw + gx];
            ts[t] += Y[gy * gw + gx];
            ts2[t] += static_cast<double>(Y[gy * gw + gx]) * Y[gy * gw + gx];
            tn[t]++;
        }
    int smoky = 0;
    for (int t = 0; t < kTilesX * kTilesY; ++t) {
        const double m = tn[t] ? ts[t] / tn[t] : 0;
        const float hz = tn[t] ? static_cast<float>(th[t] / tn[t]) : 0.f;
        const float ct = tn[t] ? static_cast<float>(std::sqrt(std::max(0.0, ts2[t] / tn[t] - m * m))) : 0.f;
        if (detail) {
            detail->tile_haze[t] = hz;
            detail->tile_contrast[t] = ct;
        }
        if (hz > cfg.tile_haze && ct < cfg.tile_contrast) smoky++;
    }
    q.smoky_tiles = static_cast<uint8_t>(smoky);

    if (q.luma < cfg.dark_luma) q.flags |= kQualityDark;
    if ((q.haze > cfg.smoke_haze && q.contrast < cfg.smoke_contrast) || smoky >= cfg.smoke_tiles)
        q.flags |= kQualitySmoke;
    if (q.sharpness < cfg.blur_sharpness && !(q.flags & kQualityDark)) q.flags |= kQualityBlur;
    if (q.glare > 0.25f) q.flags |= kQualityGlare;
    return q;
}

bool FreezeDetector::update(const uint8_t* rgb, int w, int h, int stride, int64_t t, float* change) {
    float cur[kGw * kGh];
    for (int gy = 0; gy < kGh; ++gy) {
        const int y = (gy * h + h / 2) / kGh;
        const uint8_t* row = rgb + static_cast<size_t>(y) * stride;
        for (int gx = 0; gx < kGw; ++gx) {
            // 2x2 average per grid point so single-pixel noise does not dominate.
            const int x = (gx * w + w / 2) / kGw;
            const int x1 = std::min(x + 1, w - 1);
            const uint8_t* r1 = rgb + static_cast<size_t>(std::min(y + 1, h - 1)) * stride;
            float l = 0;
            for (const uint8_t* p : {row + 3 * x, row + 3 * x1, r1 + 3 * x, r1 + 3 * x1})
                l += 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2];
            cur[gy * kGw + gx] = l / (4 * 255.f);
        }
    }
    float diff = 1.f;
    if (have_prev_) {
        double d = 0;
        for (int i = 0; i < kGw * kGh; ++i) d += std::fabs(cur[i] - prev_[i]);
        diff = static_cast<float>(d / (kGw * kGh));
    }
    std::copy(cur, cur + kGw * kGh, prev_);
    have_prev_ = true;
    if (change) *change = diff;
    if (have_prev_ && diff == 0.f) {
        if (exact_since_ == 0) exact_since_ = t;
    } else {
        exact_since_ = 0;
    }
    if (exact_since_ != 0 && static_cast<double>(t - exact_since_) / 1e9 >= exact_s_) return true;
    if (diff >= min_change_) {
        still_since_ = 0;
        return false;
    }
    if (still_since_ == 0) still_since_ = t;
    return static_cast<double>(t - still_since_) / 1e9 >= freeze_s_;
}

}  // namespace clearview
