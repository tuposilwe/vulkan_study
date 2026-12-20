#include "game/Silhouette.hpp"

// stb_image's code is compiled once in renderer/ThirdPartyImpl.cpp; this
// file only needs its declarations. It decodes pixels and never touches
// Vulkan, so using it from the game layer keeps the layers separate.
#include "stb_image.h"

#include <algorithm>
#include <limits>
#include <memory>

namespace
{
// Twice the signed area of the triangle a, b, c. Positive when a -> b -> c
// turns one way, negative the other way, zero when they are in a line.
float cross(glm::vec2 a, glm::vec2 b, glm::vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// The convex hull of a set of points, by Andrew's monotone chain: sort the
// points, then walk along them twice, building the lower and the upper half
// and dropping every point that would make the outline turn inwards.
std::vector<glm::vec2> convexHull(std::vector<glm::vec2> points)
{
    std::sort(points.begin(), points.end(), [](glm::vec2 a, glm::vec2 b)
              { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    points.erase(std::unique(points.begin(), points.end()), points.end());
    if (points.size() < 3)
        return {};

    std::vector<glm::vec2> hull(points.size() * 2);
    size_t count = 0;
    for (size_t i = 0; i < points.size(); ++i) // lower half
    {
        while (count >= 2 && cross(hull[count - 2], hull[count - 1], points[i]) <= 0.0f)
            --count;
        hull[count++] = points[i];
    }
    for (size_t i = points.size() - 1, lower = count + 1; i-- > 0;) // upper half
    {
        while (count >= lower && cross(hull[count - 2], hull[count - 1], points[i]) <= 0.0f)
            --count;
        hull[count++] = points[i];
    }
    hull.resize(count - 1); // the last point repeats the first
    return hull;
}

// Removes corners until at most maxCorners are left. Each time it drops the
// corner whose removal loses the least area: the one that sticks out least.
// The outline only shrinks, so it never covers empty space the picture
// did not.
void simplify(std::vector<glm::vec2> &hull, int maxCorners)
{
    while (hull.size() > static_cast<size_t>(maxCorners))
    {
        size_t best = 0;
        float smallest = std::numeric_limits<float>::max();
        for (size_t i = 0; i < hull.size(); ++i)
        {
            glm::vec2 previous = hull[(i + hull.size() - 1) % hull.size()];
            glm::vec2 next = hull[(i + 1) % hull.size()];
            float area = std::abs(cross(previous, hull[i], next));
            if (area < smallest)
            {
                smallest = area;
                best = i;
            }
        }
        hull.erase(hull.begin() + static_cast<std::ptrdiff_t>(best));
    }
}
} // namespace

std::vector<glm::vec2> Silhouette::convexOutline(const std::filesystem::path &imagePath, int maxCorners,
                                                 unsigned char alphaThreshold)
{
    int width = 0, height = 0, channels = 0;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load(imagePath.string().c_str(), &width, &height, &channels, STBI_rgb_alpha), stbi_image_free);
    if (!pixels || width <= 0 || height <= 0)
        return {};

    // The hull of a shape only depends on its outermost pixels, so each row
    // contributes just its leftmost and rightmost visible pixel. Their outer
    // corners go in, so the outline encloses whole pixels.
    const glm::vec2 size{static_cast<float>(width), static_cast<float>(height)};
    std::vector<glm::vec2> points;
    for (int y = 0; y < height; ++y)
    {
        int left = -1, right = -1;
        for (int x = 0; x < width; ++x)
        {
            unsigned char alpha = pixels.get()[(static_cast<size_t>(y) * width + x) * 4 + 3];
            if (alpha < alphaThreshold)
                continue;
            if (left < 0)
                left = x;
            right = x;
        }
        if (left < 0)
            continue;
        float top = static_cast<float>(y), bottom = static_cast<float>(y + 1);
        points.insert(points.end(), {{static_cast<float>(left), top},
                                     {static_cast<float>(left), bottom},
                                     {static_cast<float>(right + 1), top},
                                     {static_cast<float>(right + 1), bottom}});
    }

    std::vector<glm::vec2> hull = convexHull(std::move(points));
    simplify(hull, maxCorners);
    if (hull.size() < 3)
        return {};
    for (glm::vec2 &corner : hull)
        corner /= size; // pixels to texture coordinates
    return hull;
}
