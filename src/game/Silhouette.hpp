#pragma once

#include <glm/glm.hpp>

#include <filesystem>
#include <vector>

// Finds the outline of the visible part of an image, for collision shapes
// that match what is drawn instead of the whole rectangle of the picture.
//
// A picture with a transparent background, such as a character, fills only
// part of its rectangle. A collision shape the size of the rectangle makes
// the character seem to float: the invisible corners touch things first.
namespace Silhouette
{
// Returns the convex outline around the image's visible pixels, in texture
// coordinates: (0, 0) is the image's top-left corner, (1, 1) its bottom-right.
//
// - A pixel counts as visible when its alpha is at least alphaThreshold.
// - The outline is simplified to at most maxCorners corners by dropping the
//   corners that matter least. Physics engines limit this: Box2D polygons
//   have at most 8.
//
// Returns an empty list if the file cannot be read or has fewer than three
// visible pixels in a usable arrangement.
std::vector<glm::vec2> convexOutline(const std::filesystem::path &imagePath, int maxCorners,
                                     unsigned char alphaThreshold = 128);
} // namespace Silhouette
