#pragma once

#include "renderer/VulkanCommon.hpp"

#include <VkBootstrap.h>

#include <vector>

class VulkanContext;

// Owns everything whose size follows the window: the swapchain, its image
// views. Call recreate() after the window is resized.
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
    vk::Extent2D extent() const { return extent_; }
    uint32_t imageCount() const { return static_cast<uint32_t>(images_.size()); }
    vk::Image image(uint32_t index) const { return images_[index]; }
    vk::ImageView imageView(uint32_t index) const { return imageViews_[index]; }

private:
    void create(VkSwapchainKHR oldSwapchain);
    void createImageViews();
    void destroyImageViews();

    const VulkanContext &context_;
    vkb::Swapchain vkbSwapchain_{};
    vk::SwapchainKHR swapchain_{};
    vk::Format colorFormat_ = vk::Format::eUndefined;
    vk::Extent2D extent_{};
    // Swapchain images are owned by the presentation engine. We own only
    // the views that refer to them.
    std::vector<vk::Image> images_;
    std::vector<vk::ImageView> imageViews_;
};
