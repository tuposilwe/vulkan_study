#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// A simple 2D camera. Moving it pans the view and zoom scales everything.
// With the defaults it leaves coordinates unchanged, so the visible area is
// -1..1 on both axes.
class Camera
{
public:
    glm::vec2 position{0.0f, 0.0f};
    float zoom = 1.0f;

    glm::mat4 viewProjection() const
    {
        glm::mat4 m = glm::scale(glm::mat4(1.0f), glm::vec3(zoom, zoom, 1.0f));
        return glm::translate(m, glm::vec3(-position, 0.0f));
    }
};
