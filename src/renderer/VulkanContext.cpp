// VulkanContext creates the long-lived Vulkan objects in dependency order.
// docs/renderer-guide.md section 2 has a diagram of these steps.
#include "renderer/VulkanContext.hpp"

#include "core/Window.hpp"
#include "renderer/DebugUtils.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
// Validation layers check every Vulkan call and report mistakes. That is
// invaluable while developing, but it slows startup and every call, so it is
// on only in Debug builds. Release builds define NDEBUG.
//
// The environment variable VULKAN_STUDY_VALIDATION overrides this: set it to
// 1 to check a Release build, or 0 to run a Debug build at full speed.
bool validationWanted()
{
#ifdef NDEBUG
    bool wanted = false;
#else
    bool wanted = true;
#endif
    if (const char *value = std::getenv("VULKAN_STUDY_VALIDATION"))
        wanted = std::string_view(value) != "0";
    return wanted;
}
} // namespace

VulkanContext::VulkanContext(const Window &window)
{
    // The renderer needs Vulkan 1.3 for core dynamic rendering,
    // Synchronization 2, and timeline semaphore support.
    const bool validation = validationWanted();
    vkb::InstanceBuilder builder;
    builder.set_app_name("Vulkan Study")
        .set_engine_name("Vulkan Study")
        .require_api_version(1, 3, 0);
    if (validation)
    {
        // "Request", not "require": if the layers are not installed (no
        // Vulkan SDK on this PC) the program runs without them. The debug
        // messenger prints what the layers report, and also turns on the
        // VK_EXT_debug_utils extension.
        builder.request_validation_layers().use_default_debug_messenger();
    }
    else
    {
        // Without validation, still turn on VK_EXT_debug_utils when the
        // system has it, so tools such as RenderDoc show the object names
        // and command labels. With no tool attached the calls do nothing.
        auto system = vkb::SystemInfo::get_system_info();
        if (system && system.value().is_extension_available(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
            builder.enable_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    auto instanceResult = builder.build();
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
    // Descriptor indexing makes the texture array "bindless". All four
    // features are part of Vulkan 1.2 but must be switched on:
    // - non-uniform indexing: one draw call samples a different array entry
    //   per quad.
    // - partially bound: entries that were never filled are allowed, as long
    //   as no quad uses them.
    // - update after bind + update unused while pending: a new texture can be
    //   written into a free entry while frames that use the array are still
    //   running on the GPU, so loading a texture does not stall rendering.
    VkPhysicalDeviceDescriptorIndexingFeatures descriptorIndexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    descriptorIndexing.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    descriptorIndexing.descriptorBindingPartiallyBound = VK_TRUE;
    descriptorIndexing.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    descriptorIndexing.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    // Shaders compiled for Vulkan 1.3 turn GLSL's "discard" into "demote to
    // helper invocation": the pixel writes nothing, but keeps running so its
    // neighbours' derivatives (fwidth, mipmap selection) stay correct.
    // text.frag uses discard. Every Vulkan 1.3 GPU supports this feature,
    // but like the others it must be switched on.
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures demoteToHelper{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES};
    demoteToHelper.shaderDemoteToHelperInvocation = VK_TRUE;
    dynamicRendering.pNext = &synchronization2;
    synchronization2.pNext = &timelineFeatures;
    timelineFeatures.pNext = &descriptorIndexing;
    descriptorIndexing.pNext = &demoteToHelper;

    // Check support first, so an older GPU gets a clear message instead of
    // a generic device creation failure.
    VkPhysicalDeviceDescriptorIndexingFeatures supportedIndexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES};
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supported.pNext = &supportedIndexing;
    vkGetPhysicalDeviceFeatures2(physicalDeviceResult.value().physical_device, &supported);
    if (!supportedIndexing.shaderSampledImageArrayNonUniformIndexing ||
        !supportedIndexing.descriptorBindingPartiallyBound ||
        !supportedIndexing.descriptorBindingSampledImageUpdateAfterBind ||
        !supportedIndexing.descriptorBindingUpdateUnusedWhilePending)
        throw std::runtime_error("This GPU does not support the descriptor indexing features the renderer needs");

    // How many textures one update-after-bind descriptor set may hold. The
    // renderer sizes its texture array from this.
    VkPhysicalDeviceDescriptorIndexingProperties indexingLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties.pNext = &indexingLimits;
    vkGetPhysicalDeviceProperties2(physicalDeviceResult.value().physical_device, &properties);
    maxBindlessTextures_ = std::min({indexingLimits.maxDescriptorSetUpdateAfterBindSampledImages,
                                     indexingLimits.maxPerStageDescriptorUpdateAfterBindSampledImages,
                                     indexingLimits.maxPerStageUpdateAfterBindResources});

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

    // Many GPUs have a queue family that can only copy. It is driven by the
    // GPU's copy engines, so uploads can run there in parallel with drawing.
    // vk-bootstrap creates one queue in every family, so if such a family
    // exists its queue is ready to use. Without one, uploads stay on the
    // graphics queue.
    auto transferQueue = vkbDevice_.get_queue(vkb::QueueType::transfer);
    auto transferFamily = vkbDevice_.get_queue_index(vkb::QueueType::transfer);
    if (transferQueue && transferFamily && transferFamily.value() != graphicsQueueFamily_)
    {
        transferQueue_ = vk::Queue(transferQueue.value());
        transferQueueFamily_ = transferFamily.value();
    }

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
    if (transferQueue_)
        DebugUtils::setName(device_, transferQueue_, "Transfer queue");
    DebugUtils::setName(device_, uploadCommandPool_, "Upload command pool");

    uploadFence_ = device_.createFence(vk::FenceCreateInfo{});
    DebugUtils::setName(device_, uploadFence_, "Upload fence");

    std::cout << "GPU: " << physicalDeviceResult.value().properties.deviceName << "\n"
              << "Validation layers: " << (validation ? "on" : "off") << "\n"
              << "Dynamic rendering, Synchronization 2, timeline semaphores and bindless descriptor indexing enabled\n";
    if (transferQueue_)
        std::cout << "Transfer queue: family " << transferQueueFamily_ << "\n";
    else
        std::cout << "Transfer queue: none, uploads run on the graphics queue\n";
}

// Destroys objects in the reverse of creation order. Every buffer, image
// and pipeline made from this device must already be gone, which the
// Renderer guarantees by declaring the context as its first member.
VulkanContext::~VulkanContext()
{
    if (device_)
        device_.waitIdle();
    if (uploadFence_)
        device_.destroyFence(uploadFence_);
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

    // Wait on a fence for this one submission. queue.waitIdle() would also
    // wait for every frame still in flight, stalling rendering whenever a
    // texture loads during play.
    vk::SubmitInfo submit{};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    graphicsQueue_.submit(submit, uploadFence_);
    if (device_.waitForFences(uploadFence_, VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
        throw std::runtime_error("Failed to wait for upload");
    device_.resetFences(uploadFence_);
    device_.freeCommandBuffers(uploadCommandPool_, cmd);
}
