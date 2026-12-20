#pragma once

#include "renderer/Buffer.hpp"
#include "renderer/VulkanCommon.hpp"


class VulkanContext;

// What a texture's pixels mean, which decides its GPU format.
enum class TextureFormat
{
    // Pictures: 4 bytes per pixel (red, green, blue, alpha). The colors are
    // sRGB, the way image files store them, and the GPU converts them to
    // linear values when the shader samples. Alpha is always linear.
    ColorSrgb,
    // Data, not color: 1 byte per pixel, read as is. Used for the font's
    // distance field, where an sRGB conversion would bend the distances.
    LinearR8,
};

// A 2D image loaded from a file, ready for sampling in a fragment shader.
// It holds only the image and its view; samplers are shared and live in
// the Renderer, so one texture can be drawn smooth or pixelated.
//
// Creating a Texture does not wait for the GPU. The constructor copies the
// pixels into a staging buffer, and recordUpload() later records the copy
// and mipmap generation into a frame's command buffer. The image must not
// be sampled before that command buffer runs.
class Texture
{
public:
    // Uses pixels already in memory: four bytes per pixel for ColorSrgb, one
    // for LinearR8. Files are decoded into RGBA pixels by TextureLoader.
    Texture(const VulkanContext &context, const void *pixels, uint32_t width, uint32_t height,
            TextureFormat format = TextureFormat::ColorSrgb);
    ~Texture();

    Texture(const Texture &) = delete;
    Texture &operator=(const Texture &) = delete;

    // Records the whole upload on one queue: recordCopy, then
    // recordMipmaps. Call once, outside a rendering scope. Afterwards the
    // image is in shader-read-only layout for every command recorded later.
    void recordUpload(vk::CommandBuffer cmd);

    // The two halves, for uploads split across queues. recordCopy needs only
    // a transfer queue: it copies the pixels into mip 0 and leaves every
    // level in transfer-destination layout. recordMipmaps needs a graphics
    // queue, because blits are graphics-queue work: it builds the smaller
    // levels and moves everything to shader-read-only layout.
    void recordCopy(vk::CommandBuffer cmd);
    void recordMipmaps(vk::CommandBuffer cmd);

    // Hand the image from one queue family to another between the halves.
    // An image created with exclusive sharing belongs to one family at a
    // time. The old family records the release and the new family records
    // the matching acquire, and a semaphore orders the two submissions.
    void recordRelease(vk::CommandBuffer cmd, uint32_t fromFamily, uint32_t toFamily);
    void recordAcquire(vk::CommandBuffer cmd, uint32_t fromFamily, uint32_t toFamily);
    // Hands over the staging buffer after recordUpload. The caller keeps it
    // alive until the GPU has run the upload, then lets it go.
    Buffer takeStagingBuffer() { return std::move(staging_); }

    vk::Image image() const { return image_; }
    vk::ImageView imageView() const { return imageView_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    uint32_t mipLevels() const { return mipLevels_; }

private:
    void create(const void *pixels, uint32_t bytesPerPixel);

    const VulkanContext &context_;
    vk::Image image_{};
    VmaAllocation allocation_{};
    vk::ImageView imageView_{};
    Buffer staging_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t mipLevels_ = 1;
    vk::Format format_ = vk::Format::eUndefined;
};
