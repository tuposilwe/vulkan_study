#include "renderer/Font.hpp"

#include "core/FileSystem.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace
{
// Reads one UTF-8 character from text at position i and moves i past it.
// Malformed bytes come back as U+FFFD, which the font draws as '?'.
char32_t nextCodepoint(std::string_view text, size_t &i)
{
    auto byte = [&](size_t at) { return static_cast<unsigned char>(text[at]); };
    unsigned char first = byte(i++);
    if (first < 0x80)
        return first;

    // The first byte says how many continuation bytes follow:
    // 110xxxxx one, 1110xxxx two, 11110xxx three.
    int extra = 0;
    char32_t codepoint = 0;
    if ((first & 0xE0) == 0xC0)
        extra = 1, codepoint = first & 0x1F;
    else if ((first & 0xF0) == 0xE0)
        extra = 2, codepoint = first & 0x0F;
    else if ((first & 0xF8) == 0xF0)
        extra = 3, codepoint = first & 0x07;
    else
        return 0xFFFD;

    for (int k = 0; k < extra; ++k)
    {
        // Every continuation byte looks like 10xxxxxx.
        if (i >= text.size() || (byte(i) & 0xC0) != 0x80)
            return 0xFFFD;
        codepoint = (codepoint << 6) | (byte(i++) & 0x3F);
    }
    return codepoint;
}

// One letter's distance field, rendered by stb_truetype, before packing.
struct RenderedGlyph
{
    int glyph = 0; // index into Font::glyphs_
    unsigned char *pixels = nullptr;
    int width = 0;
    int height = 0;
    uint32_t atlasX = 0;
    uint32_t atlasY = 0;
};
} // namespace

Font::Font(const std::filesystem::path &path)
{
    std::vector<char> bytes = FileSystem::readBinaryFile(path);
    fileData_.assign(bytes.begin(), bytes.end());

    if (!stbtt_InitFont(&info_, fileData_.data(), stbtt_GetFontOffsetForIndex(fileData_.data(), 0)))
        throw std::runtime_error("Not a TrueType font: " + path.string());

    // The font's own units (often 1000 or 2048 per em) become baked pixels.
    // ascent is how far letters reach above the baseline, descent how far
    // below (negative), lineGap the extra space between lines.
    scale_ = stbtt_ScaleForPixelHeight(&info_, BAKE_PIXEL_HEIGHT);
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&info_, &ascent, &descent, &lineGap);
    ascent_ = static_cast<float>(ascent) * scale_;
    lineHeight_ = static_cast<float>(ascent - descent + lineGap) * scale_;

    bakeAtlas(path.filename().string());
}

void Font::bakeAtlas(const std::string &name)
{
    glyphs_.resize(ASCII_COUNT + LATIN1_COUNT);

    // Step 1: render each letter's distance field into its own small bitmap.
    // pixel_dist_scale says how much the stored value changes per pixel of
    // distance: SDF_ON_EDGE / SDF_SPREAD, so the value reaches 0 exactly
    // SDF_SPREAD pixels outside the outline.
    const float valuePerPixel = static_cast<float>(SDF_ON_EDGE) / static_cast<float>(SDF_SPREAD);
    std::vector<RenderedGlyph> rendered;
    for (int g = 0; g < ASCII_COUNT + LATIN1_COUNT; ++g)
    {
        int codepoint = g < ASCII_COUNT ? ASCII_FIRST + g : LATIN1_FIRST + (g - ASCII_COUNT);
        int advance = 0, leftBearing = 0;
        stbtt_GetCodepointHMetrics(&info_, codepoint, &advance, &leftBearing);
        glyphs_[g].advance = static_cast<float>(advance) * scale_;

        // xoff and yoff place the bitmap's top-left corner relative to the
        // pen on the baseline. The bitmap includes the SDF_SPREAD border.
        RenderedGlyph glyph{};
        glyph.glyph = g;
        int xoff = 0, yoff = 0;
        glyph.pixels = stbtt_GetCodepointSDF(&info_, scale_, codepoint, SDF_SPREAD,
                                             static_cast<unsigned char>(SDF_ON_EDGE), valuePerPixel,
                                             &glyph.width, &glyph.height, &xoff, &yoff);
        // Letters with no shape, such as a space, have no bitmap.
        if (!glyph.pixels)
            continue;
        glyphs_[g].offset = {static_cast<float>(xoff), static_cast<float>(yoff)};
        glyphs_[g].size = {static_cast<float>(glyph.width), static_cast<float>(glyph.height)};
        rendered.push_back(glyph);
    }

    // Step 2: pack the bitmaps into rows, tallest first, like books on
    // shelves. Each row is as tall as its tallest letter.
    std::sort(rendered.begin(), rendered.end(),
              [](const RenderedGlyph &a, const RenderedGlyph &b) { return a.height > b.height; });
    uint32_t x = GLYPH_GAP, y = GLYPH_GAP, rowHeight = 0;
    for (RenderedGlyph &glyph : rendered)
    {
        uint32_t width = static_cast<uint32_t>(glyph.width), height = static_cast<uint32_t>(glyph.height);
        if (width + 2 * GLYPH_GAP > ATLAS_WIDTH)
            throw std::runtime_error("A letter of " + name + " is wider than the atlas");
        if (x + width + GLYPH_GAP > ATLAS_WIDTH)
        {
            x = GLYPH_GAP;
            y += rowHeight + GLYPH_GAP;
            rowHeight = 0;
        }
        glyph.atlasX = x;
        glyph.atlasY = y;
        x += width + GLYPH_GAP;
        rowHeight = std::max(rowHeight, height);
    }
    atlasHeight_ = y + rowHeight + GLYPH_GAP;

    // Step 3: copy each bitmap into place and record its atlas rectangle.
    // Pixels between letters stay 0: "far outside every outline".
    atlasPixels_.assign(static_cast<size_t>(ATLAS_WIDTH) * atlasHeight_, 0);
    const glm::vec2 atlasSize{static_cast<float>(ATLAS_WIDTH), static_cast<float>(atlasHeight_)};
    for (const RenderedGlyph &glyph : rendered)
    {
        for (int row = 0; row < glyph.height; ++row)
            std::memcpy(&atlasPixels_[(glyph.atlasY + row) * ATLAS_WIDTH + glyph.atlasX],
                        glyph.pixels + row * glyph.width, static_cast<size_t>(glyph.width));
        glm::vec2 corner{static_cast<float>(glyph.atlasX), static_cast<float>(glyph.atlasY)};
        glyphs_[glyph.glyph].uvMin = corner / atlasSize;
        glyphs_[glyph.glyph].uvMax = (corner + glyphs_[glyph.glyph].size) / atlasSize;
        stbtt_FreeSDF(glyph.pixels, nullptr);
    }
}

float Font::outlineDistance(float bakedPixels)
{
    // A little less than the full spread: at the very end of the field the
    // values are clamped to 0 and the outline would turn ragged.
    float pixels = std::clamp(bakedPixels, 0.0f, static_cast<float>(SDF_SPREAD) - 1.0f);
    return pixels * (static_cast<float>(SDF_ON_EDGE) / static_cast<float>(SDF_SPREAD)) / 255.0f;
}

int Font::glyphIndex(char32_t codepoint) const
{
    if (codepoint >= ASCII_FIRST && codepoint < ASCII_FIRST + ASCII_COUNT)
        return static_cast<int>(codepoint - ASCII_FIRST);
    if (codepoint >= LATIN1_FIRST && codepoint < LATIN1_FIRST + LATIN1_COUNT)
        return ASCII_COUNT + static_cast<int>(codepoint - LATIN1_FIRST);
    return -1;
}

void Font::layout(std::string_view text, TextAlign align, std::vector<GlyphQuad> &out) const
{
    float baseline = ascent_; // the first line's letters stand on this y
    size_t lineStart = out.size();

    // Shifts the quads of the finished line so it is aligned around x = 0.
    // lineWidth is where the pen ended: the line's advance width.
    auto finishLine = [&](float lineWidth)
    {
        float shift = 0.0f;
        if (align == TextAlign::Center)
            shift = -lineWidth * 0.5f;
        else if (align == TextAlign::Right)
            shift = -lineWidth;
        for (size_t q = lineStart; q < out.size(); ++q)
        {
            out[q].min.x += shift;
            out[q].max.x += shift;
        }
        lineStart = out.size();
    };

    float penX = 0.0f;
    char32_t previous = 0;
    size_t i = 0;
    while (i < text.size())
    {
        char32_t codepoint = nextCodepoint(text, i);
        if (codepoint == U'\n')
        {
            finishLine(penX);
            penX = 0.0f;
            baseline += lineHeight_;
            previous = 0;
            continue;
        }

        int index = glyphIndex(codepoint);
        if (index < 0)
        {
            codepoint = U'?';
            index = glyphIndex(codepoint);
        }

        // Kerning moves some pairs closer, such as "AV" or "To".
        if (previous != 0)
            penX += static_cast<float>(stbtt_GetCodepointKernAdvance(&info_, static_cast<int>(previous),
                                                                    static_cast<int>(codepoint))) * scale_;
        previous = codepoint;

        const Glyph &glyph = glyphs_[static_cast<size_t>(index)];
        if (glyph.size.x > 0.0f)
        {
            glm::vec2 min{penX + glyph.offset.x, baseline + glyph.offset.y};
            out.push_back(GlyphQuad{min, min + glyph.size, glyph.uvMin, glyph.uvMax});
        }
        penX += glyph.advance;
    }
    finishLine(penX);
}
