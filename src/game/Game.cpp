// Game holds the game world and its rules. It knows nothing about Vulkan;
// buildFrame() describes the world as plain data for the renderer.
//
// The game, Gem Rush: push Mario from gem to gem before the clock runs out.
// Each gem adds time, so a good run keeps going; the score is how many
// gems he got. Boxes rain down, faster as the score grows and often aimed
// at Mario, and fade away after a while. A trampoline throws him up to the
// high gems, and the two platforms move. Falling out of the world costs
// time. R starts a new round.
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
// The ground's thickness, in meters. It lies along the bottom edge of the
// view (y = 8), so its top is at GROUND_TOP.
constexpr float GROUND_THICKNESS = 0.4f;
constexpr float GROUND_TOP = 8.0f - GROUND_THICKNESS;
// Boxes below this line fell off the world and are removed.
constexpr float FALL_LIMIT_Y = 20.0f;
constexpr glm::vec4 GROUND_COLOR{0.30f, 0.34f, 0.45f, 1.0f};

// The player: Mario's picture on a physics body. Width and height follow
// the picture's proportions (250 x 329 pixels), so it can be drawn with
// TextureFit::Stretch without squashing the picture, and the drawn
// rectangle is exactly the one the body's corners are measured in.
constexpr glm::vec2 MARIO_START{-5.0f, -2.5f};
constexpr glm::vec2 MARIO_SIZE{2.3f, 3.0f};
// The arrow keys accelerate him by this much, in meters per second
// squared. Gravity is 9.81, so holding Up climbs at about 15 net.
constexpr float MARIO_PUSH = 25.0f;
// Damping slowly takes away speed and spin, like air resistance, so the
// player does not drift forever after a push.
constexpr float MARIO_LINEAR_DAMPING = 0.8f;
constexpr float MARIO_ANGULAR_DAMPING = 1.0f;
// Leaving this area puts him back at the start and costs FALL_PENALTY.
constexpr glm::vec2 MARIO_BOUNDS{16.0f, 12.0f};
// White leaves the picture's colors unchanged.
constexpr glm::vec4 MARIO_COLOR{1.0f};
const std::string MARIO_TEXTURE = "textures/Mario_by_Shigehisa_Nakaue.png";

// A launch pad on the ground, in the middle. Whenever Mario touches it, he
// shoots up at TRAMPOLINE_LAUNCH_SPEED meters per second, however softly he
// landed: enough to reach the top of the gem area (about 12 meters up,
// with his damping slowing him on the way).
constexpr glm::vec2 TRAMPOLINE_SIZE{4.0f, 0.3f};
constexpr float TRAMPOLINE_LAUNCH_SPEED = 22.0f;
// Boxes just bounce. Restitution is how much speed a bounce keeps: 1 keeps
// all of it, so a box flies back up as fast as it came down. Box2D uses
// the larger restitution of the two bodies that touch.
constexpr float TRAMPOLINE_RESTITUTION = 1.0f;
constexpr glm::vec4 TRAMPOLINE_COLOR{0.25f, 0.85f, 0.45f, 1.0f};
// After a launch the pad lights up, fading back over this many seconds.
constexpr float TRAMPOLINE_FLASH_SECONDS = 0.3f;

// The left platform spins around its center at this speed, in radians per
// second: a full turn takes about 10 seconds. Positive is clockwise on
// screen, because y points down.
constexpr float LEFT_PLATFORM_SPIN = 0.6f;
// The right platform slides between these x positions, in meters, at this
// speed in meters per second, turning back at each end.
constexpr float RIGHT_PLATFORM_MIN_X = 3.0f;
constexpr float RIGHT_PLATFORM_MAX_X = 10.0f;
constexpr float RIGHT_PLATFORM_SPEED = 2.0f;
// The lift, a level platform near the right edge, moves up and down
// between these heights at this speed. Its highest point stays below the
// sliding platform, so the two never overlap.
constexpr float LIFT_X = 12.0f;
constexpr glm::vec2 LIFT_SIZE{3.5f, 0.4f};
constexpr float LIFT_TOP_Y = 1.5f;
constexpr float LIFT_BOTTOM_Y = 5.5f;
constexpr float LIFT_SPEED = 1.5f;

// Boxes drop every DROP_INTERVAL_START seconds at first; each gem takes
// DROP_INTERVAL_PER_GEM off, down to DROP_INTERVAL_MIN. So the better the
// run, the harder it gets.
constexpr float DROP_INTERVAL_START = 1.4f;
constexpr float DROP_INTERVAL_PER_GEM = 0.07f;
constexpr float DROP_INTERVAL_MIN = 0.4f;
// This share of the boxes drops within AIM_SPREAD meters of Mario's x,
// so standing still is not safe.
constexpr float AIMED_DROP_CHANCE = 0.5f;
constexpr float AIM_SPREAD = 2.5f;
// Each box lives this long, fading out over its last BOX_FADE_SECONDS, so
// the arena never fills up. MAX_BOXES caps how many exist at once.
constexpr float BOX_LIFETIME = 8.0f;
constexpr float BOX_FADE_SECONDS = 1.0f;
constexpr int MAX_BOXES = 30;
// Every dropped box shows this picture, untinted.
const std::string BOX_TEXTURE = "textures/krita.jfif";
constexpr glm::vec4 BOX_COLOR{1.0f};

// The clock. A round starts with START_SECONDS; each gem adds GEM_BONUS,
// up to MAX_SECONDS, so time cannot be saved up for long.
constexpr float START_SECONDS = 20.0f;
constexpr float GEM_BONUS_SECONDS = 4.0f;
constexpr float MAX_SECONDS = 30.0f;
constexpr float FALL_PENALTY_SECONDS = 5.0f;
// How long the "+4 s" and "-5 s" notes stay on screen.
constexpr float FLASH_SECONDS = 1.2f;

// Mario collects a gem when his center comes this close to it, in meters.
// About half his width: the gem counts as touched when it overlaps him.
constexpr float GEM_PICKUP_RADIUS = 1.4f;
// Gems appear inside this area, and at least this far from Mario, so the
// next one is never collected the moment it appears.
constexpr glm::vec2 GEM_AREA_MIN{-12.0f, -6.0f};
constexpr glm::vec2 GEM_AREA_MAX{12.0f, 5.5f};
constexpr float GEM_MIN_DISTANCE = 6.0f;
// A gem is a diamond (a turned square) with a lighter one inside.
constexpr float GEM_SIZE = 0.9f;
constexpr glm::vec4 GEM_COLOR{1.0f, 0.78f, 0.15f, 1.0f};
constexpr glm::vec4 GEM_SHINE_COLOR{1.0f, 0.97f, 0.7f, 1.0f};

constexpr glm::vec4 TEXT_OUTLINE{0.05f, 0.05f, 0.15f, 1.0f};
constexpr glm::vec4 GOOD_COLOR{0.4f, 1.0f, 0.5f, 1.0f};
constexpr glm::vec4 BAD_COLOR{1.0f, 0.4f, 0.35f, 1.0f};

// Keeps a kinematic body going back and forth along one axis (0 for x, 1
// for y) between min and max: once it passes an end, it is sent back the
// other way at speed. Checking the direction too keeps it from flipping
// back and forth while it is still past the end.
void reverseAtEnds(b2BodyId body, int axis, float min, float max, float speed)
{
    b2Vec2 p = b2Body_GetPosition(body);
    b2Vec2 v = b2Body_GetLinearVelocity(body);
    float position = axis == 0 ? p.x : p.y;
    float velocity = axis == 0 ? v.x : v.y;
    float newVelocity = velocity;
    if (position <= min && velocity < 0.0f)
        newVelocity = speed;
    else if (position >= max && velocity > 0.0f)
        newVelocity = -speed;
    if (newVelocity != velocity)
        b2Body_SetLinearVelocity(body, axis == 0 ? b2Vec2{newVelocity, 0.0f} : b2Vec2{0.0f, newVelocity});
}
} // namespace

Game::Game()
{
    camera_.zoom = CAMERA_ZOOM;
    startRound();
}

void Game::startRound()
{
    // Remove the last round's bodies. In the first round there are none:
    // b2Body_IsValid is false for b2_nullBodyId.
    for (const Entity &entity : scene_.entities)
        if (b2Body_IsValid(entity.body))
            physics_.removeBody(entity.body);
    scene_.entities.clear();
    if (b2Body_IsValid(marioBody_))
        physics_.removeBody(marioBody_);
    boxCount_ = 0;
    dropSeconds_ = 0.0f;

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

    addBox("ground", Transform{{0.0f, GROUND_TOP + GROUND_THICKNESS * 0.5f}, 0.0f, {30.0f, GROUND_THICKNESS}},
           BodyType::Static, GROUND_COLOR);
    // The trampoline sits on the ground. It is a separate static body, so it
    // can have its own restitution.
    Entity &trampoline =
        addBox("trampoline", Transform{{0.0f, GROUND_TOP - TRAMPOLINE_SIZE.y * 0.5f}, 0.0f, TRAMPOLINE_SIZE},
               BodyType::Static, TRAMPOLINE_COLOR, "", TRAMPOLINE_RESTITUTION);
    trampolineBody_ = trampoline.body;
    trampolineFlashSeconds_ = 0.0f;
    // Three kinematic platforms: Box2D moves them at the velocity they are
    // given, and they carry and push whatever touches them. Positive
    // rotation turns clockwise on screen, because y points down.
    Entity &left = addBox("left platform", Transform{{-9.0f, 1.5f}, 0.3f, {7.0f, 0.4f}}, BodyType::Kinematic,
                          GROUND_COLOR);
    b2Body_SetAngularVelocity(left.body, LEFT_PLATFORM_SPIN);
    Entity &right = addBox("right platform", Transform{{9.0f, -1.0f}, -0.3f, {7.0f, 0.4f}}, BodyType::Kinematic,
                           GROUND_COLOR);
    rightPlatformBody_ = right.body;
    b2Body_SetLinearVelocity(rightPlatformBody_, b2Vec2{-RIGHT_PLATFORM_SPEED, 0.0f});
    // The lift starts at the bottom, going up (y points down, so up is -y).
    Entity &lift =
        addBox("lift", Transform{{LIFT_X, LIFT_BOTTOM_Y}, 0.0f, LIFT_SIZE}, BodyType::Kinematic, GROUND_COLOR);
    liftBody_ = lift.body;
    b2Body_SetLinearVelocity(liftBody_, b2Vec2{0.0f, -LIFT_SPEED});

    state_ = RoundState::Playing;
    score_ = 0;
    newBest_ = false;
    secondsLeft_ = START_SECONDS;
    bonusFlashSeconds_ = 0.0f;
    penaltyFlashSeconds_ = 0.0f;
    placeGem();
}

void Game::placeGem()
{
    std::uniform_real_distribution<float> x(GEM_AREA_MIN.x, GEM_AREA_MAX.x);
    std::uniform_real_distribution<float> y(GEM_AREA_MIN.y, GEM_AREA_MAX.y);
    // Try a few random spots; the area is much larger than the forbidden
    // circle, so one of the first tries almost always works.
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        gem_ = {x(random_), y(random_)};
        if (glm::distance(gem_, mario_.position) >= GEM_MIN_DISTANCE)
            return;
    }
}

Entity &Game::addBox(const std::string &name, const Transform &transform, BodyType type, glm::vec4 color,
                     const std::string &texture, float restitution)
{
    Entity entity{name, transform, texture};
    entity.color = color;
    entity.fit = TextureFit::Crop;
    entity.body = physics_.addBox(transform, type, 0.6f, restitution);
    scene_.entities.push_back(entity);
    if (type == BodyType::Dynamic)
        ++boxCount_;
    return scene_.entities.back();
}

void Game::dropBox()
{
    std::uniform_real_distribution<float> chance(0.0f, 1.0f);
    std::uniform_real_distribution<float> anywhere(-12.0f, 12.0f);
    std::uniform_real_distribution<float> nearMario(-AIM_SPREAD, AIM_SPREAD);
    std::uniform_real_distribution<float> size(0.6f, 1.4f);
    std::uniform_real_distribution<float> angle(0.0f, glm::pi<float>());

    float x = chance(random_) < AIMED_DROP_CHANCE ? std::clamp(mario_.position.x + nearMario(random_), -13.0f, 13.0f)
                                                  : anywhere(random_);
    float side = size(random_);
    // Just above the top of the view, y = -8.
    Entity &box = addBox("box", Transform{{x, -9.0f}, angle(random_), {side, side}}, BodyType::Dynamic, BOX_COLOR,
                         BOX_TEXTURE);
    box.lifetime = BOX_LIFETIME;
}

void Game::resetMario()
{
    b2Body_SetTransform(marioBody_, b2Vec2{MARIO_START.x, MARIO_START.y}, b2MakeRot(0.0f));
    b2Body_SetLinearVelocity(marioBody_, b2Vec2{0.0f, 0.0f});
    b2Body_SetAngularVelocity(marioBody_, 0.0f);
    Physics::readTransform(marioBody_, mario_);
}

void Game::syncPhysics(float deltaSeconds)
{
    for (Entity &entity : scene_.entities)
    {
        if (b2Body_IsValid(entity.body) && b2Body_GetType(entity.body) != b2_staticBody)
            Physics::readTransform(entity.body, entity.transform);
        // Count down, and fade out over the last second: the sprite shader
        // multiplies the picture by color, alpha included.
        if (entity.lifetime >= 0.0f)
        {
            entity.lifetime = std::max(entity.lifetime - deltaSeconds, 0.0f);
            entity.color.a = std::min(entity.lifetime / BOX_FADE_SECONDS, 1.0f);
        }
    }

    // Remove what expired or fell off the edge, so the world does not keep
    // simulating boxes nobody can see.
    std::erase_if(scene_.entities, [&](const Entity &entity)
                  {
                      bool expired = entity.lifetime == 0.0f;
                      bool fell = entity.transform.position.y > FALL_LIMIT_Y;
                      if (!b2Body_IsValid(entity.body) || !(expired || fell))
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

    animationSeconds_ += deltaSeconds;
    bonusFlashSeconds_ = std::max(bonusFlashSeconds_ - deltaSeconds, 0.0f);
    penaltyFlashSeconds_ = std::max(penaltyFlashSeconds_ - deltaSeconds, 0.0f);

    // React to the moment R goes down, not to every frame it is held.
    bool restartDown = input.isDown(Key::R);
    if (restartDown && !restartWasDown_)
        startRound();
    restartWasDown_ = restartDown;

    // Drop boxes on a timer that speeds up with the score. Subtracting the
    // interval, instead of resetting to zero, keeps the rhythm steady when
    // frames take uneven time; the min() stops a long pause (dragging the
    // window) from saving up a burst of boxes.
    float dropInterval =
        std::max(DROP_INTERVAL_START - DROP_INTERVAL_PER_GEM * static_cast<float>(score_), DROP_INTERVAL_MIN);
    dropSeconds_ = std::min(dropSeconds_ + deltaSeconds, dropInterval);
    if (dropSeconds_ >= dropInterval)
    {
        dropSeconds_ -= dropInterval;
        if (boxCount_ < MAX_BOXES)
            dropBox();
    }

    // Arrow keys push Mario, only while the round is on. y points down, so
    // Up is -y. The direction is normalized so pushing diagonally is not
    // stronger than pushing straight.
    glm::vec2 direction{0.0f};
    if (state_ == RoundState::Playing)
    {
        if (input.isDown(Key::Left))
            direction.x -= 1.0f;
        if (input.isDown(Key::Right))
            direction.x += 1.0f;
        if (input.isDown(Key::Up))
            direction.y -= 1.0f;
        if (input.isDown(Key::Down))
            direction.y += 1.0f;
    }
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
    syncPhysics(deltaSeconds);

    // Turn the sliding platform and the lift around at the ends of their
    // tracks.
    reverseAtEnds(rightPlatformBody_, 0, RIGHT_PLATFORM_MIN_X, RIGHT_PLATFORM_MAX_X, RIGHT_PLATFORM_SPEED);
    reverseAtEnds(liftBody_, 1, LIFT_TOP_Y, LIFT_BOTTOM_Y, LIFT_SPEED);

    // The launch pad: touching it sets Mario's upward speed. Only when he
    // is not already shooting up, so he is launched once per landing, not
    // again on every frame while he is still leaving the pad. y points
    // down, so up is a negative velocity.
    if (Physics::touching(marioBody_, trampolineBody_))
    {
        b2Vec2 velocity = b2Body_GetLinearVelocity(marioBody_);
        if (velocity.y > -TRAMPOLINE_LAUNCH_SPEED * 0.5f)
        {
            velocity.y = -TRAMPOLINE_LAUNCH_SPEED;
            b2Body_SetLinearVelocity(marioBody_, velocity);
            trampolineFlashSeconds_ = TRAMPOLINE_FLASH_SECONDS;
        }
    }
    // The pad glows white right after a launch and fades back to green.
    trampolineFlashSeconds_ = std::max(trampolineFlashSeconds_ - deltaSeconds, 0.0f);
    if (Entity *pad = scene_.find("trampoline"))
        pad->color = glm::mix(TRAMPOLINE_COLOR, glm::vec4{1.0f}, trampolineFlashSeconds_ / TRAMPOLINE_FLASH_SECONDS);

    Physics::readTransform(marioBody_, mario_);
    if (glm::any(glm::greaterThan(glm::abs(mario_.position), MARIO_BOUNDS)))
    {
        resetMario();
        if (state_ == RoundState::Playing)
        {
            secondsLeft_ -= FALL_PENALTY_SECONDS;
            penaltyFlashSeconds_ = FLASH_SECONDS;
        }
    }

    if (state_ != RoundState::Playing)
        return;

    // Touching the gem collects it: a point, more time, and the next gem
    // appears elsewhere.
    if (glm::distance(mario_.position, gem_) < GEM_PICKUP_RADIUS)
    {
        ++score_;
        secondsLeft_ = std::min(secondsLeft_ + GEM_BONUS_SECONDS, MAX_SECONDS);
        bonusFlashSeconds_ = FLASH_SECONDS;
        placeGem();
    }

    secondsLeft_ -= deltaSeconds;
    if (secondsLeft_ <= 0.0f)
    {
        secondsLeft_ = 0.0f;
        state_ = RoundState::Over;
        newBest_ = score_ > bestScore_;
        bestScore_ = std::max(bestScore_, score_);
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
        frame.quads.push_back(
            QuadDraw{entity->transform.matrix(), entity->texture, entity->filter, entity->color, entity->fit});

    // The gem, while the round is on: a gold diamond with a light one
    // inside. It turns slowly and pulses, so it catches the eye among the
    // boxes. An empty texture draws a solid color.
    if (state_ == RoundState::Playing)
    {
        float pulse = 1.0f + 0.12f * std::sin(animationSeconds_ * 6.0f);
        float turn = glm::quarter_pi<float>() + 0.4f * std::sin(animationSeconds_ * 1.5f);
        Transform outer{gem_, turn, glm::vec2(GEM_SIZE * pulse)};
        Transform inner{gem_, turn, glm::vec2(GEM_SIZE * pulse * 0.45f)};
        frame.quads.push_back(QuadDraw{outer.matrix(), "", TextureFilter::Linear, GEM_COLOR});
        frame.quads.push_back(QuadDraw{inner.matrix(), "", TextureFilter::Linear, GEM_SHINE_COLOR});
    }

    // Mario, where his body is, in front of the boxes. His scale already
    // has the picture's proportions, so Stretch shows the whole picture
    // undistorted, lined up with the outline his body was built from.
    frame.quads.push_back(
        QuadDraw{mario_.matrix(), MARIO_TEXTURE, TextureFilter::Linear, MARIO_COLOR, TextureFit::Stretch});

    // Text in window pixels: it stays put when the camera moves. outline
    // gives a text a dark edge, so it reads on top of the boxes.
    auto outlined = [](TextDraw text, float width)
    {
        text.outlineWidth = width; // pixels, like size
        text.outlineColor = TEXT_OUTLINE;
        return text;
    };
    TextDraw title{"Gem Rush", {24.0f, 20.0f}, 48.0f};
    title.outlineWidth = 3.0f;
    title.outlineColor = {0.05f, 0.1f, 0.35f, 1.0f};
    frame.texts.push_back(title);
    frame.texts.push_back(TextDraw{"Each gem adds 4 s. The green pad launches you up. Arrows move, R restarts, F11 full screen, Esc quits.",
                                   {24.0f, 76.0f}, 24.0f, {0.75f, 0.8f, 0.9f, 1.0f}});

    // Right-aligned: the lines end 24 pixels from the window's right edge.
    const float right = windowSize.x - 24.0f;
    frame.texts.push_back(TextDraw{fpsText_, {right, 20.0f}, 20.0f, {0.6f, 0.65f, 0.75f, 1.0f}, TextAlign::Right});
    frame.texts.push_back(outlined(
        TextDraw{"Gems: " + std::to_string(score_), {right, 44.0f}, 36.0f, GEM_COLOR, TextAlign::Right}, 2.0f));

    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), "Time: %.1f", secondsLeft_);
    // The clock turns red when time is nearly gone.
    glm::vec4 timeColor = secondsLeft_ <= 7.0f ? BAD_COLOR : glm::vec4{1.0f};
    frame.texts.push_back(outlined(TextDraw{buffer, {right, 88.0f}, 36.0f, timeColor, TextAlign::Right}, 2.0f));
    frame.texts.push_back(TextDraw{"Best: " + std::to_string(bestScore_), {right, 132.0f}, 24.0f,
                                   {0.75f, 0.8f, 0.9f, 1.0f}, TextAlign::Right});
    if (bonusFlashSeconds_ > 0.0f)
        frame.texts.push_back(
            outlined(TextDraw{"+4 s", {right, 164.0f}, 30.0f, GOOD_COLOR, TextAlign::Right}, 2.0f));
    else if (penaltyFlashSeconds_ > 0.0f)
        frame.texts.push_back(
            outlined(TextDraw{"-5 s", {right, 164.0f}, 30.0f, BAD_COLOR, TextAlign::Right}, 2.0f));

    // The end of a round: the score in the middle of the window.
    if (state_ == RoundState::Over)
    {
        glm::vec2 middle = windowSize * 0.5f;
        std::snprintf(buffer, sizeof(buffer), "Time's up! %d gem%s", score_, score_ == 1 ? "" : "s");
        frame.texts.push_back(
            outlined(TextDraw{buffer, {middle.x, middle.y - 90.0f}, 72.0f, GEM_COLOR, TextAlign::Center}, 4.0f));
        std::string best = newBest_ ? "New best!" : "Best: " + std::to_string(bestScore_);
        frame.texts.push_back(outlined(TextDraw{best, {middle.x, middle.y}, 40.0f,
                                                newBest_ ? GOOD_COLOR : glm::vec4{1.0f}, TextAlign::Center},
                                       3.0f));
        frame.texts.push_back(outlined(
            TextDraw{"Press R to play again", {middle.x, middle.y + 56.0f}, 32.0f, glm::vec4{1.0f}, TextAlign::Center},
            2.0f));
    }
    return frame;
}
