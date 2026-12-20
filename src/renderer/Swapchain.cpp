// Swapchain owns the images shown on screen and everything sized to match
// them. docs/renderer-guide.md section 3 explains each piece.
#include "renderer/Swapchain.hpp"

#include "renderer/VulkanContext.hpp"

#include <array>
#include <stdexcept>

Swapchain::Swapchain(const VulkanContext &context) : context_(context)
{
    depthFormat_ = findDepthFormat();
    create(VK_NULL_HANDLE);
}

Swapchain::~Swapchain()
{
    destroyDepthResources();
    destroyImageViews();
    if (vkbSwapchain_.swapchain)
        vkb::destroy_swapchain(vkbSwapchain_);
}

// Builds a new swapchain for the current window size. The old swapchain is
// passed to the new one so the driver can reuse its resources, and is only
// destroyed after the new one exists.
void Swapchain::recreate()
{
    vkb::Swapchain oldSwapchain = vkbSwapchain_;
    destroyDepthResources();
    destroyImageViews();
    create(oldSwapchain.swapchain);
    vkb::destroy_swapchain(oldSwapchain);
}

void Swapchain::create(VkSwapchainKHR oldSwapchain)
{
    // vk-bootstrap picks a surface format, present mode, image count and
    // extent that the surface supports. The extent follows the window size.
    auto result = vkb::SwapchainBuilder{context_.vkbDevice()}
                      .set_old_swapchain(oldSwapchain)
                      .build();
    if (!result)
        throw std::runtime_error("Failed to create swapchain: " + result.error().message());
    vkbSwapchain_ = result.value();
    swapchain_ = vk::SwapchainKHR(vkbSwapchain_.swapchain);
    colorFormat_ = static_cast<vk::Format>(vkbSwapchain_.image_format);
    extent_ = vk::Extent2D{vkbSwapchain_.extent.width, vkbSwapchain_.extent.height};

    images_.clear();
    for (VkImage image : vkbSwapchain_.get_images().value())
        images_.emplace_back(image);

    createImageViews();
    createDepthResources();
}

void Swapchain::createImageViews()
{
    // A view describes how a swapchain image is used by the pipeline:
    // here it is a two-dimensional color attachment.
    for (vk::Image image : images_)
    {
        imageViews_.push_back(context_.device().createImageView(vk::ImageViewCreateInfo{
            {}, image, vk::ImageViewType::e2D, colorFormat_, vk::ComponentMapping{},
            vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}}));
    }
}

void Swapchain::destroyImageViews()
{
    for (vk::ImageView view : imageViews_)
        context_.device().destroyImageView(view);
    imageViews_.clear();
}

vk::Format Swapchain::findDepthFormat() const
{
    // Choose the first GPU-supported format that can be used as a depth
    // attachment. D32 is preferred, with common fallback formats next.
    const std::array<vk::Format, 3> candidates{
        vk::Format::eD32Sfloat,
        vk::Format::eD32SfloatS8Uint,
        vk::Format::eD24UnormS8Uint};
    for (vk::Format format : candidates)
    {
        vk::FormatProperties properties = context_.physicalDevice().getFormatProperties(format);
        if (properties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment)
            return format;
    }
    throw std::runtime_error("Failed to find a supported depth format");
}

void Swapchain::createDepthResources()
{
    // The depth image has the same dimensions as the swapchain image.
    // It stores one depth value for every screen pixel.
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = static_cast<VkFormat>(depthFormat_);
    imageInfo.extent = VkExtent3D{extent_.width, extent_.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage rawImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context_.allocator(), &imageInfo, &allocationInfo,
                       &rawImage, &depthAllocation_, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create depth image");
    depthImage_ = vk::Image(rawImage);
    depthImageView_ = context_.device().createImageView(vk::ImageViewCreateInfo{
        {}, depthImage_, vk::ImageViewType::e2D, depthFormat_, {},
        vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1}});
}

void Swapchain::destroyDepthResources()
{
    if (depthImageView_)
        context_.device().destroyImageView(depthImageView_);
    if (depthImage_)
        vmaDestroyImage(context_.allocator(), static_cast<VkImage>(depthImage_), depthAllocation_);
    depthImageView_ = nullptr;
    depthImage_ = nullptr;
    depthAllocation_ = nullptr;
}
