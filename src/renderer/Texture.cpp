// Texture turns an image file into a GPU image a shader can sample.
// docs/architecture.md section 7 shows the upload steps as a diagram.
#include "renderer/Texture.hpp"

#include "renderer/Buffer.hpp"
#include "renderer/VulkanContext.hpp"

#include "stb_image.h"

#include <stdexcept>

Texture::Texture(const VulkanContext &context, const std::filesystem::path &path)
    : context_(context)
{
    // Decode the image file into CPU memory as four-channel RGBA pixels.
    int width = 0;
    int height = 0;
    int channels = 0;
    // STBI_rgb_alpha forces four channels even for images without alpha, so
    // every texture has the same RGBA8 layout on the GPU.
    stbi_uc *pixels = stbi_load(path.string().c_str(), &width, &height, &channels, STBI_rgb_alpha);
    if (!pixels)
        throw std::runtime_error("Failed to load texture: " + path.string());
    width_ = static_cast<uint32_t>(width);
    height_ = static_cast<uint32_t>(height);
    try
    {
        upload(pixels);
    }
    catch (...)
    {
        stbi_image_free(pixels);
        throw;
    }
    stbi_image_free(pixels);
}

Texture::Texture(const VulkanContext &context, const void *rgbaPixels, uint32_t width, uint32_t height)
    : context_(context), width_(width), height_(height)
{
    upload(rgbaPixels);
}

void Texture::upload(const void *rgbaPixels)
{
    // Copy the pixels into a temporary CPU-visible staging buffer.
    vk::DeviceSize imageSize = static_cast<vk::DeviceSize>(width_) * height_ * 4;
    Buffer staging(context_.allocator(), imageSize, vk::BufferUsageFlagBits::eTransferSrc, true);
    staging.write(rgbaPixels, imageSize);

    // This GPU image will receive the staging upload and later be sampled.
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = VK_FORMAT_R8G8B8A8_SRGB;
    imageInfo.extent = VkExtent3D{width_, height_, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage rawImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context_.allocator(), &imageInfo, &allocationInfo,
                       &rawImage, &allocation_, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create texture image");
    image_ = vk::Image(rawImage);

    const vk::ImageSubresourceRange colorRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
    context_.immediateSubmit([&](vk::CommandBuffer cmd)
                             {
        // Images must be in transfer-destination layout before copying into them.
        vk::ImageMemoryBarrier2 toTransfer{};
        toTransfer.srcStageMask = vk::PipelineStageFlagBits2::eTopOfPipe;
        toTransfer.dstStageMask = vk::PipelineStageFlagBits2::eTransfer;
        toTransfer.dstAccessMask = vk::AccessFlagBits2::eTransferWrite;
        toTransfer.oldLayout = vk::ImageLayout::eUndefined;
        toTransfer.newLayout = vk::ImageLayout::eTransferDstOptimal;
        toTransfer.image = image_;
        toTransfer.subresourceRange = colorRange;
        cmd.pipelineBarrier2(vk::DependencyInfo{{}, {}, {}, toTransfer});

        // Copy all pixels from the staging buffer into the GPU image.
        cmd.copyBufferToImage(
            staging.handle(), image_, vk::ImageLayout::eTransferDstOptimal,
            vk::BufferImageCopy{
                0, 0, 0,
                vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                vk::Offset3D{0, 0, 0},
                vk::Extent3D{width_, height_, 1}});

        // Make the uploaded image readable by the fragment shader.
        vk::ImageMemoryBarrier2 toShader{};
        toShader.srcStageMask = vk::PipelineStageFlagBits2::eTransfer;
        toShader.srcAccessMask = vk::AccessFlagBits2::eTransferWrite;
        toShader.dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader;
        toShader.dstAccessMask = vk::AccessFlagBits2::eShaderRead;
        toShader.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        toShader.newLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
        toShader.image = image_;
        toShader.subresourceRange = colorRange;
        cmd.pipelineBarrier2(vk::DependencyInfo{{}, {}, {}, toShader}); });

    // An image view describes which image data and format shaders use.
    imageView_ = context_.device().createImageView(vk::ImageViewCreateInfo{
        {}, image_, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Srgb, {}, colorRange});

    // The sampler controls filtering and UV behavior outside the 0..1 range.
    vk::SamplerCreateInfo samplerInfo{};
    samplerInfo.magFilter = vk::Filter::eLinear;
    samplerInfo.minFilter = vk::Filter::eLinear;
    samplerInfo.mipmapMode = vk::SamplerMipmapMode::eLinear;
    samplerInfo.addressModeU = vk::SamplerAddressMode::eRepeat;
    samplerInfo.addressModeV = vk::SamplerAddressMode::eRepeat;
    samplerInfo.addressModeW = vk::SamplerAddressMode::eRepeat;
    samplerInfo.maxLod = 1.0f;
    sampler_ = context_.device().createSampler(samplerInfo);
}

Texture::~Texture()
{
    if (sampler_)
        context_.device().destroySampler(sampler_);
    if (imageView_)
        context_.device().destroyImageView(imageView_);
    if (image_)
        vmaDestroyImage(context_.allocator(), static_cast<VkImage>(image_), allocation_);
}
