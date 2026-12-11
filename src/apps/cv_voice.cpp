// cv-voice: sounds the gate's alert. Separate process so a display crash
// cannot silence a warning, and above the display in priority.
//
// Every alert opens with two rising tones, then one tone pattern per missing
// criterion (or the "can't see" / "restarting" pattern); the monitor shows the
// words. A --voice-dir of recorded clips (hold_clip, two_structures, triangle,
// plate, cant_see, restarting .wav) replaces the patterns where a clip exists;
// none ship in this repository, so the shipped build plays tones only.
#include <SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <string>
#include <vector>

#include "args.h"
#include "core/gate.h"
#include "os/platform.h"

using namespace clearview;
namespace pf = clearview::platform;

static volatile std::sig_atomic_t g_stop = 0;
static void on_term(int) { g_stop = 1; }

namespace {

constexpr int kRate = 22050;

void tone(std::vector<int16_t>& out, double hz, double secs, double amp = 0.35) {
    const int n = static_cast<int>(secs * kRate);
    for (int i = 0; i < n; ++i) {
        const double env = std::fmin(1.0, std::fmin(i / 300.0, (n - i) / 300.0));
        out.push_back(static_cast<int16_t>(amp * env * 32767 * std::sin(2 * M_PI * hz * i / kRate)));
    }
}
void gap(std::vector<int16_t>& out, double secs) { out.insert(out.end(), static_cast<size_t>(secs * kRate), 0); }

bool append_wav(std::vector<int16_t>& out, const std::string& path) {
    SDL_AudioSpec spec;
    Uint8* buf = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV(path.c_str(), &spec, &buf, &len)) return false;
    SDL_AudioCVT cvt;
    if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_S16SYS, 1, kRate) < 0) {
        SDL_FreeWAV(buf);
        return false;
    }
    std::vector<Uint8> work(static_cast<size_t>(len) * (cvt.len_mult > 0 ? cvt.len_mult : 1));
    SDL_memcpy(work.data(), buf, len);
    SDL_FreeWAV(buf);
    cvt.buf = work.data();
    cvt.len = static_cast<int>(len);
    if (cvt.needed && SDL_ConvertAudio(&cvt) != 0) return false;
    const int bytes = cvt.needed ? cvt.len_cvt : cvt.len;
    const int16_t* s = reinterpret_cast<const int16_t*>(work.data());
    out.insert(out.end(), s, s + bytes / 2);
    gap(out, 0.12);
    return true;
}

std::vector<int16_t> build_line(const std::string& dir, Utterance u, uint8_t missing) {
    std::vector<int16_t> pcm;
    auto clip = [&](const char* name) { return append_wav(pcm, dir + "/" + name + ".wav"); };
    switch (u) {
        case Utterance::kHoldMissing:
        case Utterance::kHoldCut: {
            // Two rising tones first: they cut through OR noise before the words.
            tone(pcm, 880, 0.12);
            gap(pcm, 0.05);
            tone(pcm, 1175, 0.18);
            gap(pcm, 0.15);
            bool words = clip(u == Utterance::kHoldCut ? "hold_cut" : "hold_clip");
            static const char* names[kNumCriteria] = {"two_structures", "triangle", "plate"};
            static const int order[kNumCriteria] = {kTriangle, kPlate, kTwoStructures};
            for (int c : order)
                if (missing & (1u << c)) words = clip(names[c]) && words;
            if (!words) {
                gap(pcm, 0.1);
                for (int c : order)
                    if (missing & (1u << c)) {
                        tone(pcm, 660, 0.15);
                        gap(pcm, 0.12);
                    }
            }
            break;
        }
        case Utterance::kCantSee:
            tone(pcm, 440, 0.35);
            gap(pcm, 0.1);
            if (!clip("cant_see")) tone(pcm, 330, 0.45);
            break;
        case Utterance::kReaderDown:
            tone(pcm, 523, 0.2);
            gap(pcm, 0.1);
            if (!clip("restarting")) tone(pcm, 392, 0.3);
            break;
        case Utterance::kNone:
            break;
    }
    return pcm;
}

// --wav-log DIR: keep a copy of each line as DIR/line-NN.wav (NN = say_seq % 50) and the
// offline alarm as DIR/gate-offline.wav, so a line can be checked and heard where the
// target has no sound card (the QEMU image).
std::string line_name(uint64_t seq) {
    char name[32];
    std::snprintf(name, sizeof name, "line-%02u.wav", static_cast<unsigned>(seq % 50));
    return name;
}
void log_wav(const std::string& dir, const std::string& name, const std::vector<int16_t>& pcm) {
    if (dir.empty() || pcm.empty()) return;
    SDL_RWops* f = SDL_RWFromFile((dir + "/" + name).c_str(), "wb");
    if (!f) return;
    const Uint32 data = static_cast<Uint32>(pcm.size() * 2);
    auto u32 = [&](Uint32 v) { SDL_WriteLE32(f, v); };
    auto u16 = [&](Uint16 v) { SDL_WriteLE16(f, v); };
    SDL_RWwrite(f, "RIFF", 1, 4);
    u32(36 + data);
    SDL_RWwrite(f, "WAVEfmt ", 1, 8);
    u32(16);
    u16(1);  // PCM
    u16(1);  // mono
    u32(kRate);
    u32(kRate * 2);
    u16(2);
    u16(16);
    SDL_RWwrite(f, "data", 1, 4);
    u32(data);
    SDL_RWwrite(f, pcm.data(), 2, pcm.size());
    SDL_RWclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    Args a{argc, argv};
    const std::string dir = a.get("--voice-dir", "assets/voice");
    const int prio = static_cast<int>(a.num("--prio", 35));
    const std::string wav_log = a.get("--wav-log", "");
    // --audio-driver NAME: pick SDL's audio driver. The QEMU quick-start image has io-snd
    // but no audio hardware driver, so there it runs with `--audio-driver dummy` (SDL keeps
    // the device's timing and discards the samples) and --wav-log keeps each line.
    const std::string driver = a.get("--audio-driver", "");
    if (!driver.empty()) setenv("SDL_AUDIODRIVER", driver.c_str(), 1);
    std::signal(SIGINT, on_term);
    std::signal(SIGTERM, on_term);

    // Before SDL starts its audio thread, so that thread runs at this priority too (above
    // the users' cap) and a CPU storm below the cap cannot delay a warning.
    if (!pf::set_realtime(prio)) pf::log_info("cv-voice", "SCHED_FIFO %d refused", prio);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        pf::log_error("cv-voice", "SDL audio: %s", SDL_GetError());
        return 1;
    }
    SDL_AudioSpec want{}, have{};
    want.freq = kRate;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;  // ~23 ms device buffer: part of the measured latency budget
    const SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!dev) {
        pf::log_error("cv-voice", "no audio device: %s", SDL_GetError());
        return 1;
    }
    SDL_PauseAudioDevice(dev, 0);

    auto board = pf::StateBoard::make();
    std::string err;
    while (!g_stop && !board->attach(&err)) SDL_Delay(100);
    pf::log_info("cv-voice", "up");

    GateState s;
    uint64_t seen = 0, said = 0;
    bool first = true, have_state = false, offline_said = false;
    while (!g_stop) {
        const bool got = board->next(s, seen, 200);
        // A gate that stops publishing is announced once, like any other blind state.
        if (have_state && gate_offline(s, have_state, pf::now_ns(), 1.0)) {
            if (!offline_said) {
                std::vector<int16_t> pcm;
                for (int i = 0; i < 3; ++i) {
                    tone(pcm, 392, 0.25);
                    gap(pcm, 0.12);
                }
                if (!append_wav(pcm, dir + "/gate_offline.wav")) tone(pcm, 262, 0.6);
                SDL_ClearQueuedAudio(dev);
                SDL_QueueAudio(dev, pcm.data(), static_cast<Uint32>(pcm.size() * 2));
                log_wav(wav_log, "gate-offline.wav", pcm);
                pf::log_error("cv-voice", "safety gate offline");
                offline_said = true;
            }
        }
        if (!got) continue;
        have_state = true;
        if (!gate_offline(s, have_state, pf::now_ns(), 1.0)) offline_said = false;
        seen = s.seq;
        if (first) {  // do not replay whatever was said before we started
            said = s.say_seq;
            first = false;
            continue;
        }
        if (s.say_seq == said || s.say == Utterance::kNone) continue;
        said = s.say_seq;
        const auto pcm = build_line(dir, s.say, s.say_missing_mask);
        SDL_ClearQueuedAudio(dev);  // a newer line replaces an older one
        SDL_QueueAudio(dev, pcm.data(), static_cast<Uint32>(pcm.size() * 2));
        const int64_t t = pf::now_ns();
        log_wav(wav_log, line_name(s.say_seq), pcm);
        pf::trace(pf::kTraceVoiceStart, static_cast<uint32_t>(s.say_seq), static_cast<uint32_t>(s.say));
        pf::trace_latency(pf::kTraceVoiceStart, s.say_seq, t - s.t_say_capture_ns);
        pf::log_info("cv-voice", "line %d (say_seq %llu, missing 0x%x), %.1f ms after the frame was captured",
                     static_cast<int>(s.say), static_cast<unsigned long long>(s.say_seq),
                     static_cast<unsigned>(s.say_missing_mask), (t - s.t_say_capture_ns) / 1e6);
    }
    SDL_CloseAudioDevice(dev);
    SDL_Quit();
    return 0;
}
