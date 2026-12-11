// TrueType text for SDL2 via stb_truetype: one baked atlas per pixel size.
#pragma once
#include <SDL.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace clearview::ui {

class Font {
public:
    bool load(const std::string& ttf_path);
    // Draw UTF-8/ASCII text with its top-left at (x, y). Returns the advance width.
    int draw(SDL_Renderer* r, const std::string& text, int x, int y, int px, SDL_Color c);
    int width(const std::string& text, int px);
    int line_height(int px);
    Font();
    ~Font();

private:
    struct Atlas;
    Atlas* atlas(SDL_Renderer* r, int px);
    std::vector<unsigned char> data_;
    std::map<int, std::unique_ptr<Atlas>> atlases_;
};

}  // namespace clearview::ui
