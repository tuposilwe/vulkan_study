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
//
// All quads are drawn with one instanced draw call. Each quad's matrix and
// texture index go into a storage buffer, and every texture sits in one
// array that the fragment shader indexes.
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
    // Size of the texture array. This is the only place the number is set:
    // the descriptor layout uses it, and createPipeline passes it to the
    // fragment shader as specialization constant 0, which sizes the array.
    static constexpr uint32_t MAX_TEXTURES = 256;
    static constexpr uint32_t MAX_TEXTURES_CONSTANT_ID = 0;
    // Quads the instance buffers hold at first. They grow when needed.
    static constexpr uint32_t INITIAL_INSTANCE_CAPACITY = 1024;

    // A loaded texture and its position in the shader's texture array.
    struct TextureSlot
    {
        std::unique_ptr<Texture> texture;
        uint32_t arrayIndex = 0;
        // Image width divided by height. Quads are widened by this so the
        // picture keeps its proportions.
        float aspectRatio = 1.0f;
    };

    // One quad's entry in the instance buffer. Must match struct Instance in
    // shaders/triangle.vert, which uses the std430 layout: the struct size is
    // rounded up to a multiple of 16 bytes, so three padding values follow.
    struct InstanceData
    {
        glm::mat4 model;
        uint32_t textureIndex = 0;
        uint32_t padding[3]{};
    };
    static_assert(sizeof(InstanceData) == 80, "InstanceData must match the shader's std430 layout");

    void createDescriptors();
    void createPipeline();
    void createPerImageResources();
    void destroyPerImageResources();
    void createSyncObjects();
    // Returns the cached texture for an asset name, loading it on first use.
    const TextureSlot &textureSlot(const std::string &name);
    // Puts a texture into the shader's texture array at the given index.
    void writeTextureDescriptor(uint32_t arrayIndex, const Texture &texture);
    // Makes sure this frame slot's instance buffer holds at least count quads.
    void ensureInstanceCapacity(uint32_t slot, uint32_t count);
    void recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex, const FrameData &frame,
                             uint32_t instanceCount);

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
    // finished the previous frame that used it, so the CPU can rewrite its
    // buffers while the GPU reads the other slot's.
    std::array<vk::Semaphore, MAX_FRAMES_IN_FLIGHT> imageAvailable_{};
    std::array<uint64_t, MAX_FRAMES_IN_FLIGHT> frameTimelineValues_{};
    std::array<Buffer, MAX_FRAMES_IN_FLIGHT> cameraBuffers_;
    std::array<Buffer, MAX_FRAMES_IN_FLIGHT> instanceBuffers_;
    std::array<uint32_t, MAX_FRAMES_IN_FLIGHT> instanceCapacity_{};
    std::array<vk::DescriptorSet, MAX_FRAMES_IN_FLIGHT> frameDescriptorSets_{};

    // Timeline semaphore values track GPU progress across all frames.
    vk::Semaphore timelineSemaphore_{};
    uint64_t nextTimelineValue_ = 0;
    uint32_t currentFrame_ = 0;
    bool swapchainOutOfDate_ = false;

    // Set 0, one per frame slot: camera uniform and instance buffer.
    // Set 1, only one: the array of every loaded texture.
    vk::DescriptorSetLayout frameSetLayout_{};
    vk::DescriptorSetLayout textureSetLayout_{};
    vk::DescriptorPool descriptorPool_{};
    vk::DescriptorSet textureDescriptorSet_{};
    uint32_t nextTextureIndex_ = 0;

    Buffer quadIndexBuffer_;
    // Textures by asset name. The empty name is the built-in white texture,
    // always at array index 0. A file that fails to load is stored without
    // a texture and points at index 0, so it draws white.
    std::unordered_map<std::string, TextureSlot> textures_;
    // This frame's instances, kept between frames to avoid reallocating.
    std::vector<InstanceData> instances_;
    std::unique_ptr<Pipeline> pipeline_;
};
