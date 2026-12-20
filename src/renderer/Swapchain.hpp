#pragma once

#include "renderer/VulkanCommon.hpp"

#include <VkBootstrap.h>

#include <vector>

class VulkanContext;

// Owns everything whose size follows the window: the swapchain, its image
// views and the depth image. Call recreate() after the window is resized.
class Swapchain
{
public:
    explicit Swapchain(const VulkanContext &context);
    ~Swapchain();

    Swapchain(const Swapchain &) = delete;
    Swapchain &operator=(const Swapchain &) = delete;

    // The device must be idle before calling this.
    void recreate();

    vk::SwapchainKHR handle() const { return swapchain_; }
    vk::Format colorFormat() const { return colorFormat_; }
    vk::Format depthFormat() const { return depthFormat_; }
    vk::Extent2D extent() const { return extent_; }
    uint32_t imageCount() const { return static_cast<uint32_t>(images_.size()); }
    vk::Image image(uint32_t index) const { return images_[index]; }
    vk::ImageView imageView(uint32_t index) const { return imageViews_[index]; }
    vk::Image depthImage() const { return depthImage_; }
    vk::ImageView depthImageView() const { return depthImageView_; }

private:
    void create(VkSwapchainKHR oldSwapchain);
    void createImageViews();
    void destroyImageViews();
    vk::Format findDepthFormat() const;
    void createDepthResources();
    void destroyDepthResources();

    const VulkanContext &context_;
    vkb::Swapchain vkbSwapchain_{};
    vk::SwapchainKHR swapchain_{};
    vk::Format colorFormat_ = vk::Format::eUndefined;
    vk::Extent2D extent_{};
    // Swapchain images are owned by the presentation engine. We own only
    // the views that refer to them.
    std::vector<vk::Image> images_;
    std::vector<vk::ImageView> imageViews_;
    vk::Format depthFormat_ = vk::Format::eUndefined;
    vk::Image depthImage_{};
    VmaAllocation depthAllocation_{};
    vk::ImageView depthImageView_{};
};
