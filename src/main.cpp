#include <vulkan/vulkan.hpp>
// VMA_IMPLEMENTATION makes this translation unit provide VMA's function
// definitions. Include it in exactly one source file in the application.
#define VMA_IMPLEMENTATION
#include <vma/vk_mem_alloc.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <array>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <VkBootstrap.h>

class VulkanApp
{
public:
    // Keep setup, the event loop, and destruction in one easy-to-follow lifecycle.
    void run()
    {
        initWindow();
        initVulkan();
        mainLoop();
        cleanup();
    }

private:
    // Two CPU frame slots limit how far the CPU can run ahead of the GPU.
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;

    GLFWwindow *window = nullptr;
    vkb::Instance vkbInstance{};
    vkb::Device vkbDevice{};
    vkb::Swapchain vkbSwapchain{};
    // These Vulkan-Hpp handles are regular, non-owning wrappers. vk-bootstrap
    // creates the instance/device; cleanup below destroys them exactly once.
    vk::Instance instance{};
    vk::PhysicalDevice physicalDevice{};
    vk::Device device{};
    VmaAllocator allocator{};
    vk::SurfaceKHR surface{};
    vk::Queue graphicsQueue{};
    vk::Queue presentQueue{};
    vk::SwapchainKHR swapchain{};
    vk::Format swapchainFormat = vk::Format::eUndefined;
    vk::Extent2D swapchainExtent{};
    std::vector<vk::Image> swapchainImages;
    std::vector<vk::ImageView> swapchainImageViews;
    vk::CommandPool commandPool{};
    std::vector<vk::CommandBuffer> commandBuffers;
    vk::Buffer indexBuffer{};
    VmaAllocation indexBufferAllocation{};
    vk::Buffer rotationUniformBuffer{};
    VmaAllocation rotationUniformAllocation{};
    vk::DescriptorSetLayout descriptorSetLayout{};
    vk::DescriptorPool descriptorPool{};
    vk::DescriptorSet descriptorSet{};
    vk::PipelineLayout pipelineLayout{};
    vk::Pipeline graphicsPipeline{};
    // Acquire semaphores are reused by frame slot. Presentation semaphores are
    // stored per swapchain image because presentation may outlive a frame slot.
    std::array<vk::Semaphore, MAX_FRAMES_IN_FLIGHT> imageAvailable{};
    std::vector<vk::Semaphore> renderFinished;
    vk::Semaphore timelineSemaphore{};
    std::array<uint64_t, MAX_FRAMES_IN_FLIGHT> frameTimelineValues{};
    std::vector<uint64_t> imageTimelineValues;
    uint64_t nextTimelineValue = 0;
    size_t currentFrame = 0;
    bool framebufferResized = false;

    static void framebufferResizeCallback(GLFWwindow *window, int, int)
    {
        auto *app = static_cast<VulkanApp *>(glfwGetWindowUserPointer(window));
        app->framebufferResized = true;
    }

    void initWindow()
    {
        // GLFW supplies the native window only; Vulkan owns all rendering.
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        window = glfwCreateWindow(1280, 720, "Vulkan-Hpp Dynamic Rendering Triangle", nullptr, nullptr);
        if (!window)
            throw std::runtime_error("Window creation failed");
        glfwSetWindowUserPointer(window, this);
        glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);
    }

    void initVulkan()
    {
        // The renderer needs Vulkan 1.3 for core dynamic rendering,
        // Synchronization 2, and timeline semaphore support.
        vkb::InstanceBuilder instanceBuilder;
        auto instanceResult = instanceBuilder
            .set_app_name("Vulkan-Hpp Dynamic Rendering Triangle")
            .set_engine_name("Vulkan Study")
            .require_api_version(1, 3, 0)
            .request_validation_layers()
            .use_default_debug_messenger()
            .build();
        if (!instanceResult)
            throw std::runtime_error("Failed to create Vulkan instance: " + instanceResult.error().message());
        vkbInstance = instanceResult.value();
        instance = vk::Instance(vkbInstance.instance);

        VkSurfaceKHR rawSurface = VK_NULL_HANDLE;
        if (glfwCreateWindowSurface(vkbInstance.instance, window, nullptr, &rawSurface) != VK_SUCCESS)
            throw std::runtime_error("Failed to create window surface");
        surface = vk::SurfaceKHR(rawSurface);

        vkb::PhysicalDeviceSelector selector{vkbInstance};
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
        dynamicRendering.pNext = &synchronization2;
        synchronization2.pNext = &timelineFeatures;

        vkb::DeviceBuilder deviceBuilder{physicalDeviceResult.value()};
        deviceBuilder.add_pNext(&dynamicRendering);
        auto deviceResult = deviceBuilder.build();
        if (!deviceResult)
            throw std::runtime_error("Failed to create logical device: " + deviceResult.error().message());
        vkbDevice = deviceResult.value();
        device = vk::Device(vkbDevice.device);
        physicalDevice = vk::PhysicalDevice(physicalDeviceResult.value().physical_device);
        graphicsQueue = vk::Queue(vkbDevice.get_queue(vkb::QueueType::graphics).value());
        presentQueue = graphicsQueue;

        // VMA chooses a suitable Vulkan memory type and manages allocations
        // for buffers and images on behalf of the application.
        VmaAllocatorCreateInfo allocatorInfo{};
        allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
        allocatorInfo.physicalDevice = static_cast<VkPhysicalDevice>(physicalDevice);
        allocatorInfo.device = static_cast<VkDevice>(device);
        allocatorInfo.instance = static_cast<VkInstance>(instance);
        if (vmaCreateAllocator(&allocatorInfo, &allocator) != VK_SUCCESS)
            throw std::runtime_error("Failed to create VMA allocator");

        vkb::SwapchainBuilder swapchainBuilder{vkbDevice};
        auto swapchainResult = swapchainBuilder.build();
        if (!swapchainResult)
            throw std::runtime_error("Failed to create swapchain: " + swapchainResult.error().message());
        vkbSwapchain = swapchainResult.value();
        swapchain = vk::SwapchainKHR(vkbSwapchain.swapchain);
        swapchainFormat = static_cast<vk::Format>(vkbSwapchain.image_format);
        swapchainExtent = vk::Extent2D{vkbSwapchain.extent.width, vkbSwapchain.extent.height};
        for (VkImage image : vkbSwapchain.get_images().value())
            swapchainImages.emplace_back(image);
        imageTimelineValues.resize(swapchainImages.size(), 0);

        // Swapchain images are owned by the presentation engine. We own only
        // the views and the commands/resources that refer to those images.
        createImageViews();
        createCommandPool();
        createIndexBuffer();
        createRotationUniform();
        createPipeline();
        createCommandBuffers();
        createSyncObjects();

        auto properties = physicalDeviceResult.value().properties;
        std::cout << "GPU: " << properties.deviceName << "\n"
                  << "Vulkan-Hpp regular handles enabled\n"
                  << "Dynamic rendering and Synchronization 2 enabled\n"
                  << "Swapchain: " << swapchainExtent.width << "x" << swapchainExtent.height << "\n";
    }

    void createImageViews()
    {
        // A view describes how a swapchain image is used by the pipeline:
        // here it is a two-dimensional color attachment.
        for (vk::Image image : swapchainImages)
        {
            vk::ImageViewCreateInfo info{
                {}, image, vk::ImageViewType::e2D, swapchainFormat,
                vk::ComponentMapping{},
                vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}};
            swapchainImageViews.push_back(device.createImageView(info));
        }
    }

    void createCommandPool()
    {
        // Command buffers allocated from this pool use the graphics queue family.
        uint32_t family = vkbDevice.get_queue_index(vkb::QueueType::graphics).value();
        commandPool = device.createCommandPool(vk::CommandPoolCreateInfo{
            vk::CommandPoolCreateFlagBits::eResetCommandBuffer, family});
    }

    void createIndexBuffer()
    {
        // The quad has four unique corners. The index buffer reuses them to
        // form two triangles without duplicating any vertex positions.
        constexpr std::array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
        vk::DeviceSize bufferSize = sizeof(indices);

        // The staging buffer is CPU-visible, so the application can upload
        // index data to it. It exists only during initialization.
        VkBufferCreateInfo stagingInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        stagingInfo.size = bufferSize;
        stagingInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        stagingInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo stagingAllocationInfo{};
        stagingAllocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
        stagingAllocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        VkBuffer stagingBuffer = VK_NULL_HANDLE;
        VmaAllocation stagingAllocation{};
        if (vmaCreateBuffer(allocator, &stagingInfo, &stagingAllocationInfo,
                            &stagingBuffer, &stagingAllocation, nullptr) != VK_SUCCESS)
            throw std::runtime_error("Failed to create staging buffer");

        // Map the staging allocation so the CPU can write the index data into it.
        void *mapped = nullptr;
        vmaMapMemory(allocator, stagingAllocation, &mapped);
        std::memcpy(mapped, indices.data(), sizeof(indices));
        vmaUnmapMemory(allocator, stagingAllocation);

        // The final index buffer is device-local for better GPU access. It
        // cannot be written directly by the CPU, so it receives a GPU copy.
        VkBufferCreateInfo indexInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        indexInfo.size = bufferSize;
        indexInfo.usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        indexInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo indexAllocationInfo{};
        indexAllocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        VkBuffer rawIndexBuffer = VK_NULL_HANDLE;
        if (vmaCreateBuffer(allocator, &indexInfo, &indexAllocationInfo,
                            &rawIndexBuffer, &indexBufferAllocation, nullptr) != VK_SUCCESS)
            throw std::runtime_error("Failed to create device-local index buffer");
        indexBuffer = vk::Buffer(rawIndexBuffer);

        // Record a one-time copy command from the staging buffer to the
        // device-local index buffer.
        vk::CommandBuffer copyCommandBuffer = device.allocateCommandBuffers(
            vk::CommandBufferAllocateInfo{commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
        copyCommandBuffer.begin(vk::CommandBufferBeginInfo{
            vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
        copyCommandBuffer.copyBuffer(vk::Buffer(stagingBuffer), indexBuffer,
                                     vk::BufferCopy{0, 0, bufferSize});
        copyCommandBuffer.end();

        vk::SubmitInfo copySubmit{};
        copySubmit.commandBufferCount = 1;
        copySubmit.pCommandBuffers = &copyCommandBuffer;
        graphicsQueue.submit(copySubmit);
        graphicsQueue.waitIdle();
        device.freeCommandBuffers(commandPool, copyCommandBuffer);

        // The temporary upload resources are no longer needed after the copy.
        vmaDestroyBuffer(allocator, stagingBuffer, stagingAllocation);
    }

    void createRotationUniform()
    {
        // A uniform buffer lets the CPU provide a GLM rotation matrix to the
        // vertex shader without hard-coding the rotation in the shader source.
        vk::DescriptorSetLayoutBinding rotationBinding{
            0, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eVertex};
        descriptorSetLayout = device.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo{{}, rotationBinding});

        vk::DescriptorPoolSize poolSize{vk::DescriptorType::eUniformBuffer, 1};
        vk::DescriptorPoolCreateInfo poolInfo{};
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        descriptorPool = device.createDescriptorPool(poolInfo);
        descriptorSet = device.allocateDescriptorSets(
            vk::DescriptorSetAllocateInfo{descriptorPool, descriptorSetLayout})[0];

        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = sizeof(glm::mat2);
        bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        VmaAllocationCreateInfo allocationInfo{};
        allocationInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocationInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        VkBuffer rawBuffer = VK_NULL_HANDLE;
        if (vmaCreateBuffer(allocator, &bufferInfo, &allocationInfo, &rawBuffer,
                            &rotationUniformAllocation, nullptr) != VK_SUCCESS)
            throw std::runtime_error("Failed to create rotation uniform buffer");
        rotationUniformBuffer = vk::Buffer(rawBuffer);

        float angle = glm::radians(30.0f);
        // GLM stores matrices by columns. These values form:
        // [ cos(angle)  -sin(angle) ]
        // [ sin(angle)   cos(angle) ]
        glm::mat2 rotationMatrix{
            glm::cos(angle), glm::sin(angle),
            -glm::sin(angle), glm::cos(angle)};
        void *mapped = nullptr;
        vmaMapMemory(allocator, rotationUniformAllocation, &mapped);
        std::memcpy(mapped, &rotationMatrix, sizeof(rotationMatrix));
        vmaUnmapMemory(allocator, rotationUniformAllocation);

        vk::DescriptorBufferInfo bufferDescriptor{rotationUniformBuffer, 0, sizeof(glm::mat2)};
        vk::WriteDescriptorSet write{};
        write.dstSet = descriptorSet;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = vk::DescriptorType::eUniformBuffer;
        write.pBufferInfo = &bufferDescriptor;
        device.updateDescriptorSets(write, {});
    }

    static std::vector<char> readFile(const std::string &path)
    {
        // SPIR-V is binary data, so do not read shader files as text.
        std::ifstream file(path, std::ios::ate | std::ios::binary);
        if (!file)
            throw std::runtime_error("Failed to open shader: " + path);
        std::vector<char> data(static_cast<size_t>(file.tellg()));
        file.seekg(0);
        file.read(data.data(), static_cast<std::streamsize>(data.size()));
        return data;
    }

    vk::ShaderModule createShaderModule(const std::vector<char> &code)
    {
        return device.createShaderModule(vk::ShaderModuleCreateInfo{
            {}, code.size(), reinterpret_cast<const uint32_t *>(code.data())});
    }

    void createPipeline()
    {
        // The shaders generate the triangle from gl_VertexIndex; no vertex
        // buffer or vertex-input binding is needed yet.
        vk::ShaderModule vert = createShaderModule(readFile(std::string(SHADER_DIR) + "/triangle.vert.spv"));
        vk::ShaderModule frag = createShaderModule(readFile(std::string(SHADER_DIR) + "/triangle.frag.spv"));
        std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
            vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eVertex, vert, "main"},
            vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eFragment, frag, "main"}};
        vk::PipelineVertexInputStateCreateInfo vertexInput{};
        vk::PipelineInputAssemblyStateCreateInfo inputAssembly{{}, vk::PrimitiveTopology::eTriangleList};
        vk::PipelineViewportStateCreateInfo viewportState{{}, 1, nullptr, 1, nullptr};
        vk::PipelineRasterizationStateCreateInfo rasterizer{
            {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
            vk::FrontFace::eCounterClockwise, false, 0, 0, 0, 1.0f};
        vk::PipelineMultisampleStateCreateInfo multisampling{{}, vk::SampleCountFlagBits::e1};
        vk::PipelineColorBlendAttachmentState blendAttachment{
            false, vk::BlendFactor::eZero, vk::BlendFactor::eZero,
            vk::BlendOp::eAdd, vk::BlendFactor::eZero, vk::BlendFactor::eZero,
            vk::BlendOp::eAdd, vk::ColorComponentFlags{0xF}};
        vk::PipelineColorBlendStateCreateInfo blending{{}, false, vk::LogicOp::eCopy, 1, &blendAttachment};
        std::array<vk::DynamicState, 2> dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
        vk::PipelineDynamicStateCreateInfo dynamicState{{}, dynamicStates};
        // Dynamic Rendering replaces a traditional render pass and framebuffer.
        vk::PipelineRenderingCreateInfo rendering{{}, 1, &swapchainFormat};
        if (!pipelineLayout)
        {
            vk::PipelineLayoutCreateInfo layoutInfo{};
            layoutInfo.setLayoutCount = 1;
            layoutInfo.pSetLayouts = &descriptorSetLayout;
            pipelineLayout = device.createPipelineLayout(layoutInfo);
        }
        vk::GraphicsPipelineCreateInfo info{
            {}, stages, &vertexInput, &inputAssembly, nullptr, &viewportState,
            &rasterizer, &multisampling, nullptr, &blending, &dynamicState,
            pipelineLayout, {}, 0};
        info.pNext = &rendering;
        graphicsPipeline = device.createGraphicsPipeline({}, info).value;
        device.destroyShaderModule(frag);
        device.destroyShaderModule(vert);
    }

    void createCommandBuffers()
    {
        // One command buffer per swapchain image lets each image be recorded
        // independently and safely reused after its timeline value completes.
        commandBuffers = device.allocateCommandBuffers(vk::CommandBufferAllocateInfo{
            commandPool, vk::CommandBufferLevel::ePrimary, static_cast<uint32_t>(swapchainImages.size())});
    }

    void createSyncObjects()
    {
        // Timeline semaphore values track internal GPU progress. Binary
        // semaphores connect acquire/present operations to the window system.
        vk::SemaphoreTypeCreateInfo timelineInfo{vk::SemaphoreType::eTimeline, 0};
        timelineSemaphore = device.createSemaphore(vk::SemaphoreCreateInfo{{}, &timelineInfo});
        for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
        {
            imageAvailable[i] = device.createSemaphore(vk::SemaphoreCreateInfo{});
        }
        // Use one presentation semaphore per image. A semaphore can remain in
        // use by presentation after another image has been acquired.
        renderFinished.resize(swapchainImages.size());
        for (vk::Semaphore &semaphore : renderFinished)
            semaphore = device.createSemaphore(vk::SemaphoreCreateInfo{});
    }

    void recreateSwapchain()
    {
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        while (width == 0 || height == 0)
        {
            glfwGetFramebufferSize(window, &width, &height);
            glfwWaitEvents();
        }

        device.waitIdle();

        auto oldSwapchainHandle = vkbSwapchain.swapchain;
        auto swapchainResult = vkb::SwapchainBuilder{vkbDevice}
            .set_old_swapchain(oldSwapchainHandle)
            .build();
        if (!swapchainResult)
            throw std::runtime_error("Failed to recreate swapchain: " + swapchainResult.error().message());

        for (vk::ImageView view : swapchainImageViews)
            device.destroyImageView(view);
        swapchainImageViews.clear();

        for (vk::Semaphore semaphore : renderFinished)
            device.destroySemaphore(semaphore);
        renderFinished.clear();
        for (vk::Semaphore semaphore : imageAvailable)
            device.destroySemaphore(semaphore);
        if (timelineSemaphore)
            device.destroySemaphore(timelineSemaphore);

        vkb::destroy_swapchain(vkbSwapchain);
        vkbSwapchain = swapchainResult.value();
        swapchain = vk::SwapchainKHR(vkbSwapchain.swapchain);
        swapchainFormat = static_cast<vk::Format>(vkbSwapchain.image_format);
        swapchainExtent = vk::Extent2D{vkbSwapchain.extent.width, vkbSwapchain.extent.height};

        swapchainImages.clear();
        for (VkImage image : vkbSwapchain.get_images().value())
            swapchainImages.emplace_back(image);
        imageTimelineValues.assign(swapchainImages.size(), 0);
        frameTimelineValues.fill(0);
        nextTimelineValue = 0;

        device.resetCommandPool(commandPool);
        commandBuffers.clear();
        createImageViews();
        device.destroyPipeline(graphicsPipeline);
        graphicsPipeline = nullptr;
        createPipeline();
        createCommandBuffers();
        createSyncObjects();
        framebufferResized = false;
    }

    void recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex)
    {
        // Every frame transitions, renders to, and transitions back the image
        // selected by vkAcquireNextImageKHR.
        cmd.begin(vk::CommandBufferBeginInfo{});
        // Prepare the image for color-attachment writes.
        vk::ImageMemoryBarrier2 toColor{};
        toColor.srcStageMask = vk::PipelineStageFlagBits2::eTopOfPipe;
        toColor.dstStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
        toColor.dstAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite;
        toColor.oldLayout = vk::ImageLayout::eUndefined;
        toColor.newLayout = vk::ImageLayout::eColorAttachmentOptimal;
        toColor.image = swapchainImages[imageIndex];
        toColor.subresourceRange = vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        vk::DependencyInfo toColorDependency{};
        toColorDependency.imageMemoryBarrierCount = 1;
        toColorDependency.pImageMemoryBarriers = &toColor;
        cmd.pipelineBarrier2(toColorDependency);
        // Dynamic Rendering describes the active color attachment directly.
        vk::RenderingAttachmentInfo color{};
        color.imageView = swapchainImageViews[imageIndex];
        color.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
        color.loadOp = vk::AttachmentLoadOp::eClear;
        color.storeOp = vk::AttachmentStoreOp::eStore;
        const glm::vec4 backgroundColor{0.03f, 0.04f, 0.08f, 1.0f};
        color.clearValue = vk::ClearValue{vk::ClearColorValue{
            backgroundColor.r, backgroundColor.g, backgroundColor.b, backgroundColor.a}};
        cmd.beginRendering(vk::RenderingInfo{{}, vk::Rect2D{{0, 0}, swapchainExtent}, 1, 0, 1, &color});
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, graphicsPipeline);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipelineLayout, 0, descriptorSet, {});
        cmd.setViewport(0, vk::Viewport{0, 0, static_cast<float>(swapchainExtent.width), static_cast<float>(swapchainExtent.height), 0, 1});
        cmd.setScissor(0, vk::Rect2D{{0, 0}, swapchainExtent});
        cmd.bindIndexBuffer(indexBuffer, 0, vk::IndexType::eUint32);
        // The index buffer selects six indices: two triangles arranged as one quad.
        cmd.drawIndexed(6, 1, 0, 0, 0);
        cmd.endRendering();
        // Make color writes visible to the presentation engine.
        vk::ImageMemoryBarrier2 toPresent{};
        toPresent.srcStageMask = vk::PipelineStageFlagBits2::eColorAttachmentOutput;
        toPresent.srcAccessMask = vk::AccessFlagBits2::eColorAttachmentWrite;
        toPresent.dstStageMask = vk::PipelineStageFlagBits2::eBottomOfPipe;
        toPresent.oldLayout = vk::ImageLayout::eColorAttachmentOptimal;
        toPresent.newLayout = vk::ImageLayout::ePresentSrcKHR;
        toPresent.image = swapchainImages[imageIndex];
        toPresent.subresourceRange = vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        vk::DependencyInfo toPresentDependency{};
        toPresentDependency.imageMemoryBarrierCount = 1;
        toPresentDependency.pImageMemoryBarriers = &toPresent;
        cmd.pipelineBarrier2(toPresentDependency);
        cmd.end();
    }

    void drawFrame()
    {
        // Wait for previous work before reusing this frame slot or its resources.
        if (frameTimelineValues[currentFrame] != 0)
        {
            if (device.waitSemaphores(vk::SemaphoreWaitInfo{{}, timelineSemaphore, frameTimelineValues[currentFrame]}, UINT64_MAX) != vk::Result::eSuccess)
                throw std::runtime_error("Failed to wait for frame timeline value");
        }
        // Acquire chooses which swapchain image this frame will render into.
        uint32_t imageIndex = device.acquireNextImageKHR(swapchain, UINT64_MAX, imageAvailable[currentFrame]).value;
        if (imageTimelineValues[imageIndex] != 0 && imageTimelineValues[imageIndex] > frameTimelineValues[currentFrame])
        {
            if (device.waitSemaphores(vk::SemaphoreWaitInfo{{}, timelineSemaphore, imageTimelineValues[imageIndex]}, UINT64_MAX) != vk::Result::eSuccess)
                throw std::runtime_error("Failed to wait for swapchain image timeline value");
        }
        commandBuffers[imageIndex].reset();
        recordCommandBuffer(commandBuffers[imageIndex], imageIndex);
        // One submission signals both the image-specific presentation semaphore
        // and the next timeline value.
        uint64_t signalValue = ++nextTimelineValue;
        std::array<vk::SemaphoreSubmitInfo, 1> waits{vk::SemaphoreSubmitInfo{
            imageAvailable[currentFrame], 0, vk::PipelineStageFlagBits2::eColorAttachmentOutput}};
        vk::CommandBufferSubmitInfo command{commandBuffers[imageIndex]};
        std::array<vk::SemaphoreSubmitInfo, 2> signals{
            vk::SemaphoreSubmitInfo{renderFinished[imageIndex], 0, vk::PipelineStageFlagBits2::eAllGraphics},
            vk::SemaphoreSubmitInfo{timelineSemaphore, signalValue, vk::PipelineStageFlagBits2::eAllGraphics}};
        graphicsQueue.submit2(vk::SubmitInfo2{{}, waits, command, signals});
        vk::Result presentResult = presentQueue.presentKHR(vk::PresentInfoKHR{renderFinished[imageIndex], swapchain, imageIndex});
        if (presentResult != vk::Result::eSuccess && presentResult != vk::Result::eSuboptimalKHR)
            throw std::runtime_error("Failed to present swapchain image");
        frameTimelineValues[currentFrame] = signalValue;
        imageTimelineValues[imageIndex] = signalValue;
        currentFrame = (currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
    }

    void mainLoop()
    {
        // Events are polled before each frame so the window remains responsive.
        while (!glfwWindowShouldClose(window))
        {
            glfwPollEvents();
            if (framebufferResized)
            {
                recreateSwapchain();
                continue;
            }
            drawFrame();
        }
        device.waitIdle();
    }

    void cleanup()
    {
        // The device must be idle before any object referenced by submitted
        // commands or presentation is destroyed.
        if (device)
            device.waitIdle();
        for (vk::Semaphore semaphore : renderFinished)
            device.destroySemaphore(semaphore);
        for (vk::Semaphore semaphore : imageAvailable)
            device.destroySemaphore(semaphore);
        if (timelineSemaphore)
            device.destroySemaphore(timelineSemaphore);
        if (graphicsPipeline)
            device.destroyPipeline(graphicsPipeline);
        if (pipelineLayout)
            device.destroyPipelineLayout(pipelineLayout);
        if (descriptorPool)
            device.destroyDescriptorPool(descriptorPool);
        if (descriptorSetLayout)
            device.destroyDescriptorSetLayout(descriptorSetLayout);
        if (commandPool)
            device.destroyCommandPool(commandPool);
        if (indexBuffer)
            vmaDestroyBuffer(allocator, static_cast<VkBuffer>(indexBuffer), indexBufferAllocation);
        if (rotationUniformBuffer)
            vmaDestroyBuffer(allocator, static_cast<VkBuffer>(rotationUniformBuffer), rotationUniformAllocation);
        if (allocator)
            vmaDestroyAllocator(allocator);
        for (vk::ImageView view : swapchainImageViews)
            device.destroyImageView(view);
        if (vkbSwapchain.swapchain)
            vkb::destroy_swapchain(vkbSwapchain);
        if (vkbDevice.device)
            vkDestroyDevice(vkbDevice.device, nullptr);
        if (surface && instance)
            vkDestroySurfaceKHR(vkbInstance.instance, static_cast<VkSurfaceKHR>(surface), nullptr);
        if (vkbInstance.instance)
            vkb::destroy_instance(vkbInstance);
        if (window)
            glfwDestroyWindow(window);
        glfwTerminate();
    }
};

int main()
{
    try
    {
        VulkanApp{}.run();
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
