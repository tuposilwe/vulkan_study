#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// A simple 2D camera. Moving it pans the view and zoom scales everything.
//
// At zoom 1 the screen shows 2 world units from top to bottom (-1 to 1).
// The visible width follows the window's shape, so a 16:9 window shows
// about 3.56 units across. One world unit is therefore the same number of
// pixels horizontally and vertically, and squares stay square.
class Camera
{
public:
    glm::vec2 position{0.0f, 0.0f};
    float zoom = 1.0f;

    // aspectRatio is the window's width divided by its height.
    glm::mat4 viewProjection(float aspectRatio) const
    {
        // Half the visible area in world units. Vulkan's screen space runs
        // from -1 to 1 on both axes, so dividing by these maps the visible
        // area onto the screen.
        float halfHeight = 1.0f / zoom;
        float halfWidth = halfHeight * aspectRatio;

        glm::mat4 m = glm::scale(glm::mat4(1.0f), glm::vec3(1.0f / halfWidth, 1.0f / halfHeight, 1.0f));
        return glm::translate(m, glm::vec3(-position, 0.0f));
    }
};
