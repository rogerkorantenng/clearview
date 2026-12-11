// cv-monitor: the OR-monitor view. The laparoscope picture, three criteria the
// surgeon can read from two metres, and one line that says what the gate
// thinks. It only reads: the frame ring (read-only) and the gate's state. It
// runs below the gate and the voice, so a stall here changes nothing upstream.
//
//   cv-monitor [--fullscreen] [--eng] [--shot out.bmp --shot-after-ms N]
//              [--record out.mp4 --record-seconds S] [--max-fps N (15; 0 = uncapped)]
//   keys: E engineering line, F fullscreen, Q quit
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#include "../apps/args.h"
#include "core/frame_ring.h"
#include "core/gate.h"
#include "scope_canvas.h"
#include "font.h"
#include "os/platform.h"

using namespace clearview;
using namespace clearview::ui;
namespace pf = clearview::platform;

namespace {

// Palette, named: deep ink ground, cool slate text, sea-glass green for
// "seen", amber for "not yet", vermilion only for "hold", dusk violet for
// "can't see".
constexpr SDL_Color kInk{11, 15, 20, 255};
constexpr SDL_Color kPanel{19, 25, 33, 255};
constexpr SDL_Color kRule{38, 48, 60, 255};
constexpr SDL_Color kText{232, 236, 240, 255};
constexpr SDL_Color kMuted{164, 176, 190, 255};
constexpr SDL_Color kSeen{96, 196, 152, 255};
constexpr SDL_Color kAmber{230, 168, 72, 255};
constexpr SDL_Color kHold{206, 58, 40, 255};
constexpr SDL_Color kDusk{92, 88, 138, 255};
constexpr SDL_Color kOffline{112, 34, 30, 255};  // dark brick: distinct from the vermilion "hold"

constexpr int W = 1920, H = 1080;
constexpr SDL_Rect kVideo{32, 32, 1440, 810};
constexpr int kRailX = 1504, kRailW = 384;
constexpr SDL_Rect kBand{32, 868, 1856, 180};

volatile std::sig_atomic_t g_stop = 0;
void on_term(int) { g_stop = 1; }

struct Row {
    int crit;
    const char* name;
    const char* detail;
};
// The order a surgeon checks them in.
constexpr Row kRows[3] = {
    {kTriangle, "Triangle", "hepatocystic, cleared"},
    {kPlate, "Cystic plate", "lower third exposed"},
    {kTwoStructures, "Two structures", "only two enter the gallbladder"},
};

std::string ago(int64_t now, int64_t then) {
    const int s = static_cast<int>((now - then) / 1000000000LL);
    char b[32];
    // Time since the last frame that showed the criterion: the latch drops after 10 s
    // of good frames without one, so this stays short while the tick is green.
    if (s < 1) std::snprintf(b, sizeof b, "confirmed now");
    else if (s < 60) std::snprintf(b, sizeof b, "confirmed %ds ago", s);
    else std::snprintf(b, sizeof b, "confirmed %d:%02d ago", s / 60, s % 60);
    return b;
}

std::string missing_text(uint8_t mask) {
    std::string out;
    for (const Row& r : kRows) {
        if (!(mask & (1u << r.crit))) continue;
        if (!out.empty()) out += "   ";
        out += criterion_missing_line(r.crit);
    }
    return out;
}

class Monitor {
public:
    Monitor(SDL_Renderer* r, Font& reg, Font& bold) : r_(r), reg_(reg), bold_(bold) {}

    void frame(const GateState& in, bool have_state, SDL_Texture* video, bool have_video, bool eng, int64_t now) {
        SDL_SetRenderDrawColor(r_, kInk.r, kInk.g, kInk.b, 255);
        SDL_RenderClear(r_);
        // The screen never shows a state the gate has stopped vouching for.
        offline_ = have_state && gate_offline(in, have_state, now);
        GateState s = in;
        if (offline_) {
            s.mode = Mode::kBlind;
            s.blind = BlindReason::kGateOffline;
            s.intent = Instrument::kNone;
        }
        draw_video(s, video, have_video);
        draw_rail(s, have_state && !offline_, now);
        draw_band(s, have_state);
        if (eng) draw_eng(in, now);
    }

private:
    void draw_video(const GateState& s, SDL_Texture* video, bool have_video) {
        SDL_Color edge = kRule;
        if (s.mode == Mode::kWarn) edge = kHold;
        else if (s.mode == Mode::kClear) edge = kSeen;
        else if (s.mode == Mode::kBlind) edge = kDusk;
        const int th = s.mode == Mode::kWarn ? 8 : 3;
        SDL_Rect frame{kVideo.x - th, kVideo.y - th, kVideo.w + 2 * th, kVideo.h + 2 * th};
        fill_round_rect(r_, frame, 10, edge);
        SDL_SetRenderDrawColor(r_, 0, 0, 0, 255);
        SDL_RenderFillRect(r_, &kVideo);
        if (have_video) SDL_RenderCopy(r_, video, nullptr, &kVideo);
        if (s.mode == Mode::kBlind) {
            // Dim the picture: the gate is not vouching for what is on it.
            SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(r_, 20, 18, 40, 150);
            SDL_RenderFillRect(r_, &kVideo);
        }
        if (s.intent != Instrument::kNone && s.mode != Mode::kBlind) {
            const char* what = s.intent == Instrument::kScissors ? "Scissors in view" : "Clip applier in view";
            const int tw = bold_.width(what, 30) + 48;
            SDL_Rect tag{kVideo.x + 24, kVideo.y + 24, tw, 52};
            fill_round_rect(r_, tag, 26, SDL_Color{11, 15, 20, 210});
            fill_circle(r_, tag.x + 26, tag.y + 26, 8, s.mode == Mode::kWarn ? kHold : kSeen);
            bold_.draw(r_, what, tag.x + 42, tag.y + 9, 30, kText);
        }
    }

    void draw_rail(const GateState& s, bool have_state, int64_t now) {
        SDL_Rect rail{kRailX, kVideo.y - 3, kRailW, kVideo.h + 6};
        fill_round_rect(r_, rail, 14, kPanel);
        bold_.draw(r_, "CRITICAL VIEW OF SAFETY", kRailX + 28, kVideo.y + 26, 24, kText);
        int y = kVideo.y + 84;
        for (const Row& row : kRows) {
            const CritState cs = have_state ? s.crit[row.crit] : CritState::kNotSeen;
            const int cx = kRailX + 58, cy = y + 40;
            std::string state;
            SDL_Color sc = kMuted;
            if (cs == CritState::kSeen) {
                fill_circle(r_, cx, cy, 30, kSeen);
                check_mark(r_, cx, cy + 2, 30, 6, kInk);
                state = s.seen_at_ns[row.crit] ? ago(s.t_capture_ns ? s.t_capture_ns : now, s.seen_at_ns[row.crit]) : "seen";
                sc = kSeen;
            } else if (cs == CritState::kUnsure) {
                dashed_ring(r_, cx, cy, 30, 5, 10, kAmber);
                state = "can't confirm";
                sc = kAmber;
            } else if (!have_state) {
                ring(r_, cx, cy, 30, 5, kRule);
                state = "unknown";
                sc = kMuted;
            } else {
                ring(r_, cx, cy, 30, 5, kAmber);
                state = "not shown yet";
                sc = kAmber;
            }
            bold_.draw(r_, row.name, kRailX + 110, y + 4, 38, kText);
            reg_.draw(r_, row.detail, kRailX + 110, y + 52, 24, kMuted);
            bold_.draw(r_, state, kRailX + 110, y + 84, 26, sc);
            y += 168;
            if (&row != &kRows[2]) {
                SDL_SetRenderDrawColor(r_, kRule.r, kRule.g, kRule.b, 255);
                SDL_RenderDrawLine(r_, kRailX + 28, y - 22, kRailX + kRailW - 28, y - 22);
            }
        }
        if (!have_state) return;  // offline or not started: no tally to trust
        int n = 0;
        for (int c = 0; c < kNumCriteria; ++c) n += s.crit[c] == CritState::kSeen;
        char tally[32];
        std::snprintf(tally, sizeof tally, "%d of 3", n);
        bold_.draw(r_, tally, kRailX + 28, kVideo.y + kVideo.h - 96, 56, n == 3 ? kSeen : kText);
        reg_.draw(r_, "criteria seen", kRailX + 28 + bold_.width(tally, 56) + 16, kVideo.y + kVideo.h - 72, 26, kMuted);
    }

    void draw_band(const GateState& s, bool have_state) {
        SDL_Color fill = kPanel, title = kText, sub = kMuted;
        std::string head, line;
        if (!have_state || s.mode == Mode::kStarting) {
            head = "Starting";
            line = "Waiting for the first picture";
        } else if (s.mode == Mode::kWarn) {
            fill = kHold;
            sub = SDL_Color{255, 236, 230, 255};
            head = s.intent == Instrument::kScissors ? "Hold the scissors" : "Hold the clip";
            line = missing_text(s.missing_mask);
        } else if (offline_) {
            fill = kOffline;
            sub = SDL_Color{246, 226, 222, 255};
            head = "SAFETY GATE OFFLINE";
            line = "Not checking. Do not rely on this screen.";
        } else if (s.mode == Mode::kBlind) {
            fill = kDusk;
            sub = SDL_Color{226, 224, 244, 255};
            head = s.blind == BlindReason::kReaderDown ? "Safety check restarting" : "I can't see the field";
            line = s.blind == BlindReason::kReaderDown ? "Not checking until it is back" : blind_reason_text(s.blind);
        } else if (s.mode == Mode::kClear) {
            head = "All three criteria seen";
            line = "Silent. Re-checked while the view stays clear";
            title = kSeen;
        } else {
            head = "Watching";
            line = "Sounds only if a clip or cut comes before the view is complete";
            title = kText;
        }
        fill_round_rect(r_, kBand, 16, fill);
        int x = kBand.x + 44;
        if (s.mode == Mode::kClear && have_state) {
            fill_circle(r_, x + 22, kBand.y + 62, 22, kSeen);
            check_mark(r_, x + 22, kBand.y + 64, 22, 5, kInk);
            x += 70;
        }
        bold_.draw(r_, head, x, kBand.y + 22, 72, title);
        if (s.mode == Mode::kWarn && have_state) {
            // One item per missing criterion, separated by dots, so each reads at a glance.
            int lx = x + 2;
            bool first = true;
            for (const Row& row : kRows) {
                if (!(s.missing_mask & (1u << row.crit))) continue;
                if (!first) {
                    fill_circle(r_, lx + 18, kBand.y + 138, 6, sub);
                    lx += 40;
                }
                lx += reg_.draw(r_, criterion_missing_line(row.crit), lx, kBand.y + 112, 40, sub);
                first = false;
            }
        } else {
            reg_.draw(r_, line, x + 2, kBand.y + 112, 40, sub);
        }
        if (s.degraded && s.mode != Mode::kBlind) {
            const char* d = "Recovering after a restart";
            reg_.draw(r_, d, kBand.x + kBand.w - 44 - reg_.width(d, 28), kBand.y + 34, 28, sub);
        }
    }

    void draw_eng(const GateState& s, int64_t now) {
        char b[160];
        const double lat = s.t_capture_ns ? (s.t_decided_ns - s.t_capture_ns) / 1e6 : 0;
        std::snprintf(b, sizeof b, "frame %llu  capture to decision %.0f ms  late %u  timeouts %u  restarts %u",
                      static_cast<unsigned long long>(s.frame_seq), lat, s.late_readings, s.timeouts,
                      s.reader_restarts);
        (void)now;
        SDL_Rect bg{kVideo.x, kVideo.y + kVideo.h - 44, kVideo.w, 44};
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, 0, 0, 0, 170);
        SDL_RenderFillRect(r_, &bg);
        reg_.draw(r_, b, kVideo.x + 16, kVideo.y + kVideo.h - 38, 24, kMuted);
    }

    bool offline_ = false;
    SDL_Renderer* r_;
    Font& reg_;
    Font& bold_;
};

}  // namespace

int main(int argc, char** argv) {
    Args a{argc, argv};
    std::signal(SIGINT, on_term);
    std::signal(SIGTERM, on_term);
    const std::string fonts = a.get("--fonts", "assets/fonts");
    bool eng = a.flag("--eng");
    const char* shot = a.get("--shot");
    const double shot_after = a.num("--shot-after-ms", 1500);
    const char* record = a.get("--record");
    const double record_secs = a.num("--record-seconds", 0);
    const char* ring_name = a.get("--ring", "/clearview.frames");
    // The camera runs at 10-30 fps; redrawing faster only takes CPU (and QNX Screen
    // composition) from the pipeline on a small target. 0 = no cap.
    const double max_fps = a.num("--max-fps", 15);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        pf::log_error("cv-monitor", "SDL: %s", SDL_GetError());
        return 1;
    }
    const int win_w = static_cast<int>(a.num("--width", 1280)), win_h = static_cast<int>(a.num("--height", 720));
    Uint32 flags = SDL_WINDOW_RESIZABLE | (a.flag("--fullscreen") ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    SDL_Window* win = SDL_CreateWindow("clearview", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       (shot || record) ? W : win_w, (shot || record) ? H : win_h, flags);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, (shot || record) ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");

    Font reg, bold;
    if (!reg.load(fonts + "/Barlow-Regular.ttf") || !bold.load(fonts + "/Barlow-Bold.ttf")) {
        pf::log_error("cv-monitor", "fonts not found in %s", fonts.c_str());
        return 1;
    }

    auto board = pf::StateBoard::make();
    std::string err;
    bool board_ok = board->attach(&err);
    FrameRing ring;
    auto link = pf::FrameLink::make(ring_name);
    bool ring_ok = link->join(ring, false, nullptr);
    SDL_Texture* tex = nullptr;
    int tex_w = 0, tex_h = 0;
    uint64_t shown_frame = 0;
    int ring_checks = 0;

    FILE* rec = nullptr;
    std::vector<uint8_t> pixels;
    if (record) {
        char cmd[512];
        std::snprintf(cmd, sizeof cmd,
                      "ffmpeg -v error -y -f rawvideo -pix_fmt bgra -s %dx%d -r 30 -i - -c:v libx264 -crf 18 "
                      "-pix_fmt yuv420p '%s'", W, H, record);
        rec = popen(cmd, "w");
        pixels.resize(static_cast<size_t>(W) * H * 4);
    }

    Monitor mon(ren, reg, bold);
    GateState s;
    bool have_state = false;
    uint64_t seen_seq = 0;
    int64_t last_new = pf::now_ns();
    const int64_t t0 = pf::now_ns();
    int recorded = 0;
    while (!g_stop) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) g_stop = 1;
            if (e.type == SDL_KEYDOWN) {
                if (e.key.keysym.sym == SDLK_q || e.key.keysym.sym == SDLK_ESCAPE) g_stop = 1;
                if (e.key.keysym.sym == SDLK_e) eng = !eng;
                if (e.key.keysym.sym == SDLK_f)
                    SDL_SetWindowFullscreen(win, SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP
                                                     ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            }
        }
        if (!board_ok) board_ok = board->attach(nullptr);
        if (board_ok) {
            GateState n;
            if (board->next(n, seen_seq, 0)) {
                s = n;
                seen_seq = n.seq;
                have_state = true;
                last_new = pf::now_ns();
            } else if (pf::now_ns() - last_new > 1500000000LL) {
                // Silent for 1.5 s: the gate may have been restarted (slm/HAM), which is a new
                // server whose sequence starts again from 0. Reopen /dev/clearview/state, as
                // cv-state --follow does; until a state arrives the "gate offline" rule stays up.
                board = pf::StateBoard::make();
                board_ok = board->attach(nullptr);
                seen_seq = 0;
                last_new = pf::now_ns();
            }
        }
        if (!ring_ok) {
            if (++ring_checks % 10 == 0) ring_ok = link->join(ring, false, nullptr);
        } else if (++ring_checks % 30 == 0) {
            if (link->rejoin(ring)) pf::log_info("cv-monitor", "frame ring replaced; reattached");  // cv-scope restarted
        }
        if (ring_ok && ring.latest() != shown_frame) {
            FrameView v;
            uint64_t ver;
            if (ring.peek_latest(v, ver)) {
                if (!tex || tex_w != v.width || tex_h != v.height) {
                    if (tex) SDL_DestroyTexture(tex);
                    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, v.width, v.height);
                    tex_w = v.width;
                    tex_h = v.height;
                }
                SDL_UpdateTexture(tex, nullptr, v.rgb, v.stride);
                if (ring.still_valid(v, ver)) shown_frame = v.frame_seq;
            }
        }
        const int64_t now = pf::now_ns();
        mon.frame(s, have_state, tex, tex != nullptr, eng, now);
        if (rec) {
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), W * 4);
            fwrite(pixels.data(), 1, pixels.size(), rec);
            if (record_secs > 0 && ++recorded >= record_secs * 30) g_stop = 1;
        }
        if (shot && (now - t0) / 1e6 >= shot_after) {
            SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_ARGB8888, surf->pixels, surf->pitch);
            SDL_SaveBMP(surf, shot);
            SDL_FreeSurface(surf);
            break;
        }
        SDL_RenderPresent(ren);
        if (!shot && !rec && max_fps > 0) {
            static int64_t next_due = 0;
            const int64_t period = static_cast<int64_t>(1e9 / max_fps);
            const int64_t t = pf::now_ns();
            next_due = (next_due == 0 || t - next_due > period) ? t + period : next_due + period;
            const int64_t wait = (next_due - t) / 1000000;
            if (wait > 0) SDL_Delay(static_cast<Uint32>(wait));
        }
        if (shot || rec) {
            // Fixed 30 fps pacing when capturing, independent of vsync.
            const int64_t due = t0 + static_cast<int64_t>(recorded + 1) * 33333333LL;
            const int64_t wait = (due - pf::now_ns()) / 1000000;
            if (wait > 0) SDL_Delay(static_cast<Uint32>(wait));
        }
    }
    if (rec) pclose(rec);
    if (tex) SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
