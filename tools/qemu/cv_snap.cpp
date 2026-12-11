// cv-snap: write the newest frame in the shared ring as a binary PPM (RGB), to check on the
// target that camera frames reach the ring with the right colours.
//   cv-snap out.ppm [ring name]
#include <cstdio>
#include <string>

#include "core/frame_ring.h"
#include "os/platform.h"

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    clearview::FrameRing ring;
    auto link = clearview::platform::FrameLink::make(argc > 2 ? argv[2] : "/clearview.frames");
    std::string err;
    if (!link->join(ring, false, &err)) {
        std::fprintf(stderr, "cv-snap: %s\n", err.c_str());
        return 2;
    }
    clearview::FrameView v;
    uint64_t ver = 0;
    if (!ring.peek_latest(v, ver)) return 3;
    FILE* f = std::fopen(argv[1], "wb");
    if (!f) return 4;
    std::fprintf(f, "P6\n%d %d\n255\n", v.width, v.height);
    for (int y = 0; y < v.height; ++y) std::fwrite(v.rgb + static_cast<size_t>(y) * v.stride, 1, static_cast<size_t>(v.width) * 3, f);
    std::fclose(f);
    std::printf("frame %llu %dx%d\n", static_cast<unsigned long long>(v.frame_seq), v.width, v.height);
    return ring.still_valid(v, ver) ? 0 : 5;
}
