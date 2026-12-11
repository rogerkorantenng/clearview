#include "cv_expect.h"

int main(int argc, char** argv) {
    int run = 0;
    for (auto& c : t::cases()) {
        if (argc > 1 && std::string(argv[1]) != c.name) continue;
        const int before = t::failures();
        c.fn();
        std::printf("%s %s\n", t::failures() == before ? "ok  " : "FAIL", c.name);
        run++;
    }
    std::printf("%d tests, %d failed checks\n", run, t::failures());
    return t::failures() ? 1 : 0;
}
