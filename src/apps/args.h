// --key value / --flag parsing, nothing more.
#pragma once
#include <cstdlib>
#include <cstring>
#include <string>

namespace clearview {
struct Args {
    int argc;
    char** argv;
    const char* get(const char* key, const char* def = nullptr) const {
        for (int i = 1; i + 1 < argc; ++i)
            if (std::strcmp(argv[i], key) == 0) return argv[i + 1];
        return def;
    }
    double num(const char* key, double def) const {
        const char* v = get(key);
        return v ? std::atof(v) : def;
    }
    bool flag(const char* key) const {
        for (int i = 1; i < argc; ++i)
            if (std::strcmp(argv[i], key) == 0) return true;
        return false;
    }
};
}  // namespace clearview
