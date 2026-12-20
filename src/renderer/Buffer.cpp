// Buffer wraps one Vulkan buffer and the VMA memory behind it.
// docs/renderer-guide.md section 7 explains host-visible and device-local memory.
#include "renderer/Buffer.hpp"

#include "renderer/VulkanContext.hpp"

#include <cstring>
#include <stdexcept>
#include <utility>

Buffer::Buffer(VmaAllocator allocator, vk::DeviceSize size, vk::BufferUsageFlags usage, bool hostVisible)
    : allocator_(allocator), size_(size)
{
    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = size;
    bufferInfo.usage = static_cast<VkBufferUsageFlags>(usage);
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocationInfo{};
    if (hostVisible)
    {
        // Sequential writes from the CPU, kept mapped for the buffer's lifetime.
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                               VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }
    else
    {
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    }

    VkBuffer rawBuffer = VK_NULL_HANDLE;
    // resultInfo.pMappedData is the CPU pointer when the MAPPED flag is set,
    // and null otherwise.
    VmaAllocationInfo resultInfo{};
    if (vmaCreateBuffer(allocator_, &bufferInfo, &allocationInfo,
                        &rawBuffer, &allocation_, &resultInfo) != VK_SUCCESS)
        throw std::runtime_error("Failed to create buffer");
    buffer_ = vk::Buffer(rawBuffer);
    mapped_ = resultInfo.pMappedData;
}

Buffer::~Buffer()
{
    destroy();
}

// Moving transfers ownership. The source is left empty, so only one Buffer
// ever frees a given Vulkan buffer. Copying is deleted for the same reason:
// two copies would both free the buffer in their destructors.
Buffer::Buffer(Buffer &&other) noexcept
{
    *this = std::move(other);
}

Buffer &Buffer::operator=(Buffer &&other) noexcept
{
    if (this != &other)
    {
        // Free whatever this object held before taking over the other's.
        destroy();
        allocator_ = std::exchange(other.allocator_, nullptr);
        buffer_ = std::exchange(other.buffer_, nullptr);
        allocation_ = std::exchange(other.allocation_, nullptr);
        size_ = std::exchange(other.size_, 0);
        mapped_ = std::exchange(other.mapped_, nullptr);
    }
    return *this;
}

void Buffer::destroy()
{
    if (buffer_)
        vmaDestroyBuffer(allocator_, static_cast<VkBuffer>(buffer_), allocation_);
    buffer_ = nullptr;
    allocation_ = nullptr;
    mapped_ = nullptr;
}

void Buffer::write(const void *data, vk::DeviceSize size, vk::DeviceSize offset)
{
    if (!mapped_)
        throw std::runtime_error("Buffer::write needs a host-visible buffer");
    if (offset + size > size_)
        throw std::runtime_error("Buffer::write is out of range");
    std::memcpy(static_cast<char *>(mapped_) + offset, data, static_cast<size_t>(size));
}

Buffer Buffer::createDeviceLocal(const VulkanContext &context, const void *data,
                                 vk::DeviceSize size, vk::BufferUsageFlags usage)
{
    // The staging buffer is CPU-visible and exists only during the upload.
    Buffer staging(context.allocator(), size, vk::BufferUsageFlagBits::eTransferSrc, true);
    staging.write(data, size);

    // The final buffer is device-local for faster GPU access. The CPU cannot
    // write it directly, so it receives a GPU copy.
    Buffer result(context.allocator(), size, usage | vk::BufferUsageFlagBits::eTransferDst, false);
    context.immediateSubmit([&](vk::CommandBuffer cmd)
                            { cmd.copyBuffer(staging.handle(), result.handle(), vk::BufferCopy{0, 0, size}); });
    return result;
}
