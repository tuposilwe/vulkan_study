#pragma once

#include "renderer/VulkanCommon.hpp"

#include <VkBootstrap.h>

#include <vector>

class VulkanContext;

// Owns everything whose size follows the window: the swapchain, its image
// views, and the multisampled color image used for anti-aliasing. Call
// recreate() after the window is resized.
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

    // Samples per pixel for anti-aliasing (MSAA). 1 means MSAA is off and
    // there is no multisampled image.
    vk::SampleCountFlagBits samples() const { return samples_; }
    // The multisampled image the scene is drawn into. At the end of
    // rendering the GPU averages each pixel's samples into the swapchain
    // image. One image is shared by all frames in flight; the barrier at
    // the start of each frame orders them.
    vk::Image msaaImage() const { return msaaImage_; }
    vk::ImageView msaaImageView() const { return msaaImageView_; }

private:
    void create(VkSwapchainKHR oldSwapchain);
    void createImageViews();
    void destroyImageViews();
    void createMsaaImage();
    void destroyMsaaImage();

    const VulkanContext &context_;
    vkb::Swapchain vkbSwapchain_{};
    vk::SwapchainKHR swapchain_{};
    vk::Format colorFormat_ = vk::Format::eUndefined;
    vk::Extent2D extent_{};
    // Swapchain images are owned by the presentation engine. We own only
    // the views that refer to them.
    std::vector<vk::Image> images_;
    std::vector<vk::ImageView> imageViews_;

    vk::SampleCountFlagBits samples_ = vk::SampleCountFlagBits::e1;
    vk::Image msaaImage_{};
    VmaAllocation msaaAllocation_{};
    vk::ImageView msaaImageView_{};
};
