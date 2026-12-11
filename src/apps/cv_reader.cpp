// cv-reader: looks at the newest frame and reports what it sees.
//
// Lowest priority of the pipeline and the only process that runs the model,
// so it is the one most likely to be slow or to crash. It maps the frame ring
// read-only, never queues frames (always the newest), heartbeats HAM every
// loop, and sends one Reading to cv-gate per inferred frame.
//
// Fault injection for demos and tests (signals, so `slay -s` / `kill -s` work):
//   SIGUSR1  toggle an extra 400 ms stall per frame  -> gate: "running behind"
//   SIGUSR2  crash (abort) on the next frame          -> HAM restart, gate: degraded
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>

#include "args.h"
#include "core/cvs_model.h"
#include "core/frame_ring.h"
#include "core/quality.h"
#include "os/platform.h"

using namespace clearview;
namespace pf = clearview::platform;

static volatile std::sig_atomic_t g_stop = 0, g_stall = 0, g_crash = 0;
static void on_term(int) { g_stop = 1; }
static void on_usr1(int) { g_stall = !g_stall; }
static void on_usr2(int) { g_crash = 1; }

static void sleep_ms(int ms) {
    timespec ts{ms / 1000, (ms % 1000) * 1000000L};
    nanosleep(&ts, nullptr);
}

int main(int argc, char** argv) {
    Args a{argc, argv};
    const char* model_path = a.get("--model", "models/clearview_reader.onnx");
    const char* ring_name = a.get("--ring", "/clearview.frames");
    const int threads = static_cast<int>(a.num("--threads", 2));
    const int prio = static_cast<int>(a.num("--prio", 0));
    std::signal(SIGINT, on_term);
    std::signal(SIGTERM, on_term);
    std::signal(SIGUSR1, on_usr1);
    std::signal(SIGUSR2, on_usr2);
    if (prio > 0) pf::set_realtime(prio);
    // --hb-broker: beat HAM through the cv-ham broker (the reader's type has no HAM access).
    if (a.flag("--hb-broker")) setenv("CLEARVIEW_HB_BROKER", "1", 1);

    std::string err;
    // Heartbeat first, so a hang during model load or startup is caught too.
    auto hb = pf::Heartbeat::make();
    uint8_t reader_flags = 0;
    // Entity name "cv-reader": cv-gate subscribes to this entity's death (QnxGateServer).
    // HAM refuses heartbeat periods under 1 s (ham_attach_self EINVAL on QNX 8.0).
    if (!hb->start("cv-reader", 1000 * 1000000LL, &err)) {
        // Loud, not silent: every Reading carries the flag and the gate shows "degraded".
        pf::log_error("cv-reader", "NO HANG WATCHDOG: heartbeat setup failed: %s", err.c_str());
        reader_flags |= kReaderNoWatchdog;
    }
    hb->beat();

    CvsModel model;
    if (!model.load(model_path, threads, &err)) {
        pf::log_error("cv-reader", "model %s: %s", model_path, err.c_str());
        return 2;
    }

    auto link = pf::FrameLink::make(ring_name);
    FrameRing ring;
    while (!g_stop && !link->join(ring, true, &err)) {  // cv-scope not up yet
        hb->beat();
        sleep_ms(100);
    }
    auto gate = pf::GateClient::make();
    while (!g_stop && !gate->connect(&err)) sleep_ms(100);

    pf::log_info("cv-reader", "up: %s, %d threads", model_path, threads);
    uint64_t last = 0;
    int64_t last_new_ns = pf::now_ns(), last_check_ns = 0;
    QualityConfig qcfg;
    FreezeDetector freeze;
    while (!g_stop) {
        hb->beat();
        uint64_t rung = 0;
        if (ring.latest() == last) {
            const bool rang = link->wait(200 * 1000000LL, &rung);
            const int64_t t = pf::now_ns();
            // No new frame for a while: cv-scope may have restarted with a new ring.
            if (t - last_new_ns > 600 * 1000000LL && t - last_check_ns > 300 * 1000000LL) {
                last_check_ns = t;
                if (link->rejoin(ring)) {
                    pf::log_info("cv-reader", "frame ring replaced; reattached");
                    last = 0;
                }
            }
            if (!rang || ring.latest() == last) continue;
        }
        last_new_ns = pf::now_ns();

        FrameView v;
        uint64_t ver = 0;
        if (!ring.peek_latest(v, ver) || v.frame_seq == last) continue;
        pf::trace(pf::kTraceReadStart, static_cast<uint32_t>(v.frame_seq));

        if (g_crash) std::abort();

        // Take what we need from the shared frame, then let it go: the camera
        // may overwrite the slot while the network runs.
        const auto t_prep = std::chrono::steady_clock::now();
        model.prepare(v.rgb, v.width, v.height, v.stride);
        Quality q = assess_quality(v.rgb, v.width, v.height, v.stride, qcfg);
        if (freeze.update(v.rgb, v.width, v.height, v.stride, v.t_capture_ns)) q.flags |= kQualityFrozen;
        if (!ring.still_valid(v, ver)) continue;  // lapped while copying: those pixels were torn
        if (g_stall) sleep_ms(400);
        ModelOutput out;
        if (!model.infer(out, &err)) {
            pf::log_error("cv-reader", "inference: %s", err.c_str());
            continue;
        }
        out.micros = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::microseconds>(
                                               std::chrono::steady_clock::now() - t_prep).count());

        Reading r;
        r.frame_seq = v.frame_seq;
        r.t_capture_ns = v.t_capture_ns;
        r.p[kTwoStructures] = out.p[0];
        r.p[kTriangle] = out.p[1];
        r.p[kPlate] = out.p[2];
        r.p_clipper = out.p[3];
        r.p_scissors = out.p[4];
        r.q = q;
        r.infer_us = out.micros;
        r.reader_flags = reader_flags;
        r.t_read_ns = pf::now_ns();
        pf::trace(pf::kTraceReadDone, static_cast<uint32_t>(v.frame_seq), out.micros);
        if (!gate->send(r)) {
            if (gate->superseded()) {
                // Another reader published the endpoint after us (seen on QEMU when slm
                // started a second one): the gate only takes readings from that one.
                pf::log_error("cv-reader", "gate refuses this reader (a newer one is running): exiting");
                return 3;
            }
            gate->connect(nullptr);  // gate restarted: reconnect, drop this reading
        }
        last = v.frame_seq;
    }
    return 0;
}
