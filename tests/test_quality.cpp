#include <algorithm>
#include <cmath>
#include <vector>

#include "core/quality.h"
#include "cv_expect.h"

using namespace clearview;

namespace {
std::vector<uint8_t> image(int w, int h, uint8_t (*f)(int x, int y, int c)) {
    std::vector<uint8_t> v(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) v[(static_cast<size_t>(y) * w + x) * 3 + c] = f(x, y, c);
    return v;
}
// Reddish tissue with vessels and edges: what a clear field roughly looks like.
uint8_t tissue(int x, int y, int c) {
    const double s = 0.5 + 0.5 * std::sin(x * 0.21) * std::cos(y * 0.17);
    const int base[3] = {170, 60, 50};
    return static_cast<uint8_t>(std::fmin(255, base[c] * (0.5 + s) + ((x / 9 + y / 7) % 2) * 25));
}
uint8_t black(int, int, int) { return 6; }
uint8_t smoke(int x, int y, int) { return static_cast<uint8_t>(200 + ((x + y) % 5)); }
uint8_t flat_mid(int, int, int c) { return static_cast<uint8_t>(c == 0 ? 140 : 70); }
}  // namespace

TEST(clear_tissue_passes) {
    auto im = image(320, 180, tissue);
    Quality q = assess_quality(im.data(), 320, 180, 320 * 3);
    CHECK((q.flags & (kQualityDark | kQualitySmoke | kQualityBlur)) == 0);
}

TEST(dark_frame_flagged) {
    auto im = image(320, 180, black);
    CHECK(assess_quality(im.data(), 320, 180, 320 * 3).flags & kQualityDark);
}

TEST(smoke_flagged) {
    auto im = image(320, 180, smoke);
    CHECK(assess_quality(im.data(), 320, 180, 320 * 3).flags & kQualitySmoke);
}

TEST(featureless_frame_flagged_blur) {
    auto im = image(320, 180, flat_mid);
    CHECK(assess_quality(im.data(), 320, 180, 320 * 3).flags & kQualityBlur);
}

TEST(vignette_is_ignored) {
    // Black laparoscope ring around clear tissue must not read as "dark".
    auto im = image(320, 180, tissue);
    for (int y = 0; y < 180; ++y)
        for (int x = 0; x < 320; ++x) {
            const double dx = (x - 160) / 160.0, dy = (y - 90) / 90.0;
            if (dx * dx + dy * dy > 1.0)
                for (int c = 0; c < 3; ++c) im[(y * 320 + x) * 3 + c] = 0;
        }
    CHECK((assess_quality(im.data(), 320, 180, 320 * 3).flags & kQualityDark) == 0);
}

TEST(null_input_is_dark) { CHECK(assess_quality(nullptr, 0, 0, 0).flags & kQualityDark); }

TEST(freeze_detector_flags_a_stuck_picture) {  // review H3
    auto im = image(320, 180, tissue);
    FreezeDetector fd;
    bool frozen = false;
    for (int i = 0; i < 30; ++i) frozen = fd.update(im.data(), 320, 180, 960, 1000000000LL + i * 40000000LL);
    CHECK(frozen);  // 1.2 s of identical frames
}

TEST(freeze_detector_passes_a_moving_picture) {
    auto im = image(320, 180, tissue);
    FreezeDetector fd;
    bool frozen = false;
    for (int i = 0; i < 60; ++i) {
        for (size_t k = static_cast<size_t>(i % 7); k < im.size(); k += 7) im[k] = static_cast<uint8_t>(im[k] ^ 8);
        frozen = frozen || fd.update(im.data(), 320, 180, 960, 1000000000LL + i * 40000000LL);
    }
    CHECK(!frozen);
}

TEST(half_frame_smoke_flagged) {  // review H4
    auto im = image(320, 180, tissue);
    for (int y = 0; y < 180; ++y)
        for (int x = 0; x < 160; ++x)
            for (int c = 0; c < 3; ++c) {
                auto& v = im[(y * 320 + x) * 3 + c];
                v = static_cast<uint8_t>(v * 0.2f + 230 * 0.8f);
            }
    CHECK(assess_quality(im.data(), 320, 180, 320 * 3).flags & kQualitySmoke);
}

TEST(heavy_blur_flagged) {  // review H4: a box blur wide enough to remove texture
    auto im = image(320, 180, tissue);
    std::vector<uint8_t> out(im.size());
    const int r = 6;
    for (int y = 0; y < 180; ++y)
        for (int x = 0; x < 320; ++x)
            for (int c = 0; c < 3; ++c) {
                int s = 0, n = 0;
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx) {
                        const int yy = std::clamp(y + dy, 0, 179), xx = std::clamp(x + dx, 0, 319);
                        s += im[(yy * 320 + xx) * 3 + c];
                        n++;
                    }
                out[(y * 320 + x) * 3 + c] = static_cast<uint8_t>(s / n);
            }
    CHECK(assess_quality(out.data(), 320, 180, 320 * 3).flags & kQualityBlur);
}

TEST(freeze_detector_flags_a_repeated_buffer_fast) {  // same bytes re-sent
    auto im = image(320, 180, tissue);
    FreezeDetector fd;
    bool at_160 = false, at_240 = false;
    for (int i = 0; i <= 6; ++i) {  // frames every 40 ms, all byte-identical
        const bool fr = fd.update(im.data(), 320, 180, 960, 1000000000LL + i * 40000000LL);
        if (i == 4) at_160 = fr;   // 0.12 s after the first repeat
        if (i == 6) at_240 = fr;   // 0.20 s after the first repeat
    }
    CHECK(!at_160);
    CHECK(at_240);
}
