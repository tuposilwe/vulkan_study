#pragma once

#include "game/Physics.hpp"
#include "game/Transform.hpp"
#include "renderer/FrameData.hpp"

#include <string>
#include <vector>

// Anything that exists in the game world. Add fields here, such as velocity
// or health, as the game needs them.
struct Entity
{
    std::string name;
    Transform transform;
    // Image under the assets folder, such as "textures/krita.jfif".
    // Leave it empty to draw a plain white quad.
    std::string texture;
    // Linear for smooth images, Nearest for crisp pixel art.
    TextureFilter filter = TextureFilter::Linear;
    // How the image fills the quad. Physics bodies use Crop, so the drawn
    // quad is exactly the collision box.
    TextureFit fit = TextureFit::KeepAspect;
    // Draw order. Higher layers are drawn later, so they appear on top.
    // Entities on the same layer keep the order they have in the scene.
    int layer = 0;
    // Multiplies the texture's colors. Tints white quads any color.
    glm::vec4 color{1.0f};
    // The entity's Box2D body, or b2_nullBodyId if it is not simulated.
    // Dynamic bodies move the entity: Game copies their position and
    // rotation into transform after every physics update.
    b2BodyId body = b2_nullBodyId;
    // Seconds until the entity is removed from the world. Negative means it
    // stays until something else removes it.
    float lifetime = -1.0f;
};

// All entities in the current level.
struct Scene
{
    std::vector<Entity> entities;

    Entity *find(const std::string &name)
    {
        for (Entity &entity : entities)
            if (entity.name == name)
                return &entity;
        return nullptr;
    }

    const Entity *find(const std::string &name) const
    {
        for (const Entity &entity : entities)
            if (entity.name == name)
                return &entity;
        return nullptr;
    }
};
