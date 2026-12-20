// Game holds the game world and its rules. It knows nothing about Vulkan;
// buildFrame() describes the world as plain data for the renderer.
#include "game/Game.hpp"

#include "core/Input.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace
{
constexpr float ROTATION_SPEED = glm::half_pi<float>(); // radians per second
} // namespace

Game::Game()
{
    // One textured quad in the middle of the screen.
    scene_.entities.push_back(Entity{"quad", Transform{}, "textures/krita.jfif"});
}

void Game::update(float deltaSeconds, const Input &input)
{
    fpsSeconds_ += deltaSeconds;
    ++fpsFrames_;
    if (fpsSeconds_ >= 0.5f)
    {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "FPS: %.0f", static_cast<float>(fpsFrames_) / fpsSeconds_);
        fpsText_ = buffer;
        fpsSeconds_ = 0.0f;
        fpsFrames_ = 0;
    }

    if (input.isDown(Key::Escape))
        wantsToQuit_ = true;

    // Multiplying by deltaSeconds keeps the speed the same at any frame rate.
    if (Entity *quad = scene_.find("quad"))
    {
        if (input.isDown(Key::Left))
            quad->transform.rotation += ROTATION_SPEED * deltaSeconds;
        if (input.isDown(Key::Right))
            quad->transform.rotation -= ROTATION_SPEED * deltaSeconds;
    }
}

// Takes a snapshot of the scene for the renderer: one QuadDraw per entity,
// plus the camera matrix. Called once per frame, after update().
FrameData Game::buildFrame(glm::vec2 windowSize) const
{
    FrameData frame{};
    // A minimized window is 0 pixels tall; any ratio works, nothing is drawn.
    float aspectRatio = windowSize.y > 0.0f ? windowSize.x / windowSize.y : 1.0f;
    frame.viewProjection = camera_.viewProjection(aspectRatio);

    // Transparent sprites must be drawn back to front: each one blends with
    // whatever is already on screen. Sort by layer, lowest first. A stable
    // sort keeps the scene order for entities on the same layer.
    std::vector<const Entity *> ordered;
    ordered.reserve(scene_.entities.size());
    for (const Entity &entity : scene_.entities)
        ordered.push_back(&entity);
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const Entity *a, const Entity *b)
                     { return a->layer < b->layer; });

    for (const Entity *entity : ordered)
        frame.quads.push_back(QuadDraw{entity->transform.matrix(), entity->texture, entity->filter});

    // Text in window pixels: it stays put when the camera moves.
    TextDraw title{"Vulkan Study", {24.0f, 20.0f}, 48.0f};
    title.outlineWidth = 3.0f; // pixels, like size
    title.outlineColor = {0.05f, 0.1f, 0.35f, 1.0f};
    frame.texts.push_back(title);
    frame.texts.push_back(TextDraw{"Left / Right arrows rotate the picture. Esc quits.", {24.0f, 76.0f}, 24.0f,
                                   {0.75f, 0.8f, 0.9f, 1.0f}});
    // Right-aligned: the line ends 24 pixels from the window's right edge.
    frame.texts.push_back(TextDraw{fpsText_, {windowSize.x - 24.0f, 20.0f}, 24.0f, {1.0f, 0.85f, 0.3f, 1.0f},
                                   TextAlign::Right});

    // Large text in the bottom-left corner: distance-field letters stay sharp far above
    // the size they were baked at.
    TextDraw big{"SDF", {24.0f, windowSize.y - 130.0f}, 110.0f, {1.0f, 0.55f, 0.2f, 1.0f}};
    big.outlineWidth = 6.0f;
    big.outlineColor = {0.2f, 0.05f, 0.0f, 1.0f};
    frame.texts.push_back(big);

    // Text in the world, under the picture: it moves and zooms with the
    // camera like an entity would.
    if (const Entity *quad = scene_.find("quad"))
        frame.texts.push_back(TextDraw{"krita.jfif", quad->transform.position + glm::vec2(0.0f, 0.6f), 0.12f,
                                       glm::vec4(1.0f), TextAlign::Center, TextSpace::World});
    return frame;
}
