#pragma once

#include "core/WorkerPool.hpp"
#include "renderer/Buffer.hpp"
#include "renderer/Font.hpp"
#include "renderer/FrameData.hpp"
#include "renderer/Pipeline.hpp"
#include "renderer/Swapchain.hpp"
#include "renderer/Texture.hpp"
#include "renderer/TextureLoader.hpp"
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
// array that the fragment shader indexes. Text is drawn the same way: every
// letter is a quad that shows its part of the font's atlas texture.
//
// The draws are recorded on several threads, into secondary command
// buffers that the frame's primary command buffer then executes in order.
class Renderer
{
public:
    explicit Renderer(const Window &window);
    ~Renderer();

    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;

    void drawFrame(const FrameData &frame);
    // Loads a texture now, waiting for the file to decode. Textures first
    // seen in drawFrame are decoded on a background thread instead, and
    // their quads are skipped until they are ready, a frame or two later.
    // Preload what the first frames need so it appears at once. The name is
    // a path under the assets folder.
    void preloadTexture(const std::string &name);
    // Frees a texture, for example when leaving a level. Frames already sent
    // to the GPU may still use it, so the GPU memory and the array slot are
    // released a little later, once those frames finish. Drawing the name
    // again afterwards loads it again. The white texture ("") is never freed.
    void unloadTexture(const std::string &name);
    // Rebuilds window-sized resources. Call after the window was resized.
    void onResize();
    void waitIdle();

private:
    // Two CPU frame slots limit how far the CPU can run ahead of the GPU.
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    // Threads that record draw commands. More only help with many draws;
    // the pool uses fewer on CPUs with fewer cores.
    static constexpr uint32_t MAX_RECORDING_THREADS = 4;
    // A thread records at least this many sprites. Below it, splitting
    // costs more (an extra draw and a thread wake-up) than it saves.
    static constexpr uint32_t MIN_SPRITES_PER_THREAD = 512;
    // Upper limit for the texture array. The real size, maxTextures_, is the
    // smaller of this and what the GPU allows. Most GPUs allow far more, but
    // every slot costs a little descriptor memory.
    static constexpr uint32_t TEXTURE_LIMIT = 16384;
    // Specialization constant ids, matching constant_id in triangle.frag.
    static constexpr uint32_t MAX_TEXTURES_CONSTANT_ID = 0;
    static constexpr uint32_t SAMPLER_COUNT_CONSTANT_ID = 1;
    // Only in text.frag: the distance field's "on the outline" value.
    static constexpr uint32_t SDF_ON_EDGE_CONSTANT_ID = 2;
    // One shared sampler per TextureFilter value, in the same order.
    static constexpr uint32_t SAMPLER_COUNT = 2;
    // Quads the instance buffers hold at first. They grow when needed.
    static constexpr uint32_t INITIAL_INSTANCE_CAPACITY = 1024;

    // A texture and its position in the shader's texture array.
    struct TextureSlot
    {
        enum class State
        {
            Loading, // being decoded on the loader thread; quads using it are skipped
            Ready,   // in the array (its upload may still be queued for the next frame)
            Failed,  // could not be loaded; drawn with the white texture
        };
        State state = State::Ready;
        // Identifies the newest decode request, so an older result that
        // arrives after an unload or reload is ignored.
        uint64_t requestId = 0;
        std::unique_ptr<Texture> texture;
        uint32_t arrayIndex = 0;
        // Image width divided by height. Quads are widened by this so the
        // picture keeps its proportions.
        float aspectRatio = 1.0f;
    };

    // An unloaded texture that the GPU may still be reading. It is destroyed
    // once the timeline semaphore reaches timelineValue, the value signaled
    // by the last frame submitted before the unload.
    struct PendingRelease
    {
        std::unique_ptr<Texture> texture;
        uint32_t arrayIndex = 0;
        uint64_t timelineValue = 0;
    };

    // What one frame's texture uploads used: the staging buffers and, with a
    // transfer queue, the command buffer that copied them. Freed once the
    // frame that signals timelineValue has finished on the GPU. That frame
    // waited for the copies, so they are finished too.
    struct UploadRelease
    {
        std::vector<Buffer> stagingBuffers;
        vk::CommandBuffer transferCommands{};
        uint64_t timelineValue = 0;
    };

    // One quad's entry in the instance buffer, for sprites and letters
    // alike. Must match struct Instance in shaders/triangle.vert, which uses
    // the std430 layout: the struct size is rounded up to a multiple of 16
    // bytes, so one padding value follows.
    struct InstanceData
    {
        glm::mat4 model;
        // Part of the texture to show: offset in x and y, size in z and w.
        // The whole image is (0, 0, 1, 1); a letter is its atlas rectangle.
        glm::vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};
        glm::vec4 color{1.0f};
        // Text only. outlineWidth is in distance units, from
        // Font::outlineDistance; 0 means no outline.
        glm::vec4 outlineColor{0.0f};
        uint32_t textureIndex = 0;
        uint32_t samplerIndex = 0;
        float outlineWidth = 0.0f;
        uint32_t padding = 0;
    };
    static_assert(sizeof(InstanceData) == 128, "InstanceData must match the shader's std430 layout");

    // A loaded font and the name of its atlas in textures_.
    struct FontSlot
    {
        std::unique_ptr<Font> font; // null if the file could not be loaded
        std::string textureName;
    };

    void createSamplers();
    void createDescriptors();
    // Builds both pipelines: sprites and text.
    void createPipelines();
    void createPerImageResources();
    void destroyPerImageResources();
    void createSyncObjects();
    // Returns the cached texture for an asset name. On first use it asks
    // the loader thread to decode the file and returns a Loading slot.
    TextureSlot &textureSlot(const std::string &name);
    // Turns decoded pixels into a GPU texture in a free array slot, or marks
    // the slot Failed.
    void finishLoad(const std::string &name, TextureSlot &slot, const DecodedImage &image,
                    TextureFormat format = TextureFormat::ColorSrgb);
    // Returns a font, loading it and its atlas texture on first use. Fonts
    // are small, so this loads on the spot instead of on the loader thread.
    // Returns null, once with a message, if the font cannot be loaded.
    const FontSlot &fontSlot(const std::string &name);
    // Lays out one text and appends an instance per letter to instances_.
    void appendText(const TextDraw &text, const glm::mat4 &viewProjection);
    // Takes finished decodes from the loader thread and finishes each one.
    void processFinishedLoads();
    // With a transfer queue: records and submits this frame's texture copies
    // there, and returns the command buffer so it can be freed later.
    vk::CommandBuffer submitTransferUploads();
    // Puts a texture into the shader's texture array at the given index.
    void writeTextureDescriptor(uint32_t arrayIndex, const Texture &texture);
    // Frees what the GPU has finished with: unloaded textures (their array
    // slots go back on the free list) and staging buffers of past uploads.
    void releaseFinishedResources();
    // Records the graphics-queue part of this frame's texture uploads: the
    // whole upload, or with a transfer queue the acquire and the mipmaps.
    void recordTextureUploads(vk::CommandBuffer cmd);
    // Makes sure this frame slot's instance buffer holds at least count quads.
    void ensureInstanceCapacity(uint32_t slot, uint32_t count);
    // One instanced draw: count instances from firstInstance on, with one
    // pipeline. A thread records one or more of these into its secondary
    // command buffer.
    struct DrawRange
    {
        const Pipeline *pipeline = nullptr;
        uint32_t firstInstance = 0;
        uint32_t count = 0;
        std::string label;
        std::array<float, 4> labelColor{};
    };
    // How many threads record draw commands, the main thread included: as
    // many as the CPU has cores, up to MAX_RECORDING_THREADS. The
    // environment variable VULKAN_STUDY_RECORDING_THREADS overrides it, to
    // compare: 1 records everything on the main thread.
    static uint32_t recordingThreadCount();
    // One command pool per recording thread per frame slot, each with one
    // secondary command buffer.
    void createRecordingPools();
    // Splits this frame's draws into jobs, at most one per recording thread,
    // in draw order. Instances [0, spriteCount) are sprites, the textCount
    // after them are letters.
    std::vector<std::vector<DrawRange>> planDrawJobs(uint32_t spriteCount, uint32_t textCount) const;
    // Records every job on its own thread, each into that thread's secondary
    // command buffer for this frame slot. Job 0 runs on the main thread.
    // Returns the command buffers in draw order.
    std::vector<vk::CommandBuffer> recordDrawJobs(const std::vector<std::vector<DrawRange>> &jobs);
    // Records draws into a secondary command buffer that continues the
    // primary's rendering. Runs on a recording thread.
    void recordSecondary(vk::CommandBuffer secondary, const std::vector<DrawRange> &ranges) const;
    // The primary command buffer: texture uploads, barriers, and the
    // rendering that executes the secondary command buffers in order.
    void recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex, const FrameData &frame,
                             const std::vector<vk::CommandBuffer> &secondaries);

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
    // Set 1, only one: the array of every loaded texture, and the samplers.
    vk::DescriptorSetLayout frameSetLayout_{};
    vk::DescriptorSetLayout textureSetLayout_{};
    vk::DescriptorPool descriptorPool_{};
    vk::DescriptorSet textureDescriptorSet_{};
    // Indexed by TextureFilter. Built into the set layout as immutable
    // samplers, so they never need a descriptor write.
    std::array<vk::Sampler, SAMPLER_COUNT> samplers_{};

    // Texture array slots: maxTextures_ in total. A new texture takes a slot
    // from freeTextureIndices_ if one was released, otherwise the next
    // never-used slot.
    uint32_t maxTextures_ = 0;
    uint32_t nextTextureIndex_ = 0;
    std::vector<uint32_t> freeTextureIndices_;
    std::vector<PendingRelease> pendingReleases_;
    // Textures created but not yet uploaded. The next recorded frame uploads
    // them at the start of its command buffer, before anything draws.
    std::vector<Texture *> pendingUploads_;
    std::vector<UploadRelease> uploadReleases_;

    // Copies on the transfer queue, if the GPU has one. Its own timeline
    // semaphore counts finished copy batches; the graphics submit of the
    // same frame waits for the batch's value before building mipmaps.
    vk::CommandPool transferCommandPool_{};
    vk::Semaphore transferTimeline_{};
    uint64_t transferTimelineValue_ = 0;

    // Decodes image files on a background thread.
    TextureLoader loader_;
    uint64_t nextRequestId_ = 0;

    Buffer quadIndexBuffer_;
    // Textures by asset name. The empty name is the built-in white texture,
    // always at array index 0. A file that fails to load is stored without
    // a texture and points at index 0, so it draws white.
    std::unordered_map<std::string, TextureSlot> textures_;
    // Fonts by asset name. Each font's atlas is an entry of textures_.
    std::unordered_map<std::string, FontSlot> fonts_;
    // This frame's instances and laid-out letters, kept between frames to
    // avoid reallocating.
    std::vector<InstanceData> instances_;
    std::vector<GlyphQuad> glyphs_;
    // Two pipelines, drawn one after the other: sprites with triangle.frag,
    // then text with text.frag. Their layouts are identical, so the
    // descriptor sets bound for sprites stay bound for text.
    std::unique_ptr<Pipeline> spritePipeline_;
    std::unique_ptr<Pipeline> textPipeline_;

    // Multithreaded recording. A command pool, and the command buffers from
    // it, may only be used by one thread at a time, so every thread has its
    // own pool. And one per frame slot: a pool is reset only once the GPU
    // has finished the frame that used it (step 2 of drawFrame waits for
    // that), while the other slot's frame may still be running.
    WorkerPool recordingThreads_{recordingThreadCount()};
    std::array<std::vector<vk::CommandPool>, MAX_FRAMES_IN_FLIGHT> recordingPools_;
    std::array<std::vector<vk::CommandBuffer>, MAX_FRAMES_IN_FLIGHT> secondaryBuffers_;
};
