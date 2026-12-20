// Swapchain owns the images shown on screen and everything sized to match
// them. docs/renderer-guide.md section 3 explains each piece.
#include "renderer/Swapchain.hpp"

#include "renderer/DebugUtils.hpp"
#include "renderer/VulkanContext.hpp"

#include <stdexcept>

Swapchain::Swapchain(const VulkanContext &context) : context_(context)
{
    create(VK_NULL_HANDLE);
}

Swapchain::~Swapchain()
{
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
