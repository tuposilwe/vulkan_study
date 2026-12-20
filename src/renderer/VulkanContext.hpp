#pragma once

#include "renderer/VulkanCommon.hpp"

#include <VkBootstrap.h>

#include <functional>

class Window;

// Owns the objects that live for the whole program: instance, surface,
// GPU, logical device, graphics queue and the VMA allocator.
class VulkanContext
{
public:
    explicit VulkanContext(const Window &window);
    ~VulkanContext();

    VulkanContext(const VulkanContext &) = delete;
    VulkanContext &operator=(const VulkanContext &) = delete;

    vk::Device device() const { return device_; }
    vk::PhysicalDevice physicalDevice() const { return physicalDevice_; }
    vk::SurfaceKHR surface() const { return surface_; }
    vk::Queue graphicsQueue() const { return graphicsQueue_; }
    uint32_t graphicsQueueFamily() const { return graphicsQueueFamily_; }
    VmaAllocator allocator() const { return allocator_; }
    const vkb::Device &vkbDevice() const { return vkbDevice_; }

    // Records commands with the given function, submits them and waits for
    // the GPU to finish. Use it for one-time work such as uploads.
    void immediateSubmit(const std::function<void(vk::CommandBuffer)> &record) const;

private:
    vkb::Instance vkbInstance_{};
    vkb::Device vkbDevice_{};
    // Regular Vulkan-Hpp handles are non-owning wrappers. The destructor
    // destroys each object exactly once.
    vk::Instance instance_{};
    vk::SurfaceKHR surface_{};
    vk::PhysicalDevice physicalDevice_{};
    vk::Device device_{};
    vk::Queue graphicsQueue_{};
    uint32_t graphicsQueueFamily_ = 0;
    VmaAllocator allocator_{};
    vk::CommandPool uploadCommandPool_{};
};
