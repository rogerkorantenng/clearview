#include "scope_canvas.h"

#include <algorithm>
#include <cmath>

namespace clearview::ui {

namespace {
void set(SDL_Renderer* r, SDL_Color c) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}
}  // namespace

void fill_round_rect(SDL_Renderer* r, SDL_Rect b, int rad, SDL_Color c) {
    set(r, c);
    rad = std::min(rad, std::min(b.w, b.h) / 2);
    for (int y = 0; y < b.h; ++y) {
        int inset = 0;
        const int dy = y < rad ? rad - y : (y >= b.h - rad ? y - (b.h - rad - 1) : 0);
        if (dy > 0) inset = rad - static_cast<int>(std::sqrt(static_cast<double>(rad * rad - dy * dy)) + 0.5);
        SDL_RenderDrawLine(r, b.x + inset, b.y + y, b.x + b.w - 1 - inset, b.y + y);
    }
}

void fill_circle(SDL_Renderer* r, int cx, int cy, int rad, SDL_Color c) {
    set(r, c);
    for (int dy = -rad; dy <= rad; ++dy) {
        const int dx = static_cast<int>(std::sqrt(static_cast<double>(rad * rad - dy * dy)));
        SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

void ring(SDL_Renderer* r, int cx, int cy, int rad, int th, SDL_Color c) {
    set(r, c);
    const int ri = rad - th;
    for (int dy = -rad; dy <= rad; ++dy) {
        const int xo = static_cast<int>(std::sqrt(static_cast<double>(rad * rad - dy * dy)));
        const int xi = std::abs(dy) < ri ? static_cast<int>(std::sqrt(static_cast<double>(ri * ri - dy * dy))) : -1;
        if (xi < 0) {
            SDL_RenderDrawLine(r, cx - xo, cy + dy, cx + xo, cy + dy);
        } else {
            SDL_RenderDrawLine(r, cx - xo, cy + dy, cx - xi, cy + dy);
            SDL_RenderDrawLine(r, cx + xi, cy + dy, cx + xo, cy + dy);
        }
    }
}

void dashed_ring(SDL_Renderer* r, int cx, int cy, int rad, int th, int dashes, SDL_Color c) {
    set(r, c);
    const double step = 2 * M_PI / (dashes * 2);
    for (int i = 0; i < dashes * 2; i += 2) {
        for (double a = i * step; a < (i + 1) * step; a += 0.01) {
            for (int t = 0; t < th; ++t) {
                const double rr = rad - t;
                SDL_RenderDrawPoint(r, cx + static_cast<int>(rr * std::cos(a)), cy + static_cast<int>(rr * std::sin(a)));
            }
        }
    }
}

void check_mark(SDL_Renderer* r, int cx, int cy, int s, int th, SDL_Color c) {
    set(r, c);
    const SDL_Point a{cx - s / 2, cy}, b{cx - s / 8, cy + s / 3}, d{cx + s / 2, cy - s / 3};
    for (int t = -th / 2; t <= th / 2; ++t) {
        SDL_RenderDrawLine(r, a.x, a.y + t, b.x, b.y + t);
        SDL_RenderDrawLine(r, b.x, b.y + t, d.x, d.y + t);
    }
}

}  // namespace clearview::ui
