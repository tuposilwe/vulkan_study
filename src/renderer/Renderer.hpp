#pragma once

#include "renderer/Buffer.hpp"
#include "renderer/FrameData.hpp"
#include "renderer/Pipeline.hpp"
#include "renderer/Swapchain.hpp"
#include "renderer/Texture.hpp"
#include "renderer/VulkanCommon.hpp"
#include "renderer/VulkanContext.hpp"

#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Window;

// Turns a FrameData into pixels on screen. Each frame it acquires a
// swapchain image, records draw commands, submits them and presents.
class Renderer
{
public:
    explicit Renderer(const Window &window);
    ~Renderer();

    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    void drawFrame(const FrameData &frame);
    // Loads a texture now instead of on first use, to avoid a pause during
    // play. The name is a path under the assets folder.
    void preloadTexture(const std::string &name);
    // Rebuilds window-sized resources. Call after the window was resized.
    void onResize();
    void waitIdle();

private:
    // Two CPU frame slots limit how far the CPU can run ahead of the GPU.
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    // Each loaded texture uses one descriptor set from a fixed-size pool.
    static constexpr uint32_t MAX_TEXTURES = 256;

    // A texture and the descriptor set that lets shaders sample it.
    struct TextureSlot
    {
        std::unique_ptr<Texture> texture;
        vk::DescriptorSet descriptorSet{};
        // Image width divided by height. Quads are widened by this so the
        // picture keeps its proportions.
        float aspectRatio = 1.0f;
    };

    void createDescriptors();
    void createPipeline();
    void createPerImageResources();
    void destroyPerImageResources();
    void createSyncObjects();
    // Returns the cached texture for an asset name, loading it on first use.
    const TextureSlot &textureSlot(const std::string &name);
    vk::DescriptorSet createTextureDescriptor(const Texture &texture);
    void recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex, const FrameData &frame,
                             const std::vector<const TextureSlot *> &quadTextures);

    // Members are destroyed in reverse order, so the context is declared
    // first and outlives every resource created from it.
    VulkanContext context_;
    Swapchain swapchain_;

    vk::CommandPool commandPool_{};
    // One command buffer and one present semaphore per swapchain image.
    std::vector<vk::CommandBuffer> commandBuffers_;
    std::vector<vk::Semaphore> renderFinished_;
    std::vector<uint64_t> imageTimelineValues_;

    // Per-frame-slot resources. A slot is reused only after the GPU has
    // finished the previous frame that used it.
    std::array<vk::Semaphore, MAX_FRAMES_IN_FLIGHT> imageAvailable_{};
    std::array<uint64_t, MAX_FRAMES_IN_FLIGHT> frameTimelineValues_{};
    std::array<Buffer, MAX_FRAMES_IN_FLIGHT> cameraBuffers_;
    std::array<vk::DescriptorSet, MAX_FRAMES_IN_FLIGHT> cameraDescriptorSets_{};

    // Timeline semaphore values track GPU progress across all frames.
    vk::Semaphore timelineSemaphore_{};
    uint64_t nextTimelineValue_ = 0;
    uint32_t currentFrame_ = 0;
    bool swapchainOutOfDate_ = false;

    // Set 0: per-frame camera data. Set 1: the texture of one object.
    vk::DescriptorSetLayout cameraSetLayout_{};
    vk::DescriptorSetLayout textureSetLayout_{};
    vk::DescriptorPool descriptorPool_{};
    Buffer quadIndexBuffer_;
    // Textures by asset name. The empty name is the built-in white texture.
    // A file that fails to load is stored without a texture and drawn white.
    std::unordered_map<std::string, TextureSlot> textures_;
    std::unique_ptr<Pipeline> pipeline_;
};
