#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb_truetype.h"

#include "font.h"

#include <cstdio>

namespace clearview::ui {

struct Font::Atlas {
    SDL_Texture* tex = nullptr;
    stbtt_bakedchar chars[96];
    int px = 0, w = 0, h = 0, ascent = 0, line = 0;
};

Font::Font() = default;

Font::~Font() {
    for (auto& [px, a] : atlases_)
        if (a->tex) SDL_DestroyTexture(a->tex);
}

bool Font::load(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    data_.resize(static_cast<size_t>(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    const bool ok = std::fread(data_.data(), 1, data_.size(), f) == data_.size();
    std::fclose(f);
    return ok;
}

Font::Atlas* Font::atlas(SDL_Renderer* r, int px) {
    auto it = atlases_.find(px);
    if (it != atlases_.end()) return it->second.get();
    auto a = std::make_unique<Atlas>();
    a->px = px;
    a->w = 1024;
    a->h = px * 8 < 256 ? 256 : px * 8;
    std::vector<unsigned char> mono(static_cast<size_t>(a->w) * a->h);
    stbtt_BakeFontBitmap(data_.data(), 0, static_cast<float>(px), mono.data(), a->w, a->h, 32, 96, a->chars);
    stbtt_fontinfo info;
    stbtt_InitFont(&info, data_.data(), 0);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    const float s = stbtt_ScaleForPixelHeight(&info, static_cast<float>(px));
    a->ascent = static_cast<int>(asc * s + 0.5f);
    a->line = static_cast<int>((asc - desc + gap) * s + 0.5f);
    std::vector<uint32_t> rgba(mono.size());
    for (size_t i = 0; i < mono.size(); ++i) rgba[i] = (static_cast<uint32_t>(mono[i]) << 24) | 0x00FFFFFFu;
    a->tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, a->w, a->h);
    SDL_UpdateTexture(a->tex, nullptr, rgba.data(), a->w * 4);
    SDL_SetTextureBlendMode(a->tex, SDL_BLENDMODE_BLEND);
    Atlas* raw = a.get();
    atlases_[px] = std::move(a);
    return raw;
}

int Font::line_height(int px) {
    stbtt_fontinfo info;
    stbtt_InitFont(&info, data_.data(), 0);
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    return static_cast<int>((asc - desc + gap) * stbtt_ScaleForPixelHeight(&info, static_cast<float>(px)) + 0.5f);
}

int Font::width(const std::string& text, int px) {
    stbtt_fontinfo info;
    stbtt_InitFont(&info, data_.data(), 0);
    const float s = stbtt_ScaleForPixelHeight(&info, static_cast<float>(px));
    float w = 0;
    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 128) continue;
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&info, ch, &adv, &lsb);
        w += adv * s;
    }
    return static_cast<int>(w + 0.5f);
}

int Font::draw(SDL_Renderer* r, const std::string& text, int x, int y, int px, SDL_Color c) {
    Atlas* a = atlas(r, px);
    SDL_SetTextureColorMod(a->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(a->tex, c.a);
    float fx = static_cast<float>(x), fy = static_cast<float>(y + a->ascent);
    for (unsigned char ch : text) {
        if (ch < 32 || ch >= 128) continue;
        stbtt_aligned_quad q;
        stbtt_GetBakedQuad(a->chars, a->w, a->h, ch - 32, &fx, &fy, &q, 1);
        SDL_Rect src{static_cast<int>(q.s0 * a->w), static_cast<int>(q.t0 * a->h),
                     static_cast<int>((q.s1 - q.s0) * a->w + 0.5f), static_cast<int>((q.t1 - q.t0) * a->h + 0.5f)};
        SDL_Rect dst{static_cast<int>(q.x0), static_cast<int>(q.y0), src.w, src.h};
        SDL_RenderCopy(r, a->tex, &src, &dst);
    }
    return static_cast<int>(fx) - x;
}

}  // namespace clearview::ui
