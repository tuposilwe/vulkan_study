// Game holds the game world and its rules. It knows nothing about Vulkan;
// buildFrame() describes the world as plain data for the renderer.
#include "game/Game.hpp"

#include "core/Input.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <vector>

namespace
{
constexpr float ROTATION_SPEED = glm::half_pi<float>(); // radians per second

// The view shows 2 / zoom meters from top to bottom: 16 meters here, from
// y = -8 at the top to y = 8 at the bottom.
constexpr float CAMERA_ZOOM = 1.0f / 8.0f;
// Boxes below this line fell off the world and are removed.
constexpr float FALL_LIMIT_Y = 20.0f;

const std::array<glm::vec4, 5> BOX_COLORS{
    glm::vec4{0.95f, 0.45f, 0.35f, 1.0f}, glm::vec4{0.98f, 0.78f, 0.30f, 1.0f},
    glm::vec4{0.45f, 0.80f, 0.50f, 1.0f}, glm::vec4{0.40f, 0.65f, 0.95f, 1.0f},
    glm::vec4{0.75f, 0.55f, 0.90f, 1.0f}};
} // namespace

Game::Game()
{
    camera_.zoom = CAMERA_ZOOM;

    // The picture hangs in the background, behind everything (layer -1). It
    // has no body, so boxes pass in front of it.
    Entity picture{"picture", Transform{{0.0f, -1.5f}}, "textures/krita.jfif"};
    picture.transform.scale = {7.0f, 7.0f};
    picture.layer = -1;
    scene_.entities.push_back(picture);

    // Static bodies: the ground and two tilted platforms. Positive rotation
    // turns clockwise on screen, because y points down: the left platform
    // slopes down to the right, the right one down to the left.
    const glm::vec4 groundColor{0.30f, 0.34f, 0.45f, 1.0f};
    addBox("ground", Transform{{0.0f, 7.5f}, 0.0f, {30.0f, 1.0f}}, BodyType::Static, groundColor);
    addBox("left platform", Transform{{-9.0f, 1.5f}, 0.3f, {7.0f, 0.4f}}, BodyType::Static, groundColor);
    addBox("right platform", Transform{{9.0f, -1.0f}, -0.3f, {7.0f, 0.4f}}, BodyType::Static, groundColor);

    // A pyramid of 1-meter boxes standing on the ground, whose top is at
    // y = 7, right of the picture. Each row is centered over the one below.
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4 - row; ++column)
        {
            float x = 5.0f + (static_cast<float>(column) - static_cast<float>(3 - row) * 0.5f) * 1.05f;
            float y = 6.5f - static_cast<float>(row);
            addBox("box", Transform{{x, y}, 0.0f, {1.0f, 1.0f}}, BodyType::Dynamic,
                   BOX_COLORS[static_cast<size_t>(row + column) % BOX_COLORS.size()]);
        }
}

void Game::addBox(const std::string &name, const Transform &transform, BodyType type, glm::vec4 color)
{
    Entity entity{name, transform};
    entity.color = color;
    entity.body = physics_.addBox(transform, type);
    scene_.entities.push_back(entity);
    if (type == BodyType::Dynamic)
        ++boxCount_;
}

void Game::dropBox()
{
    std::uniform_real_distribution<float> x(-11.0f, 11.0f);
    std::uniform_real_distribution<float> size(0.5f, 1.6f);
    std::uniform_real_distribution<float> angle(0.0f, glm::pi<float>());
    std::uniform_int_distribution<size_t> color(0, BOX_COLORS.size() - 1);
    float side = size(random_);
    // Just above the top of the view, y = -8.
    addBox("box", Transform{{x(random_), -9.0f}, angle(random_), {side, side}}, BodyType::Dynamic,
           BOX_COLORS[color(random_)]);
}

void Game::syncPhysics()
{
    for (Entity &entity : scene_.entities)
        if (b2Body_IsValid(entity.body) && b2Body_GetType(entity.body) == b2_dynamicBody)
            Physics::readTransform(entity.body, entity.transform);

    // Remove what fell off the edge, so the world does not keep simulating
    // boxes nobody can see.
    std::erase_if(scene_.entities, [&](const Entity &entity)
                  {
                      if (!b2Body_IsValid(entity.body) || entity.transform.position.y < FALL_LIMIT_Y)
                          return false;
                      physics_.removeBody(entity.body);
                      --boxCount_;
                      return true;
                  });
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

    // React to the moment Space goes down, not to every frame it is held.
    bool spaceDown = input.isDown(Key::Space);
    if (spaceDown && !spaceWasDown_)
        dropBox();
    spaceWasDown_ = spaceDown;

    // Multiplying by deltaSeconds keeps the speed the same at any frame rate.
    if (Entity *picture = scene_.find("picture"))
    {
        if (input.isDown(Key::Left))
            picture->transform.rotation -= ROTATION_SPEED * deltaSeconds;
        if (input.isDown(Key::Right))
            picture->transform.rotation += ROTATION_SPEED * deltaSeconds;
    }

    // Physics runs in fixed steps, then the entities follow their bodies.
    physics_.update(deltaSeconds);
    syncPhysics();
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
        frame.quads.push_back(
            QuadDraw{entity->transform.matrix(), entity->texture, entity->filter, entity->color});

    // Text in window pixels: it stays put when the camera moves.
    TextDraw title{"Vulkan Study", {24.0f, 20.0f}, 48.0f};
    title.outlineWidth = 3.0f; // pixels, like size
    title.outlineColor = {0.05f, 0.1f, 0.35f, 1.0f};
    frame.texts.push_back(title);
    frame.texts.push_back(TextDraw{"Space drops a box. Left / Right rotate the picture. Esc quits.",
                                   {24.0f, 76.0f}, 24.0f, {0.75f, 0.8f, 0.9f, 1.0f}});
    // Right-aligned: the lines end 24 pixels from the window's right edge.
    frame.texts.push_back(TextDraw{fpsText_, {windowSize.x - 24.0f, 20.0f}, 24.0f, {1.0f, 0.85f, 0.3f, 1.0f},
                                   TextAlign::Right});
    TextDraw boxes{"Boxes: " + std::to_string(boxCount_), {windowSize.x - 24.0f, 52.0f}, 32.0f,
                   {1.0f, 0.55f, 0.2f, 1.0f}, TextAlign::Right};
    boxes.outlineWidth = 2.0f;
    boxes.outlineColor = {0.2f, 0.05f, 0.0f, 1.0f};
    frame.texts.push_back(boxes);

    // Text in the world, under the picture: it moves and zooms with the
    // camera like an entity would. Sizes are in meters here.
    if (const Entity *picture = scene_.find("picture"))
        frame.texts.push_back(TextDraw{"krita.jfif", picture->transform.position + glm::vec2(0.0f, 3.8f), 0.6f,
                                       glm::vec4(1.0f, 1.0f, 1.0f, 0.8f), TextAlign::Center,
                                       TextSpace::World});
    return frame;
}
