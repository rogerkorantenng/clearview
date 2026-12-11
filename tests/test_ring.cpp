#include <unistd.h>

#include <string>
#include <vector>

#include "core/frame_ring.h"
#include "cv_expect.h"

using namespace clearview;

TEST(ring_hands_over_latest_frame) {
    const std::string name = "/cv-test-ring-" + std::to_string(getpid());
    FrameRing w;
    CHECK(w.create(name, 64, 32, 3));
    FrameRing r;
    CHECK(r.open_readonly(name));
    FrameView v;
    uint64_t ver = 0;
    CHECK(!r.peek_latest(v, ver));
    std::vector<uint8_t> px(64 * 32 * 3);
    for (uint64_t s = 1; s <= 5; ++s) {
        for (auto& b : px) b = static_cast<uint8_t>(s);
        w.publish(px.data(), 64 * 3, s, static_cast<int64_t>(s) * 1000);
    }
    CHECK(r.peek_latest(v, ver));
    CHECK(v.frame_seq == 5);
    CHECK(v.t_capture_ns == 5000);
    CHECK(v.width == 64 && v.height == 32);
    CHECK(v.rgb[0] == 5 && v.rgb[64 * 32 * 3 - 1] == 5);
    CHECK(r.still_valid(v, ver));
    // Writer laps the slot: the reader must notice.
    for (uint64_t s = 6; s <= 8; ++s) w.publish(px.data(), 64 * 3, s, 0);
    CHECK(!r.still_valid(v, ver));
    FrameRing::unlink(name);
}

TEST(ring_rejects_missing_object) {
    FrameRing r;
    CHECK(!r.open_readonly("/cv-test-ring-does-not-exist"));
}
