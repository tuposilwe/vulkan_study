#pragma once

#include <glm/glm.hpp>

#include <string>
#include <vector>

// How a texture is filtered when it is drawn larger or smaller than its
// pixel size.
enum class TextureFilter
{
    Linear,  // blends neighbouring pixels: smooth, for photos and painted art
    Nearest, // picks the closest pixel: sharp blocks, for pixel art
};

// How an image fills its quad when their proportions differ.
enum class TextureFit
{
    // The quad is widened or narrowed to the image's proportions. The whole
    // image shows, undistorted, but the drawn width is scale.x times the
    // image's width / height. For pictures and characters.
    KeepAspect,
    // The quad keeps exactly the size its matrix gives, and the image shows
    // only its middle part with the quad's proportions. Undistorted, and
    // the drawn size matches the transform's scale, so it suits physics
    // bodies, whose collision box is that scale.
    Crop,
    // The quad keeps its size and the whole image is squeezed to fit.
    Stretch,
};

// One textured quad to draw.
struct QuadDraw
{
    glm::mat4 model{1.0f};
    // Path under the assets folder, such as "textures/krita.jfif". An empty
    // name draws plain white. The renderer loads each file once, the first
    // time it is used, and keeps it until Renderer::unloadTexture.
    std::string texture;
    TextureFilter filter = TextureFilter::Linear;
    // Multiplies the texture's colors. White leaves the image unchanged;
    // a lower alpha makes the whole quad see-through.
    glm::vec4 color{1.0f};
    TextureFit fit = TextureFit::KeepAspect;
};

// How each line of a TextDraw sits around its position.
enum class TextAlign
{
    Left,   // lines start at the position
    Center, // lines are centered on the position
    Right,  // lines end at the position
};

// Which coordinates a TextDraw's position and size use.
enum class TextSpace
{
    // Window pixels: (0, 0) is the top-left corner, y grows downwards. The
    // camera does not move it. For scores, menus and debug readouts.
    Screen,
    // World units, like entities: it moves and zooms with the camera. For
    // labels that belong to something in the world.
    World,
};

// A piece of text to draw.
struct TextDraw
{
    // UTF-8. '\n' starts a new line. Letters the font lacks show as '?'.
    std::string text;
    // The top of the first line. Its x is where lines start, their middle
    // or their end, depending on align.
    glm::vec2 position{0.0f};
    // Height of a line's letters, from the top of the tallest to the bottom
    // of the lowest, in pixels (Screen) or world units (World).
    float size = 32.0f;
    glm::vec4 color{1.0f};
    TextAlign align = TextAlign::Left;
    TextSpace space = TextSpace::Screen;
    // Font file under the assets folder. Each font is loaded once, the first
    // time it is used, and kept for the rest of the run.
    std::string font = "fonts/FiraSans-Regular.ttf";
    // A band of outlineColor around every letter, outlineWidth wide in the
    // same units as size. 0 draws no outline. The widest possible outline
    // is about 15% of size; wider values are clamped.
    float outlineWidth = 0.0f;
    glm::vec4 outlineColor{0.0f, 0.0f, 0.0f, 1.0f};
};

// What the game asks the renderer to draw this frame. It is plain data with
// no Vulkan types, so game code can build it without knowing about Vulkan.
struct FrameData
{
    glm::vec4 clearColor{0.03f, 0.04f, 0.08f, 1.0f};
    // Camera transform applied to every object.
    glm::mat4 viewProjection{1.0f};
    // Drawn in this order with alpha blending, so later quads appear on top.
    // Put background objects first and foreground objects last.
    std::vector<QuadDraw> quads;
    // Drawn after every quad, so text is always on top. Among themselves,
    // later texts appear on top of earlier ones.
    std::vector<TextDraw> texts;
};
