// Letters that the chosen font lacks come from another font: Vietnamese ones are
// missing in the font of the console, Japanese ones in the Vietnamese font.
// Plutonium draws all text through these functions; see --wrap in the Makefile.
#include <string>
#include <unordered_map>
#include <pu/Plutonium>
#include "util/lang.hpp"

namespace {
    using namespace pu::ui::render;

    std::unordered_map<TTF_Font*, int>& Sizes()
    {
        static std::unordered_map<TTF_Font*, int> sizes;
        return sizes;
    }

    TTF_Font* Remember(TTF_Font* font, int size)
    {
        if (font != nullptr) Sizes()[font] = size;
        return font;
    }

    // The second font of a text is normally the one with the pictures of the buttons.
    TTF_Font* SecondFont(TTF_Font* font, TTF_Font* second, const char* text)
    {
        if (font == nullptr || text == nullptr) return second;
        bool missing = false;
        for (const auto* at = reinterpret_cast<const unsigned char*>(text); *at != 0;) {
            const int length = *at < 0x80 ? 1 : *at < 0xE0 ? 2 : *at < 0xF0 ? 3 : 4;
            unsigned code = length == 1 ? *at : *at & (0x7F >> length);
            for (int i = 1; i < length; i++) {
                if ((at[i] & 0xC0) != 0x80) return second;
                code = code << 6 | (at[i] & 0x3F);
            }
            at += length;
            if (code >= 0xE000 && code <= 0xF8FF) return second;
            if (code >= 0x80 && code < 0x10000 && !TTF_GlyphIsProvided(font, static_cast<Uint16>(code))) missing = true;
        }
        const auto size = Sizes().find(font);
        if (!missing || size == Sizes().end()) return second;
        auto* vietnamese = LoadFont(Language::kVietnameseFont, size->second);
        auto* other = font == vietnamese ? LoadSharedFont(SharedFont::Standard, size->second) : vietnamese;
        return other != nullptr ? other : second;
    }
}

extern "C" {
    TTF_Font* __real_TTF_OpenFont(const char* file, int size);
    TTF_Font* __real_TTF_OpenFontRW(SDL_RWops* source, int freeSource, int size);
    int __real_TTF_SizeUTF8(TTF_Font* font, TTF_Font* second, const char* text, int* width, int* height);
    SDL_Surface* __real_TTF_RenderUTF8_Blended_Wrapped(TTF_Font* font, TTF_Font* second, const char* text, SDL_Color color, Uint32 width);

    TTF_Font* __wrap_TTF_OpenFont(const char* file, int size) { return Remember(__real_TTF_OpenFont(file, size), size); }
    TTF_Font* __wrap_TTF_OpenFontRW(SDL_RWops* source, int freeSource, int size) { return Remember(__real_TTF_OpenFontRW(source, freeSource, size), size); }
    int __wrap_TTF_SizeUTF8(TTF_Font* font, TTF_Font* second, const char* text, int* width, int* height)
    {
        return __real_TTF_SizeUTF8(font, SecondFont(font, second, text), text, width, height);
    }
    SDL_Surface* __wrap_TTF_RenderUTF8_Blended_Wrapped(TTF_Font* font, TTF_Font* second, const char* text, SDL_Color color, Uint32 width)
    {
        return __real_TTF_RenderUTF8_Blended_Wrapped(font, SecondFont(font, second, text), text, color, width);
    }
}
