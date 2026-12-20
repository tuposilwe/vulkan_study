// VulkanContext creates the long-lived Vulkan objects in dependency order.
// docs/renderer-guide.md section 2 has a diagram of these steps.
#include "renderer/VulkanContext.hpp"

#include "core/Window.hpp"
#include "renderer/DebugUtils.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <iostream>
#include <stdexcept>

VulkanContext::VulkanContext(const Window &window)
{
    // The renderer needs Vulkan 1.3 for core dynamic rendering,
    // Synchronization 2, and timeline semaphore support.
    auto instanceResult = vkb::InstanceBuilder{}
                              .set_app_name("Vulkan Study")
                              .set_engine_name("Vulkan Study")
                              .require_api_version(1, 3, 0)
                              .request_validation_layers()
                              .use_default_debug_messenger()
                              .build();
    if (!instanceResult)
        throw std::runtime_error("Failed to create Vulkan instance: " + instanceResult.error().message());
    vkbInstance_ = instanceResult.value();
    instance_ = vk::Instance(vkbInstance_.instance);

    // The surface connects Vulkan to the window.
    VkSurfaceKHR rawSurface = VK_NULL_HANDLE;
    if (glfwCreateWindowSurface(vkbInstance_.instance, window.handle(), nullptr, &rawSurface) != VK_SUCCESS)
        throw std::runtime_error("Failed to create window surface");
    surface_ = vk::SurfaceKHR(rawSurface);

    vkb::PhysicalDeviceSelector selector{vkbInstance_};
    auto physicalDeviceResult = selector.set_surface(rawSurface).select();
    if (!physicalDeviceResult)
        throw std::runtime_error("Failed to select GPU: " + physicalDeviceResult.error().message());

    // These features must be enabled while the logical device is created,
    // before any command can use their corresponding Vulkan functions.
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRendering{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
    dynamicRendering.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceSynchronization2Features synchronization2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES};
    synchronization2.synchronization2 = VK_TRUE;
    VkPhysicalDeviceTimelineSemaphoreFeatures timelineFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    timelineFeatures.timelineSemaphore = VK_TRUE;
    // Descriptor indexing lets one draw call sample from an array of
    // textures with a different index per quad. Partially bound means array
    // entries that were never filled are allowed, as long as they are not
    // used. Both are part of Vulkan 1.2 but must be switched on.
    VkPhysicalDeviceDescriptorIndexingFeatures descriptorIndexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    descriptorIndexing.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    descriptorIndexing.descriptorBindingPartiallyBound = VK_TRUE;
    dynamicRendering.pNext = &synchronization2;
    synchronization2.pNext = &timelineFeatures;
    timelineFeatures.pNext = &descriptorIndexing;

    // Check support first, so an older GPU gets a clear message instead of
    // a generic device creation failure.
    VkPhysicalDeviceDescriptorIndexingFeatures supportedIndexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supported.pNext = &supportedIndexing;
    vkGetPhysicalDeviceFeatures2(physicalDeviceResult.value().physical_device, &supported);
    if (!supportedIndexing.shaderSampledImageArrayNonUniformIndexing ||
        !supportedIndexing.descriptorBindingPartiallyBound)
        throw std::runtime_error("This GPU does not support descriptor indexing, which the renderer needs");

    vkb::DeviceBuilder deviceBuilder{physicalDeviceResult.value()};
    deviceBuilder.add_pNext(&dynamicRendering);
    auto deviceResult = deviceBuilder.build();
    if (!deviceResult)
        throw std::runtime_error("Failed to create logical device: " + deviceResult.error().message());
    vkbDevice_ = deviceResult.value();
    device_ = vk::Device(vkbDevice_.device);
    physicalDevice_ = vk::PhysicalDevice(physicalDeviceResult.value().physical_device);
    graphicsQueue_ = vk::Queue(vkbDevice_.get_queue(vkb::QueueType::graphics).value());
    graphicsQueueFamily_ = vkbDevice_.get_queue_index(vkb::QueueType::graphics).value();

    // VMA chooses a suitable Vulkan memory type and manages allocations
    // for buffers and images on behalf of the application.
    VmaAllocatorCreateInfo allocatorInfo{};
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    allocatorInfo.physicalDevice = static_cast<VkPhysicalDevice>(physicalDevice_);
    allocatorInfo.device = static_cast<VkDevice>(device_);
    allocatorInfo.instance = static_cast<VkInstance>(instance_);
    if (vmaCreateAllocator(&allocatorInfo, &allocator_) != VK_SUCCESS)
        throw std::runtime_error("Failed to create VMA allocator");

    // Short-lived command buffers for uploads come from their own pool.
    uploadCommandPool_ = device_.createCommandPool(vk::CommandPoolCreateInfo{
        vk::CommandPoolCreateFlagBits::eTransient, graphicsQueueFamily_});

    // Names show up in RenderDoc and in validation messages. The extension
    // is enabled together with the debug messenger above; without it these
    // calls do nothing.
    DebugUtils::init(instance_, device_);
    DebugUtils::setName(device_, device_, "Main device");
    DebugUtils::setName(device_, graphicsQueue_, "Graphics and present queue");
    DebugUtils::setName(device_, uploadCommandPool_, "Upload command pool");

    std::cout << "GPU: " << physicalDeviceResult.value().properties.deviceName << "\n"
              << "Dynamic rendering, Synchronization 2, timeline semaphores and descriptor indexing enabled\n";
}

// Destroys objects in the reverse of creation order. Every buffer, image
// and pipeline made from this device must already be gone, which the
// Renderer guarantees by declaring the context as its first member.
VulkanContext::~VulkanContext()
{
    if (device_)
        device_.waitIdle();
    if (uploadCommandPool_)
        device_.destroyCommandPool(uploadCommandPool_);
    if (allocator_)
        vmaDestroyAllocator(allocator_);
    if (vkbDevice_.device)
        vkb::destroy_device(vkbDevice_);
    if (surface_)
        vkb::destroy_surface(vkbInstance_, static_cast<VkSurfaceKHR>(surface_));
    if (vkbInstance_.instance)
        vkb::destroy_instance(vkbInstance_);
}

void VulkanContext::immediateSubmit(const std::function<void(vk::CommandBuffer)> &record) const
{
    vk::CommandBuffer cmd = device_.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{uploadCommandPool_, vk::CommandBufferLevel::ePrimary, 1})[0];
    DebugUtils::setName(device_, cmd, "Upload commands");
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    {
        DebugUtils::Label label(cmd, "Upload", {0.2f, 0.6f, 1.0f, 1.0f});
        record(cmd);
    }
    cmd.end();

    vk::SubmitInfo submit{};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    graphicsQueue_.submit(submit);
    graphicsQueue_.waitIdle();
    device_.freeCommandBuffers(uploadCommandPool_, cmd);
}
