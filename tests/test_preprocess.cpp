// Parity with tools/train/dataset.py::preprocess. The golden numbers come from
// tools/train/make_golden.py on the same synthetic image.
#include <cstdio>
#include <vector>

#include "core/cvs_model.h"
#include "cv_expect.h"

#ifndef CV_SOURCE_DIR
#define CV_SOURCE_DIR "."
#endif

using namespace clearview;

namespace {
std::vector<uint8_t> golden_image(int w, int h) {
    std::vector<uint8_t> v(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                v[(static_cast<size_t>(y) * w + x) * 3 + c] =
                    static_cast<uint8_t>((x * 7 + y * 13 + c * 50 + (x * y) % 31) % 256);
    return v;
}
}  // namespace

TEST(preprocess_matches_python) {
    FILE* f = std::fopen(CV_SOURCE_DIR "/tests/data/preprocess_golden.txt", "r");
    CHECK(f != nullptr);
    if (!f) return;
    int w, h;
    CHECK(std::fscanf(f, "%d %d", &w, &h) == 2);
    auto im = golden_image(w, h);
    std::vector<float> chw(3 * kModelW * kModelH);
    preprocess_rgb(im.data(), w, h, w * 3, chw.data());
    int c, y, x, n = 0;
    float want;
    while (std::fscanf(f, "%d %d %d %f", &c, &y, &x, &want) == 4) {
        CHECK_NEAR(chw[(c * kModelH + y) * kModelW + x], want, 2e-4);
        n++;
    }
    std::fclose(f);
    CHECK(n > 50);
}
