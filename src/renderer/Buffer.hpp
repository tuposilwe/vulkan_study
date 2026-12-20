#pragma once

#include "renderer/VulkanCommon.hpp"

class VulkanContext;

// A Vulkan buffer and its VMA memory. The buffer is destroyed automatically.
// Buffers can be moved but not copied, so each one has a single owner.
class Buffer
{
public:
    Buffer() = default;
    // hostVisible = true creates CPU-writable memory that stays mapped.
    Buffer(VmaAllocator allocator, vk::DeviceSize size, vk::BufferUsageFlags usage, bool hostVisible);
    ~Buffer();

    Buffer(Buffer &&other) noexcept;
    Buffer &operator=(Buffer &&other) noexcept;
    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;

    // Creates fast GPU-only memory and fills it through a temporary
    // CPU-visible staging buffer.
    static Buffer createDeviceLocal(const VulkanContext &context, const void *data,
                                    vk::DeviceSize size, vk::BufferUsageFlags usage);

    // Copies data into a host-visible buffer.
    void write(const void *data, vk::DeviceSize size, vk::DeviceSize offset = 0);

    vk::Buffer handle() const { return buffer_; }
    vk::DeviceSize size() const { return size_; }

private:
    void destroy();

    VmaAllocator allocator_{};
    vk::Buffer buffer_{};
    VmaAllocation allocation_{};
    vk::DeviceSize size_ = 0;
    void *mapped_ = nullptr;
};
