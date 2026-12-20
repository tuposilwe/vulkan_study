#pragma once

// Vulkan must be included before GLFW so GLFW declares its Vulkan helpers,
// such as glfwCreateWindowSurface.
#include <vulkan/vulkan.hpp>
#include <vma/vk_mem_alloc.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <VkBootstrap.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

class VulkanApp
{
public:
    // Keep setup, the event loop, and destruction in one easy-to-follow lifecycle.
    void run();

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
    vk::Format depthFormat = vk::Format::eUndefined;
    vk::Image depthImage{};
    VmaAllocation depthAllocation{};
    vk::ImageView depthImageView{};
    vk::CommandPool commandPool{};
    std::vector<vk::CommandBuffer> commandBuffers;
    vk::Buffer indexBuffer{};
    VmaAllocation indexBufferAllocation{};
    vk::Buffer rotationUniformBuffer{};
    VmaAllocation rotationUniformAllocation{};
    vk::DescriptorSetLayout descriptorSetLayout{};
    vk::DescriptorPool descriptorPool{};
    vk::DescriptorSet descriptorSet{};
    vk::Image textureImage{};
    VmaAllocation textureAllocation{};
    vk::ImageView textureImageView{};
    vk::Sampler textureSampler{};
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

    static void framebufferResizeCallback(GLFWwindow *window, int, int);

    // Setup
    void initWindow();
    void initVulkan();
    void createImageViews();
    vk::Format findDepthFormat();
    void createDepthResources();
    void destroyDepthResources();
    void createCommandPool();
    void createIndexBuffer();
    void createTexture();
    void createRotationUniform();
    static std::vector<char> readFile(const std::string &path);
    vk::ShaderModule createShaderModule(const std::vector<char> &code);
    void createPipeline();
    void createCommandBuffers();
    void createSyncObjects();

    // Per-frame work
    void recreateSwapchain();
    void recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex);
    void drawFrame();
    void mainLoop();

    // Shutdown
    void cleanup();
};
