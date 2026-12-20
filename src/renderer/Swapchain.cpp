// Swapchain owns the images shown on screen and everything sized to match
// them. docs/renderer-guide.md section 3 explains each piece.
#include "renderer/Swapchain.hpp"

#include "renderer/DebugUtils.hpp"
#include "renderer/VulkanContext.hpp"

#include <stdexcept>

namespace
{
// Samples per pixel to ask for. 4 removes most visible jaggies; 8 costs
// twice the memory and fill work for a small further gain.
constexpr vk::SampleCountFlagBits PREFERRED_SAMPLES = vk::SampleCountFlagBits::e4;

// The highest sample count up to `preferred` that the GPU can render to.
vk::SampleCountFlagBits chooseSampleCount(vk::PhysicalDevice gpu, vk::SampleCountFlagBits preferred)
{
    vk::SampleCountFlags supported = gpu.getProperties().limits.framebufferColorSampleCounts;
    for (vk::SampleCountFlagBits count : {vk::SampleCountFlagBits::e8, vk::SampleCountFlagBits::e4,
                                          vk::SampleCountFlagBits::e2})
    {
        if (static_cast<uint32_t>(count) <= static_cast<uint32_t>(preferred) && (supported & count))
            return count;
    }
    return vk::SampleCountFlagBits::e1;
}
} // namespace

Swapchain::Swapchain(const VulkanContext &context)
    : context_(context), samples_(chooseSampleCount(context.physicalDevice(), PREFERRED_SAMPLES))
{
    create(VK_NULL_HANDLE);
}

Swapchain::~Swapchain()
{
    destroyMsaaImage();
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
    destroyMsaaImage();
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

    DebugUtils::setName(context_.device(), swapchain_, "Swapchain");
    for (size_t i = 0; i < images_.size(); ++i)
        DebugUtils::setName(context_.device(), images_[i], "Swapchain image " + std::to_string(i));

    createImageViews();
    createMsaaImage();
}

void Swapchain::createMsaaImage()
{
    if (samples_ == vk::SampleCountFlagBits::e1)
        return;

    // Same size and format as the swapchain images, but with several color
    // samples per pixel. Its contents are only needed during rendering: the
    // resolve writes the final pixels to the swapchain image, and the
    // samples are thrown away. "Transient" lets the driver keep them in
    // on-chip memory on GPUs that can, and lazily allocated memory, where it
    // exists, may then never be backed by real memory at all.
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = static_cast<VkFormat>(colorFormat_);
    imageInfo.extent = VkExtent3D{extent_.width, extent_.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.samples = static_cast<VkSampleCountFlagBits>(samples_);
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    allocationInfo.preferredFlags = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
    VkImage rawImage = VK_NULL_HANDLE;
    if (vmaCreateImage(context_.allocator(), &imageInfo, &allocationInfo, &rawImage, &msaaAllocation_, nullptr) != VK_SUCCESS)
        throw std::runtime_error("Failed to create MSAA color image");
    msaaImage_ = vk::Image(rawImage);
    msaaImageView_ = context_.device().createImageView(vk::ImageViewCreateInfo{
        {}, msaaImage_, vk::ImageViewType::e2D, colorFormat_, vk::ComponentMapping{},
        vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}});
    DebugUtils::setName(context_.device(), msaaImage_, "MSAA color image");
    DebugUtils::setName(context_.device(), msaaImageView_, "MSAA color image view");
}

void Swapchain::destroyMsaaImage()
{
    if (msaaImageView_)
        context_.device().destroyImageView(msaaImageView_);
    if (msaaImage_)
        vmaDestroyImage(context_.allocator(), static_cast<VkImage>(msaaImage_), msaaAllocation_);
    msaaImageView_ = vk::ImageView{};
    msaaImage_ = vk::Image{};
    msaaAllocation_ = VmaAllocation{};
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
        DebugUtils::setName(context_.device(), imageViews_.back(),
                            "Swapchain image view " + std::to_string(imageViews_.size() - 1));
    }
}

void Swapchain::destroyImageViews()
{
    for (vk::ImageView view : imageViews_)
        context_.device().destroyImageView(view);
    imageViews_.clear();
}
