// cv-quality: run the C++ view-quality check on image files (one path per
// stdin line) and print the metrics, for threshold calibration on real frames.
#include <cstdio>
#include <iostream>
#include <string>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/quality.h"

int main() {
    std::string path;
    std::printf("path,luma,contrast,sharpness,haze,glare,flags,smoky_tiles");
    for (int t = 0; t < 12; ++t) std::printf(",th%d", t);
    for (int t = 0; t < 12; ++t) std::printf(",tc%d", t);
    std::printf("\n");
    while (std::getline(std::cin, path)) {
        cv::Mat bgr = cv::imread(path), rgb;
        if (bgr.empty()) continue;
        cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
        clearview::QualityDetail d;
        const auto q = clearview::assess_quality(rgb.data, rgb.cols, rgb.rows, static_cast<int>(rgb.step),
                                                 clearview::QualityConfig(), &d);
        std::printf("%s,%.4f,%.4f,%.5f,%.4f,%.4f,%u,%u", path.c_str(), q.luma, q.contrast, q.sharpness, q.haze,
                    q.glare, q.flags, q.smoky_tiles);
        for (float v : d.tile_haze) std::printf(",%.4f", v);
        for (float v : d.tile_contrast) std::printf(",%.4f", v);
        std::printf("\n");
    }
    return 0;
}
