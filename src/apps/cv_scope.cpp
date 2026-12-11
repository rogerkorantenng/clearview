// cv-scope: the camera end. Puts each frame into the shared-memory ring and
// rings the reader's bell (a pulse on QNX). Never waits for anyone downstream.
//
//   cv-scope --camera 2                     QNX: libcamapi unit (QEMU: 2 = file playback)
//   cv-scope --raw clip.rgb --size 854x480 --fps 25 [--loop]
//   cv-scope --video clip.mp4 [--loop] [--speed 1]          (host build)
//
// SIGUSR1 toggles "signal lost": frames stop reaching the ring, as if the
// scope cable were pulled. The gate must notice on its own deadline.
// SIGUSR2 toggles "frozen": the same frame keeps arriving with new timestamps.
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <vector>

#include "args.h"
#include "core/frame_ring.h"
#include "frame_source.h"
#include "os/platform.h"

using namespace clearview;
namespace pf = clearview::platform;

static volatile std::sig_atomic_t g_stop = 0, g_cut = 0, g_freeze = 0;
static void on_term(int) { g_stop = 1; }
static void on_usr1(int) { g_cut = !g_cut; }
static void on_usr2(int) { g_freeze = !g_freeze; }

int main(int argc, char** argv) {
    Args a{argc, argv};
    const char* ring_name = a.get("--ring", "/clearview.frames");
    int w = 854, h = 480;
    if (const char* s = a.get("--size")) std::sscanf(s, "%dx%d", &w, &h);
    const bool loop = a.flag("--loop");
    const int prio = static_cast<int>(a.num("--prio", 30));
    std::signal(SIGINT, on_term);
    std::signal(SIGTERM, on_term);
    std::signal(SIGUSR1, on_usr1);
    std::signal(SIGUSR2, on_usr2);

    std::unique_ptr<FrameSource> src;
    if (const char* cam = a.get("--camera")) {
        src = make_camapi_source(std::atoi(cam), w, h);
    } else if (const char* raw = a.get("--raw")) {
        src = make_raw_source(raw, w, h, a.num("--fps", 25), loop);
    } else if (const char* vid = a.get("--video")) {
#ifdef CLEARVIEW_OPENCV_VIDEO
        src = make_video_source(vid, w, h, loop, a.num("--speed", 1.0));
#else
        (void)vid;
        pf::log_error("cv-scope", "built without OpenCV video; use --raw or --camera");
        return 1;
#endif
    }
    if (!src) {
        std::fprintf(stderr, "usage: cv-scope --camera N | --raw file --size WxH --fps F | --video file\n");
        return 1;
    }
    // Raise priority before the camera is opened: libcamapi's own threads inherit it, so a
    // CPU storm below the users' cap (19) cannot starve frame delivery inside cv-scope.
    if (!pf::set_realtime(prio)) pf::log_info("cv-scope", "SCHED_FIFO %d refused", prio);
    std::string err;
    if (!src->open(&err)) {
        pf::log_error("cv-scope", "%s", err.c_str());
        return 1;
    }
    w = src->width();
    h = src->height();

    FrameRing ring;
    auto link = pf::FrameLink::make(ring_name);
    if (!link->offer(ring, w, h, 8, &err)) {
        pf::log_error("cv-scope", "%s", err.c_str());
        return 1;
    }
    pf::log_info("cv-scope", "up: %dx%d", w, h);

    std::vector<uint8_t> scratch(static_cast<size_t>(w) * h * 3);
    uint64_t seq = 0;
    while (!g_stop) {
        // SIGUSR2 "frozen picture": keep publishing the last frame with fresh
        // timestamps, as a stuck capture path would.
        if (!g_freeze && !src->next(scratch.data(), w * 3)) break;
        if (g_freeze) {
            timespec ts{0, 40000000};
            nanosleep(&ts, nullptr);
        }
        const int64_t t = pf::now_ns();  // capture timestamp: when the frame reached us
        if (g_cut) continue;
        ++seq;
        ring.publish(scratch.data(), w * 3, seq, t);
        pf::trace(pf::kTraceFrameIn, static_cast<uint32_t>(seq));
        link->ring(seq);
    }
    pf::log_info("cv-scope", "stopping after %llu frames", static_cast<unsigned long long>(seq));
    // Leave the ring in place: the monitor keeps showing the last frame, and the
    // gate reports "no picture" on its own timeout.
    return 0;
}
