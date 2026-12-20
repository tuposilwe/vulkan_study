// Texture turns an image file into a GPU image a shader can sample, with a
// full mipmap chain. docs/architecture.md section 7 and
// docs/renderer-guide.md section 7 show the upload steps as diagrams.
#include "renderer/Texture.hpp"

#include "renderer/VulkanContext.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>

namespace
{
// One layout change for a range of mip levels. The queue family indices
// stay "ignored" unless the barrier hands the image to another family.
void mipBarrier(vk::CommandBuffer cmd, vk::Image image, uint32_t baseMip, uint32_t mipCount,
                vk::ImageLayout oldLayout, vk::ImageLayout newLayout,
                vk::PipelineStageFlags2 srcStage, vk::AccessFlags2 srcAccess,
                vk::PipelineStageFlags2 dstStage, vk::AccessFlags2 dstAccess,
                uint32_t fromFamily = VK_QUEUE_FAMILY_IGNORED, uint32_t toFamily = VK_QUEUE_FAMILY_IGNORED)
{
    vk::ImageMemoryBarrier2 barrier{};
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = fromFamily;
    barrier.dstQueueFamilyIndex = toFamily;
    barrier.image = image;
    barrier.subresourceRange = vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, baseMip, mipCount, 0, 1};
    cmd.pipelineBarrier2(vk::DependencyInfo{{}, {}, {}, barrier});
}
} // namespace

Texture::Texture(const VulkanContext &context, const void *pixels, uint32_t width, uint32_t height,
                 TextureFormat format)
    : context_(context), width_(width), height_(height)
{
    if (format == TextureFormat::LinearR8)
    {
        format_ = vk::Format::eR8Unorm;
        create(pixels, 1);
    }
    else
    {
        format_ = vk::Format::eR8G8B8A8Srgb;
        create(pixels, 4);
    }
}

void Texture::create(const void *pixels, uint32_t bytesPerPixel)
{
    // Copy the pixels into a CPU-visible staging buffer. The GPU copies them
    // into the image later, when recordUpload's commands run.
    vk::DeviceSize imageSize = static_cast<vk::DeviceSize>(width_) * height_ * bytesPerPixel;
    staging_ = Buffer(context_.allocator(), imageSize, vk::BufferUsageFlagBits::eTransferSrc, true);
    staging_.write(pixels, imageSize);

    // Mipmaps are smaller copies of the image, each half the size of the one
    // before, down to 1x1. A 512x256 image has 10 levels. When a sprite is
    // drawn small, the GPU reads a level close to the on-screen size instead
    // of skipping over most pixels of the full image, which would shimmer.
    // Each level is made by a filtered blit from the one above, so the
    // format must support linear blits; without that, use one level.
    vk::FormatProperties formatProperties = context_.physicalDevice().getFormatProperties(format_);
    const vk::FormatFeatureFlags blitFeatures = vk::FormatFeatureFlagBits::eBlitSrc |
                                                vk::FormatFeatureFlagBits::eBlitDst |
                                                vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
    if ((formatProperties.optimalTilingFeatures & blitFeatures) == blitFeatures)
        mipLevels_ = std::bit_width(std::max(width_, height_));

    // This GPU image receives the staging copy, is the source and target of
    // the mip blits, and is finally sampled by the fragment shader.
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = static_cast<VkFormat>(format_);
    imageInfo.extent = VkExtent3D{width_, height_, 1};
    imageInfo.mipLevels = mipLevels_;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage rawImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context_.allocator(), &imageInfo, &allocationInfo,
                       &rawImage, &allocation_, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create texture image");
    image_ = vk::Image(rawImage);

    // The view covers every mip level, so the sampler can pick any of them.
    // There is no sampler here: how a texture is filtered is chosen per
    // sprite, from a few samplers the Renderer shares between all textures.
    imageView_ = context_.device().createImageView(vk::ImageViewCreateInfo{
        {}, image_, vk::ImageViewType::e2D, format_, {},
        vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, mipLevels_, 0, 1}});
}

void Texture::recordUpload(vk::CommandBuffer cmd)
{
    recordCopy(cmd);
    recordMipmaps(cmd);
}

void Texture::recordRelease(vk::CommandBuffer cmd, uint32_t fromFamily, uint32_t toFamily)
{
    // The release half: make the copy's writes available and give up the
    // image. The layout stays the same, so nothing is transitioned. The
    // destination stage and access are ignored for a release.
    mipBarrier(cmd, image_, 0, mipLevels_, vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eTransferDstOptimal,
               vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferWrite,
               vk::PipelineStageFlagBits2::eNone, {}, fromFamily, toFamily);
}

void Texture::recordAcquire(vk::CommandBuffer cmd, uint32_t fromFamily, uint32_t toFamily)
{
    // The acquire half: the same families and layouts as the release. The
    // semaphore the submit waits on already covers the copy's writes, so
    // only the destination side matters here: the blits that follow.
    mipBarrier(cmd, image_, 0, mipLevels_, vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eTransferDstOptimal,
               vk::PipelineStageFlagBits2::eTransfer, {},
               vk::PipelineStageFlagBits2::eTransfer, vk::AccessFlagBits2::eTransferRead | vk::AccessFlagBits2::eTransferWrite,
               fromFamily, toFamily);
}

void Texture::recordCopy(vk::CommandBuffer cmd)
{
    using Stage = vk::PipelineStageFlagBits2;
    using Access = vk::AccessFlagBits2;
    using Layout = vk::ImageLayout;

    // Every level starts out ready to be written by transfers.
    mipBarrier(cmd, image_, 0, mipLevels_, Layout::eUndefined, Layout::eTransferDstOptimal,
               Stage::eNone, {}, Stage::eTransfer, Access::eTransferWrite);

    // Copy the staging pixels into level 0, the full-size image.
    cmd.copyBufferToImage(
        staging_.handle(), image_, Layout::eTransferDstOptimal,
        vk::BufferImageCopy{
            0, 0, 0,
            vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1},
            vk::Offset3D{0, 0, 0},
            vk::Extent3D{width_, height_, 1}});
}

void Texture::recordMipmaps(vk::CommandBuffer cmd)
{
    using Stage = vk::PipelineStageFlagBits2;
    using Access = vk::AccessFlagBits2;
    using Layout = vk::ImageLayout;

    // Build each level from the one above it. Level i-1 is written first
    // (by the copy or the previous blit), then read by this blit, so a
    // barrier between them turns the write into a readable source.
    int32_t mipWidth = static_cast<int32_t>(width_);
    int32_t mipHeight = static_cast<int32_t>(height_);
    for (uint32_t level = 1; level < mipLevels_; ++level)
    {
        mipBarrier(cmd, image_, level - 1, 1, Layout::eTransferDstOptimal, Layout::eTransferSrcOptimal,
                   Stage::eTransfer, Access::eTransferWrite, Stage::eTransfer, Access::eTransferRead);

        int32_t nextWidth = std::max(mipWidth / 2, 1);
        int32_t nextHeight = std::max(mipHeight / 2, 1);
        vk::ImageBlit blit{
            vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, level - 1, 0, 1},
            {vk::Offset3D{0, 0, 0}, vk::Offset3D{mipWidth, mipHeight, 1}},
            vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, level, 0, 1},
            {vk::Offset3D{0, 0, 0}, vk::Offset3D{nextWidth, nextHeight, 1}}};
        // Linear filtering averages neighbouring pixels while shrinking.
        cmd.blitImage(image_, Layout::eTransferSrcOptimal, image_, Layout::eTransferDstOptimal,
                      blit, vk::Filter::eLinear);
        mipWidth = nextWidth;
        mipHeight = nextHeight;
    }

    // Levels 0 to n-2 were blit sources; the last level was only written.
    // Move all of them to shader-read layout for the fragment shader.
    if (mipLevels_ > 1)
        mipBarrier(cmd, image_, 0, mipLevels_ - 1, Layout::eTransferSrcOptimal, Layout::eShaderReadOnlyOptimal,
                   Stage::eTransfer, Access::eTransferRead, Stage::eFragmentShader, Access::eShaderSampledRead);
    mipBarrier(cmd, image_, mipLevels_ - 1, 1, Layout::eTransferDstOptimal, Layout::eShaderReadOnlyOptimal,
               Stage::eTransfer, Access::eTransferWrite, Stage::eFragmentShader, Access::eShaderSampledRead);
}

Texture::~Texture()
{
    if (imageView_)
        context_.device().destroyImageView(imageView_);
    if (image_)
        vmaDestroyImage(context_.allocator(), static_cast<VkImage>(image_), allocation_);
}
