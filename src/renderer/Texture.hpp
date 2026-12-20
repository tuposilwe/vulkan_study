#pragma once

#include "renderer/VulkanCommon.hpp"

#include <filesystem>

class VulkanContext;

// A 2D image loaded from a file, ready for sampling in a fragment shader.
class Texture
{
public:
    // Loads and decodes an image file.
    Texture(const VulkanContext &context, const std::filesystem::path &path);
    // Uploads RGBA pixels already in memory, four bytes per pixel.
    Texture(const VulkanContext &context, const void *rgbaPixels, uint32_t width, uint32_t height);
    ~Texture();

    Texture(const Texture &) = delete;
    Texture &operator=(const Texture &) = delete;

    vk::Image image() const { return image_; }
    vk::ImageView imageView() const { return imageView_; }
    vk::Sampler sampler() const { return sampler_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

private:
    void upload(const void *rgbaPixels);

    const VulkanContext &context_;
    vk::Image image_{};
    VmaAllocation allocation_{};
    vk::ImageView imageView_{};
    vk::Sampler sampler_{};
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};
