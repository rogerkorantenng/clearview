#pragma once
#include <SDL.h>

namespace clearview::ui {
void fill_round_rect(SDL_Renderer* r, SDL_Rect box, int radius, SDL_Color c);
void fill_circle(SDL_Renderer* r, int cx, int cy, int radius, SDL_Color c);
void ring(SDL_Renderer* r, int cx, int cy, int radius, int thickness, SDL_Color c);
void dashed_ring(SDL_Renderer* r, int cx, int cy, int radius, int thickness, int dashes, SDL_Color c);
void check_mark(SDL_Renderer* r, int cx, int cy, int size, int thickness, SDL_Color c);
}  // namespace clearview::ui
