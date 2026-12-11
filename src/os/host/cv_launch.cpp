// Host stand-in for what QNX does with slm (start order) and HAM (restart the
// reader, notify the gate). On QNX this program is not used: see
// config/qnx/qemu/clearview-qemu-secpol.slm.xml and src/os/qnx/cv_ham.cpp.
//
//   cv-launch [--video f.mp4 | --raw f.rgb --size WxH --fps F] [--loop] [--speed 1]
//             [--model m.onnx] [--no-monitor] [--no-voice] [--monitor-args "..."]
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "../../apps/args.h"
#include "../platform.h"

namespace clearview::platform {
bool host_notify_reader_down();
}

using namespace clearview;
namespace pf = clearview::platform;

namespace {

struct Child {
    std::string name;
    std::vector<std::string> argv;
    bool restart = false;
    pid_t pid = -1;
    int restarts = 0;
};

volatile sig_atomic_t g_stop = 0;
void on_term(int) { g_stop = 1; }

pid_t spawn(const Child& c) {
    const pid_t p = fork();
    if (p == 0) {
        std::vector<char*> av;
        for (auto& s : c.argv) av.push_back(const_cast<char*>(s.c_str()));
        av.push_back(nullptr);
        execv(av[0], av.data());
        std::perror(av[0]);
        _exit(127);
    }
    return p;
}

void split_into(std::vector<std::string>& v, const char* s) {
    if (!s) return;
    std::istringstream in(s);
    std::string w;
    while (in >> w) v.push_back(w);
}

}  // namespace

int main(int argc, char** argv) {
    Args a{argc, argv};
    std::string bin = argv[0];
    bin = bin.substr(0, bin.find_last_of('/') + 1);
    if (bin.empty()) bin = "./";

    std::vector<Child> kids;
    kids.push_back({"cv-gate", {bin + "cv-gate"}});
    if (!a.flag("--no-voice")) kids.push_back({"cv-voice", {bin + "cv-voice"}});
    if (!a.flag("--no-monitor")) {
        Child m{"cv-monitor", {bin + "cv-monitor"}};
        split_into(m.argv, a.get("--monitor-args"));
        kids.push_back(m);
    }
    Child reader{"cv-reader", {bin + "cv-reader", "--model", a.get("--model", "models/clearview_reader.onnx")}, true};
    split_into(reader.argv, a.get("--reader-args"));
    Child scope{"cv-scope", {bin + "cv-scope"}};
    if (const char* v = a.get("--video")) {
        scope.argv.insert(scope.argv.end(), {"--video", v, "--speed", a.get("--speed", "1")});
    } else if (const char* r = a.get("--raw")) {
        scope.argv.insert(scope.argv.end(), {"--raw", r, "--size", a.get("--size", "854x480"), "--fps", a.get("--fps", "25")});
    } else {
        std::fprintf(stderr, "cv-launch: need --video or --raw\n");
        return 1;
    }
    if (a.flag("--loop")) scope.argv.push_back("--loop");

    // No SA_RESTART: waitpid() must return EINTR so a stop request is seen.
    struct sigaction sa {};
    sa.sa_handler = on_term;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    // Start order matters: the gate is up before anything can talk to it, and
    // the reader is up before the scope starts producing frames.
    for (auto& k : kids) {
        if (!g_stop) k.pid = spawn(k);
        usleep(150000);
    }
    if (!g_stop) reader.pid = spawn(reader);
    usleep(400000);
    if (!g_stop) scope.pid = spawn(scope);

    while (!g_stop) {
        int st = 0;
        const pid_t p = waitpid(-1, &st, 0);
        if (p < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (p == reader.pid && !g_stop) {
            pf::log_info("cv-launch", "cv-reader exited (%s %d): telling the gate, restarting",
                         WIFSIGNALED(st) ? "signal" : "status", WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
            pf::host_notify_reader_down();
            usleep(100000);
            reader.pid = spawn(reader);
            reader.restarts++;
        } else if (p == scope.pid) {
            pf::log_info("cv-launch", "cv-scope finished");
            scope.pid = -1;
            if (a.flag("--exit-with-scope")) break;
        } else {
            for (auto& k : kids)
                if (k.pid == p) {
                    pf::log_info("cv-launch", "%s exited", k.name.c_str());
                    k.pid = -1;
                    if (k.name == "cv-monitor" || k.name == "cv-gate") g_stop = 1;
                }
        }
    }
    // Let the gate notice the end of the picture before tearing down, when asked to linger.
    if (const char* linger = a.get("--linger-ms")) usleep(static_cast<useconds_t>(std::atoi(linger)) * 1000);
    std::vector<pid_t> all{scope.pid, reader.pid};
    for (auto& k : kids) all.push_back(k.pid);
    for (pid_t p : all) if (p > 0) kill(p, SIGTERM);
    // Grace period, then make sure nothing outlives the launcher.
    for (int i = 0; i < 40; ++i) {
        while (waitpid(-1, nullptr, WNOHANG) > 0) {}
        bool alive = false;
        for (pid_t p : all) alive = alive || (p > 0 && kill(p, 0) == 0);
        if (!alive) return 0;
        usleep(50000);
    }
    for (pid_t p : all) if (p > 0) kill(p, SIGKILL);
    while (waitpid(-1, nullptr, 0) > 0) {}
    return 0;
}
