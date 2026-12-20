#pragma once

#include "renderer/FrameData.hpp"

#include <stb_truetype.h>

#include <glm/glm.hpp>

#include <filesystem>
#include <string_view>
#include <vector>

// One letter of laid-out text: where it goes and which part of the atlas
// it shows. Positions are in atlas pixels, y pointing down, with (0, 0) at
// the top-left corner of the text.
struct GlyphQuad
{
    glm::vec2 min{};
    glm::vec2 max{};
    glm::vec2 uvMin{};
    glm::vec2 uvMax{};
};

// A TrueType font baked into a signed distance field (SDF) atlas: one image
// that holds every letter side by side. The renderer puts the atlas in the
// texture array like any other texture, and draws each letter as a quad
// that shows only that letter's rectangle of the atlas.
//
// An SDF pixel does not store how much of the pixel the letter covers. It
// stores how far the pixel is from the letter's outline:
//
//   SDF_ON_EDGE (128)  exactly on the outline
//   above              inside the letter, 255 at SDF_SPREAD pixels deep
//   below              outside, 0 at SDF_SPREAD pixels away or further
//
// Distances blend smoothly when the GPU filters between pixels, so the
// shader can find the outline at any scale: text stays sharp far above the
// baked size. And because the shader knows the distance to the outline, it
// can draw an outline of any width around it for free.
//
// This class only does CPU work: it reads the file, renders the distance
// fields and lays out strings. It never touches Vulkan.
class Font
{
public:
    // Height of the baked letters in pixels, from the top of the tallest
    // letter to the bottom of the lowest descender. SDF text stays sharp
    // well above this, so it can be smaller than a coverage atlas would need.
    static constexpr float BAKE_PIXEL_HEIGHT = 48.0f;
    // How many pixels around each letter the distance field covers. Outlines
    // can be at most this wide, measured at the baked size.
    static constexpr int SDF_SPREAD = 8;
    // The stored value for "exactly on the outline". The text shader gets
    // the same number through a specialization constant.
    static constexpr int SDF_ON_EDGE = 128;

    // Reads the .ttf or .otf file and bakes the atlas. Throws if the file is
    // missing, is not a font, or does not fit the atlas.
    explicit Font(const std::filesystem::path &path);

    Font(const Font &) = delete;
    Font &operator=(const Font &) = delete;

    // The atlas, one byte per pixel: the distance values described above.
    const std::vector<unsigned char> &atlasPixels() const { return atlasPixels_; }
    uint32_t atlasWidth() const { return ATLAS_WIDTH; }
    uint32_t atlasHeight() const { return atlasHeight_; }

    // Converts an outline width in baked pixels into the shader's units: how
    // far below SDF_ON_EDGE / 255 the outline's outer edge lies. Widths
    // beyond the spread are clamped, because the field stops there.
    static float outlineDistance(float bakedPixels);

    // Turns UTF-8 text into one quad per visible letter, appended to out.
    // '\n' starts a new line. Letters the atlas lacks are drawn as '?'.
    // Each line is aligned on its own: Left starts at x = 0, Center puts
    // the middle of the line at x = 0, Right ends it at x = 0.
    void layout(std::string_view text, TextAlign align, std::vector<GlyphQuad> &out) const;

private:
    // The atlas is this wide; its height grows to fit the letters.
    static constexpr uint32_t ATLAS_WIDTH = 1024;
    // Empty pixels between letters. Each distance field already fades to 0
    // at its border, so a small gap is enough to keep mipmaps clean.
    static constexpr uint32_t GLYPH_GAP = 2;
    // Baked letters: printable ASCII, and Latin-1 (accents such as é, ü, ñ).
    static constexpr int ASCII_FIRST = 32, ASCII_COUNT = 95;   // ' ' to '~'
    static constexpr int LATIN1_FIRST = 160, LATIN1_COUNT = 96; // no-break space to 'ÿ'

    struct Glyph
    {
        // The bitmap's top-left corner relative to the pen on the baseline,
        // and its size, in baked pixels. Zero size for letters with no
        // shape, such as a space.
        glm::vec2 offset{};
        glm::vec2 size{};
        glm::vec2 uvMin{};
        glm::vec2 uvMax{};
        // How far the pen moves right after this letter.
        float advance = 0.0f;
    };

    // Index into glyphs_ for a codepoint, or -1 if it was not baked.
    int glyphIndex(char32_t codepoint) const;
    // Renders every baked letter's distance field and packs them into
    // atlasPixels_.
    void bakeAtlas(const std::string &name);

    // stb_truetype reads the font file in place, so the bytes are kept.
    std::vector<unsigned char> fileData_;
    stbtt_fontinfo info_{};
    // Converts the font's internal units to baked pixels.
    float scale_ = 1.0f;
    float ascent_ = 0.0f;
    float lineHeight_ = 0.0f;
    // The ASCII range first, then Latin-1.
    std::vector<Glyph> glyphs_;
    uint32_t atlasHeight_ = 0;
    std::vector<unsigned char> atlasPixels_;
};
