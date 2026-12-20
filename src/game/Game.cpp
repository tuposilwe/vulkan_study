// Game holds the game world and its rules. It knows nothing about Vulkan;
// buildFrame() describes the world as plain data for the renderer.
#include "game/Game.hpp"

#include "core/FileSystem.hpp"
#include "core/Input.hpp"
#include "game/Silhouette.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
// The view shows 2 / zoom meters from top to bottom: 16 meters here, from
// y = -8 at the top to y = 8 at the bottom.
constexpr float CAMERA_ZOOM = 1.0f / 8.0f;
// Boxes below this line fell off the world and are removed.
constexpr float FALL_LIMIT_Y = 20.0f;

// The player: Mario's picture on a physics body. Width and height follow
// the picture's proportions (250 x 329 pixels), so it can be drawn with
// TextureFit::Stretch without squashing the picture, and the drawn
// rectangle is exactly the one the body's corners are measured in.
constexpr glm::vec2 MARIO_START{0.0f, -2.5f};
constexpr glm::vec2 MARIO_SIZE{2.3f, 3.0f};
// The arrow keys accelerate it by this much, in meters per second squared.
// Gravity is 9.81, so holding Up climbs at about 15 net.
constexpr float MARIO_PUSH = 25.0f;
// Damping slowly takes away speed and spin, like air resistance, so the
// player does not drift forever after a push.
constexpr float MARIO_LINEAR_DAMPING = 0.8f;
constexpr float MARIO_ANGULAR_DAMPING = 1.0f;
// Leaving this area puts it back at the start.
constexpr glm::vec2 MARIO_BOUNDS{16.0f, 12.0f};
// White leaves the picture's colors unchanged.
constexpr glm::vec4 MARIO_COLOR{1.0f};
const std::string MARIO_TEXTURE = "textures/Mario_by_Shigehisa_Nakaue.png";

// The left platform spins around its center at this speed, in radians per
// second: a full turn takes about 10 seconds. Positive is clockwise on
// screen, because y points down.
constexpr float LEFT_PLATFORM_SPIN = 0.6f;
// The right platform slides between these x positions, in meters, at this
// speed in meters per second, turning back at each end.
constexpr float RIGHT_PLATFORM_MIN_X = 3.0f;
constexpr float RIGHT_PLATFORM_MAX_X = 10.0f;
constexpr float RIGHT_PLATFORM_SPEED = 2.0f;

// Every dynamic box shows this picture, untinted.
const std::string BOX_TEXTURE = "textures/krita.jfif";
constexpr glm::vec4 BOX_COLOR{1.0f};
} // namespace

Game::Game()
{
    camera_.zoom = CAMERA_ZOOM;

    mario_ = Transform{MARIO_START, 0.0f, MARIO_SIZE};
    // The collision shape follows Mario, not the picture's rectangle: its
    // corners are transparent, and colliding with them would make him seem
    // to float above what he lands on. The picture is stretched over the
    // body's rectangle, so texture coordinates map straight to body space:
    // (uv - 0.5) * size.
    std::vector<glm::vec2> outline =
        Silhouette::convexOutline(FileSystem::assetPath(MARIO_TEXTURE), B2_MAX_POLYGON_VERTICES);
    for (glm::vec2 &corner : outline)
        corner = (corner - 0.5f) * MARIO_SIZE;
    // Without an outline (missing file, nothing visible), the whole
    // rectangle collides.
    marioBody_ = outline.empty() ? physics_.addBox(mario_, BodyType::Dynamic)
                                 : physics_.addPolygon(mario_, outline, BodyType::Dynamic);
    b2Body_SetLinearDamping(marioBody_, MARIO_LINEAR_DAMPING);
    b2Body_SetAngularDamping(marioBody_, MARIO_ANGULAR_DAMPING);

    // The ground and two tilted platforms. Positive rotation turns
    // clockwise on screen, because y points down: the left platform starts
    // sloping down to the right, the right one down to the left.
    const glm::vec4 groundColor{0.30f, 0.34f, 0.45f, 1.0f};
    addBox("ground", Transform{{0.0f, 7.5f}, 0.0f, {30.0f, 1.0f}}, BodyType::Static, groundColor);
    // The left platform is kinematic: Box2D turns it at a set speed, and it
    // flips off whatever lands on it. Setting the velocity once is enough;
    // nothing slows a kinematic body down.
    addBox("left platform", Transform{{-9.0f, 1.5f}, 0.3f, {7.0f, 0.4f}}, BodyType::Kinematic, groundColor);
    b2Body_SetAngularVelocity(scene_.entities.back().body, LEFT_PLATFORM_SPIN);
    // The right platform is kinematic too, sliding left and right; update()
    // turns it around at the ends of its track.
    addBox("right platform", Transform{{9.0f, -1.0f}, -0.3f, {7.0f, 0.4f}}, BodyType::Kinematic, groundColor);
    rightPlatformBody_ = scene_.entities.back().body;
    b2Body_SetLinearVelocity(rightPlatformBody_, b2Vec2{-RIGHT_PLATFORM_SPEED, 0.0f});

    // A pyramid of 1-meter boxes standing on the ground, whose top is at
    // y = 7, in the middle. Each row is centered over the one below.
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4 - row; ++column)
        {
            float x = (static_cast<float>(column) - static_cast<float>(3 - row) * 0.5f) * 1.05f;
            float y = 6.5f - static_cast<float>(row);
            addBox("box", Transform{{x, y}, 0.0f, {1.0f, 1.0f}}, BodyType::Dynamic, BOX_COLOR, BOX_TEXTURE);
        }
}

void Game::addBox(const std::string &name, const Transform &transform, BodyType type, glm::vec4 color,
                  const std::string &texture)
{
    Entity entity{name, transform, texture};
    entity.color = color;
    entity.fit = TextureFit::Crop;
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
    float side = size(random_);
    // Just above the top of the view, y = -8.
    addBox("box", Transform{{x(random_), -9.0f}, angle(random_), {side, side}}, BodyType::Dynamic, BOX_COLOR,
           BOX_TEXTURE);
}

void Game::resetMario()
{
    b2Body_SetTransform(marioBody_, b2Vec2{MARIO_START.x, MARIO_START.y}, b2MakeRot(0.0f));
    b2Body_SetLinearVelocity(marioBody_, b2Vec2{0.0f, 0.0f});
    b2Body_SetAngularVelocity(marioBody_, 0.0f);
    Physics::readTransform(marioBody_, mario_);
}

void Game::syncPhysics()
{
    for (Entity &entity : scene_.entities)
        if (b2Body_IsValid(entity.body) && b2Body_GetType(entity.body) != b2_staticBody)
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

    // Arrow keys push Mario. y points down, so Up is -y. The
    // direction is normalized so pushing diagonally is not stronger than
    // pushing straight.
    glm::vec2 direction{0.0f};
    if (input.isDown(Key::Left))
        direction.x -= 1.0f;
    if (input.isDown(Key::Right))
        direction.x += 1.0f;
    if (input.isDown(Key::Up))
        direction.y -= 1.0f;
    if (input.isDown(Key::Down))
        direction.y += 1.0f;
    // A force, not a position change: Box2D turns it into acceleration
    // (force = mass x acceleration), and Mario still collides, falls
    // and tumbles. It is applied before every physics step (see
    // Physics::update), because Box2D clears forces after each step.
    glm::vec2 force{0.0f};
    if (direction != glm::vec2(0.0f))
        force = glm::normalize(direction) * MARIO_PUSH * b2Body_GetMass(marioBody_);

    // Physics runs in fixed steps, then the entities follow their bodies.
    physics_.update(deltaSeconds, [&]
                    {
                        if (force != glm::vec2(0.0f))
                            b2Body_ApplyForceToCenter(marioBody_, b2Vec2{force.x, force.y}, true);
                    });
    syncPhysics();

    // Turn the right platform around once it passes an end of its track.
    // Checking the direction too keeps it from flipping back and forth
    // while it is still past the end.
    b2Vec2 platform = b2Body_GetPosition(rightPlatformBody_);
    b2Vec2 platformVelocity = b2Body_GetLinearVelocity(rightPlatformBody_);
    if (platform.x <= RIGHT_PLATFORM_MIN_X && platformVelocity.x < 0.0f)
        b2Body_SetLinearVelocity(rightPlatformBody_, b2Vec2{RIGHT_PLATFORM_SPEED, 0.0f});
    else if (platform.x >= RIGHT_PLATFORM_MAX_X && platformVelocity.x > 0.0f)
        b2Body_SetLinearVelocity(rightPlatformBody_, b2Vec2{-RIGHT_PLATFORM_SPEED, 0.0f});
    Physics::readTransform(marioBody_, mario_);
    if (glm::any(glm::greaterThan(glm::abs(mario_.position), MARIO_BOUNDS)))
        resetMario();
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
            QuadDraw{entity->transform.matrix(), entity->texture, entity->filter, entity->color, entity->fit});

    // Mario, where his body is, in front of the boxes. His scale already
    // has the picture's proportions, so Stretch shows the whole picture
    // undistorted, lined up with the outline his body was built from.
    frame.quads.push_back(
        QuadDraw{mario_.matrix(), MARIO_TEXTURE, TextureFilter::Linear, MARIO_COLOR, TextureFit::Stretch});

    // Text in window pixels: it stays put when the camera moves.
    TextDraw title{"Vulkan Study", {24.0f, 20.0f}, 48.0f};
    title.outlineWidth = 3.0f; // pixels, like size
    title.outlineColor = {0.05f, 0.1f, 0.35f, 1.0f};
    frame.texts.push_back(title);
    frame.texts.push_back(TextDraw{"Arrow keys push Mario. Space drops a box. Esc quits.",
                                   {24.0f, 76.0f}, 24.0f, {0.75f, 0.8f, 0.9f, 1.0f}});
    // Right-aligned: the lines end 24 pixels from the window's right edge.
    frame.texts.push_back(TextDraw{fpsText_, {windowSize.x - 24.0f, 20.0f}, 24.0f, {1.0f, 0.85f, 0.3f, 1.0f},
                                   TextAlign::Right});
    TextDraw boxes{"Boxes: " + std::to_string(boxCount_), {windowSize.x - 24.0f, 52.0f}, 32.0f,
                   {1.0f, 0.55f, 0.2f, 1.0f}, TextAlign::Right};
    boxes.outlineWidth = 2.0f;
    boxes.outlineColor = {0.2f, 0.05f, 0.0f, 1.0f};
    frame.texts.push_back(boxes);
    return frame;
}
