#pragma once

#include <glm/glm.hpp>

#include <string>
#include <vector>

// One textured quad to draw.
struct QuadDraw
{
    glm::mat4 model{1.0f};
    // Path under the assets folder, such as "textures/krita.jfif". An empty
    // name draws plain white. The renderer loads each file once, the first
    // time it is used, and keeps it for later frames.
    std::string texture;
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
};
