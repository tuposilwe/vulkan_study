// Game holds the game world and its rules. It knows nothing about Vulkan;
// buildFrame() describes the world as plain data for the renderer.
#include "game/Game.hpp"

#include "core/Input.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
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
FrameData Game::buildFrame(float aspectRatio) const
{
    FrameData frame{};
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
    return frame;
}
