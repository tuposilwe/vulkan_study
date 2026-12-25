// Renderer runs one frame at a time: wait, acquire, record, submit, present.
// docs/renderer-guide.md sections 4 to 6 explain each step with diagrams.
#include "renderer/Renderer.hpp"

#include "core/FileSystem.hpp"
#include "renderer/DebugUtils.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace
{
// Matches the CameraUniform block in shaders/triangle.vert.
struct CameraUniform
{
    glm::mat4 viewProjection;
};

void imageBarrier(vk::CommandBuffer cmd, vk::Image image, vk::ImageAspectFlags aspect,
                  vk::ImageLayout oldLayout, vk::ImageLayout newLayout,
                  vk::PipelineStageFlags2 srcStage, vk::AccessFlags2 srcAccess,
                  vk::PipelineStageFlags2 dstStage, vk::AccessFlags2 dstAccess)
{
    vk::ImageMemoryBarrier2 barrier{};
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.image = image;
    barrier.subresourceRange = vk::ImageSubresourceRange{aspect, 0, 1, 0, 1};
    cmd.pipelineBarrier2(vk::DependencyInfo{{}, {}, {}, barrier});
}

// Names a texture's image and view so RenderDoc lists them by file.
void nameTexture(vk::Device device, const Texture &texture, const std::string &name)
{
    DebugUtils::setName(device, texture.image(), "Texture " + name);
    DebugUtils::setName(device, texture.imageView(), "Texture view " + name);
}
} // namespace

Renderer::Renderer(const Window &window)
    : context_(window), swapchain_(context_)
{
    vk::Device device = context_.device();
    commandPool_ = device.createCommandPool(vk::CommandPoolCreateInfo{
        vk::CommandPoolCreateFlagBits::eResetCommandBuffer, context_.graphicsQueueFamily()});
    DebugUtils::setName(device, commandPool_, "Frame command pool");

    // The quad has four corners. The index buffer reuses them to form two
    // triangles without duplicating any vertex positions. Every instance
    // uses the same six indices.
    constexpr std::array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
    quadIndexBuffer_ = Buffer::createDeviceLocal(context_, indices.data(), sizeof(indices),
                                                 vk::BufferUsageFlagBits::eIndexBuffer);
    DebugUtils::setName(device, quadIndexBuffer_.handle(), "Quad index buffer");

    // Texture copies run on the transfer queue when there is one. They need
    // their own command pool, since a pool belongs to one queue family, and
    // their own timeline to tell the graphics queue when they are done.
    if (context_.hasTransferQueue())
    {
        transferCommandPool_ = device.createCommandPool(vk::CommandPoolCreateInfo{
            vk::CommandPoolCreateFlagBits::eTransient, context_.transferQueueFamily()});
        vk::SemaphoreTypeCreateInfo timelineInfo{vk::SemaphoreType::eTimeline, 0};
        transferTimeline_ = device.createSemaphore(vk::SemaphoreCreateInfo{{}, &timelineInfo});
        DebugUtils::setName(device, transferCommandPool_, "Transfer command pool");
        DebugUtils::setName(device, transferTimeline_, "Transfer timeline");
    }

    // Size the texture array from what this GPU allows, up to our own limit.
    maxTextures_ = std::min(context_.maxBindlessTextures(), TEXTURE_LIMIT);

    createSamplers();
    createDescriptors();

    // A 1x1 white texture for quads without a texture, or whose file failed
    // to load. It is stored under the empty name, always at array index 0.
    const uint32_t whitePixel = 0xFFFFFFFF;
    TextureSlot white{};
    white.texture = std::make_unique<Texture>(context_, &whitePixel, 1, 1);
    white.arrayIndex = nextTextureIndex_++;
    writeTextureDescriptor(white.arrayIndex, *white.texture);
    pendingUploads_.push_back(white.texture.get());
    nameTexture(device, *white.texture, "white fallback");
    textures_.emplace("", std::move(white));

    createPipelines();
    createSyncObjects();
    createPerImageResources();
    createRecordingPools();

    auto extent = swapchain_.extent();
    std::cout << "Swapchain: " << extent.width << "x" << extent.height << "\n"
              << "Texture array: " << maxTextures_ << " slots\n"
              << "MSAA: " << static_cast<uint32_t>(swapchain_.samples()) << "x\n"
              << "Recording threads: " << recordingThreads_.threadCount() << "\n";
}

Renderer::~Renderer()
{
    vk::Device device = context_.device();
    device.waitIdle();
    destroyPerImageResources();
    for (vk::Semaphore semaphore : imageAvailable_)
        device.destroySemaphore(semaphore);
    device.destroySemaphore(timelineSemaphore_);
    if (transferTimeline_)
        device.destroySemaphore(transferTimeline_);
    // Destroying a pool frees every command buffer allocated from it.
    if (transferCommandPool_)
        device.destroyCommandPool(transferCommandPool_);
    device.destroyDescriptorPool(descriptorPool_);
    device.destroyDescriptorSetLayout(textureSetLayout_);
    device.destroyDescriptorSetLayout(frameSetLayout_);
    for (vk::Sampler sampler : samplers_)
        device.destroySampler(sampler);
    device.destroyCommandPool(commandPool_);
    for (const std::vector<vk::CommandPool> &pools : recordingPools_)
        for (vk::CommandPool pool : pools)
            device.destroyCommandPool(pool);
    // Buffers, textures, pipeline, swapchain and context clean up in their
    // own destructors after this body runs.
}

void Renderer::createSamplers()
{
    // A sampler is only a set of filtering rules, so a few shared ones cover
    // every texture. Clamp to edge stops a sprite's opposite edge from
    // bleeding in when its border pixels are filtered.
    vk::SamplerCreateInfo info{};
    info.addressModeU = vk::SamplerAddressMode::eClampToEdge;
    info.addressModeV = vk::SamplerAddressMode::eClampToEdge;
    info.addressModeW = vk::SamplerAddressMode::eClampToEdge;
    info.maxLod = vk::LodClampNone;

    vk::Device device = context_.device();
    info.magFilter = info.minFilter = vk::Filter::eLinear;
    info.mipmapMode = vk::SamplerMipmapMode::eLinear;
    samplers_[static_cast<size_t>(TextureFilter::Linear)] = device.createSampler(info);

    info.magFilter = info.minFilter = vk::Filter::eNearest;
    info.mipmapMode = vk::SamplerMipmapMode::eNearest;
    samplers_[static_cast<size_t>(TextureFilter::Nearest)] = device.createSampler(info);

    DebugUtils::setName(device, samplers_[static_cast<size_t>(TextureFilter::Linear)], "Sampler linear");
    DebugUtils::setName(device, samplers_[static_cast<size_t>(TextureFilter::Nearest)], "Sampler nearest");
}

void Renderer::createDescriptors()
{
    vk::Device device = context_.device();

    // Set 0, one per frame slot. Binding 0 is the camera matrix. Binding 1 is
    // the instance buffer: one model matrix and texture index per quad.
    std::array<vk::DescriptorSetLayoutBinding, 2> frameBindings{
        vk::DescriptorSetLayoutBinding{
            0, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eVertex},
        vk::DescriptorSetLayoutBinding{
            1, vk::DescriptorType::eStorageBuffer, 1, vk::ShaderStageFlagBits::eVertex}};
    frameSetLayout_ = device.createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo{{}, frameBindings});

    // Set 1, only one for the whole program.
    // Binding 0 is an array of maxTextures_ images. Its flags make it bindless:
    // - partially bound: entries that were never written are allowed.
    // - update after bind: entries may be written after the set was bound in
    //   a command buffer.
    // - update unused while pending: entries no running frame uses may be
    //   written while frames are still executing on the GPU.
    // Together they let a texture load mid-game without waiting for the GPU.
    // Binding 1 holds the shared samplers. They are immutable: baked into
    // the layout, so the set never needs a sampler write.
    std::array<vk::DescriptorSetLayoutBinding, 2> textureBindings{
        vk::DescriptorSetLayoutBinding{
            0, vk::DescriptorType::eSampledImage, maxTextures_, vk::ShaderStageFlagBits::eFragment},
        vk::DescriptorSetLayoutBinding{
            1, vk::DescriptorType::eSampler, SAMPLER_COUNT, vk::ShaderStageFlagBits::eFragment, samplers_.data()}};
    std::array<vk::DescriptorBindingFlags, 2> textureBindingFlags{
        vk::DescriptorBindingFlagBits::ePartiallyBound | vk::DescriptorBindingFlagBits::eUpdateAfterBind |
            vk::DescriptorBindingFlagBits::eUpdateUnusedWhilePending,
        vk::DescriptorBindingFlags{}};
    vk::DescriptorSetLayoutBindingFlagsCreateInfo textureFlagsInfo{textureBindingFlags};
    vk::DescriptorSetLayoutCreateInfo textureLayoutInfo{
        vk::DescriptorSetLayoutCreateFlagBits::eUpdateAfterBindPool, textureBindings};
    textureLayoutInfo.pNext = &textureFlagsInfo;
    textureSetLayout_ = device.createDescriptorSetLayout(textureLayoutInfo);
    DebugUtils::setName(device, frameSetLayout_, "Set 0 layout: camera and instances");
    DebugUtils::setName(device, textureSetLayout_, "Set 1 layout: texture array");

    // A set whose layout allows update after bind must come from a pool
    // created with the matching flag.
    std::array<vk::DescriptorPoolSize, 4> poolSizes{
        vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, MAX_FRAMES_IN_FLIGHT},
        vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, MAX_FRAMES_IN_FLIGHT},
        vk::DescriptorPoolSize{vk::DescriptorType::eSampledImage, maxTextures_},
        vk::DescriptorPoolSize{vk::DescriptorType::eSampler, SAMPLER_COUNT}};
    descriptorPool_ = device.createDescriptorPool(vk::DescriptorPoolCreateInfo{
        vk::DescriptorPoolCreateFlagBits::eUpdateAfterBind, MAX_FRAMES_IN_FLIGHT + 1, poolSizes});

    textureDescriptorSet_ = device.allocateDescriptorSets(
        vk::DescriptorSetAllocateInfo{descriptorPool_, textureSetLayout_})[0];
    DebugUtils::setName(device, descriptorPool_, "Descriptor pool");
    DebugUtils::setName(device, textureDescriptorSet_, "Set 1: texture array");

    // Each frame slot has its own camera and instance buffers, so the CPU
    // can fill one slot's buffers while the GPU still reads the other's.
    std::array<vk::DescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> layouts;
    layouts.fill(frameSetLayout_);
    auto sets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo{descriptorPool_, layouts});

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        frameDescriptorSets_[i] = sets[i];
        cameraBuffers_[i] = Buffer(context_.allocator(), sizeof(CameraUniform),
                                   vk::BufferUsageFlagBits::eUniformBuffer, true);
        DebugUtils::setName(device, sets[i], "Set 0: frame slot " + std::to_string(i));
        DebugUtils::setName(device, cameraBuffers_[i].handle(), "Camera buffer, slot " + std::to_string(i));
        vk::DescriptorBufferInfo cameraInfo{cameraBuffers_[i].handle(), 0, sizeof(CameraUniform)};
        vk::WriteDescriptorSet write{sets[i], 0, 0, 1, vk::DescriptorType::eUniformBuffer, nullptr, &cameraInfo};
        device.updateDescriptorSets(write, {});

        ensureInstanceCapacity(i, INITIAL_INSTANCE_CAPACITY);
    }
}

void Renderer::ensureInstanceCapacity(uint32_t slot, uint32_t count)
{
    if (count <= instanceCapacity_[slot])
        return;

    // Grow by doubling so a slowly growing scene reallocates rarely. The old
    // buffer is safe to free: drawFrame only calls this after waiting for the
    // last GPU work that used this frame slot.
    uint32_t capacity = std::max(instanceCapacity_[slot], INITIAL_INSTANCE_CAPACITY);
    while (capacity < count)
        capacity *= 2;

    vk::DeviceSize size = sizeof(InstanceData) * capacity;
    instanceBuffers_[slot] = Buffer(context_.allocator(), size, vk::BufferUsageFlagBits::eStorageBuffer, true);
    instanceCapacity_[slot] = capacity;
    DebugUtils::setName(context_.device(), instanceBuffers_[slot].handle(),
                        "Instance buffer, slot " + std::to_string(slot) + ", " + std::to_string(capacity) + " quads");

    // Point this slot's descriptor set at the new buffer.
    vk::DescriptorBufferInfo instanceInfo{instanceBuffers_[slot].handle(), 0, size};
    vk::WriteDescriptorSet write{frameDescriptorSets_[slot], 1, 0, 1, vk::DescriptorType::eStorageBuffer, nullptr, &instanceInfo};
    context_.device().updateDescriptorSets(write, {});
}

void Renderer::writeTextureDescriptor(uint32_t arrayIndex, const Texture &texture)
{
    // Fill one entry of the texture array. Frames on the GPU may be using
    // this set right now. That is allowed because of the update-after-bind
    // flags, as long as no running frame reads this entry: the index is
    // either new or was freed only after its last frame finished.
    vk::DescriptorImageInfo imageInfo{{}, texture.imageView(), vk::ImageLayout::eShaderReadOnlyOptimal};
    vk::WriteDescriptorSet write{textureDescriptorSet_, 0, arrayIndex, 1,
                                 vk::DescriptorType::eSampledImage, &imageInfo};
    context_.device().updateDescriptorSets(write, {});
}

void Renderer::unloadTexture(const std::string &name)
{
    auto found = textures_.find(name);
    if (name.empty() || found == textures_.end())
        return;

    // Still decoding: stop the loader from starting it. Its result, if it
    // is already running, is ignored because the slot is gone.
    if (found->second.state == TextureSlot::State::Loading)
        loader_.cancel(name);

    // Failed loads have no texture and use the white slot; just forget them.
    if (found->second.texture)
    {
        // If it was never uploaded, drop the upload: recording it later
        // would use a destroyed image.
        std::erase(pendingUploads_, found->second.texture.get());
        // nextTimelineValue_ is the value the most recent frame will signal.
        // Frames submitted after this call no longer use the texture, so
        // once that value is reached the GPU is done with it.
        pendingReleases_.push_back(PendingRelease{
            std::move(found->second.texture), found->second.arrayIndex, nextTimelineValue_});
    }
    textures_.erase(found);
    releaseFinishedResources();
}

void Renderer::releaseFinishedResources()
{
    if (pendingReleases_.empty() && uploadReleases_.empty())
        return;

    // Reading the timeline counter does not wait; it says how far the GPU got.
    uint64_t completed = context_.device().getSemaphoreCounterValue(timelineSemaphore_);

    // Uploads the GPU has already run. Erasing an entry destroys its
    // staging buffers; its transfer command buffer is freed by hand.
    std::erase_if(uploadReleases_, [&](const UploadRelease &release)
                  {
        if (release.timelineValue > completed)
            return false;
        if (release.transferCommands)
            context_.device().freeCommandBuffers(transferCommandPool_, release.transferCommands);
        return true; });

    const Texture &white = *textures_.at("").texture;
    std::erase_if(pendingReleases_, [&](PendingRelease &pending)
                  {
        if (pending.timelineValue > completed)
            return false;
        // Point the slot at the white texture before destroying the image,
        // so the array never refers to a destroyed view. A stale index then
        // draws white instead of crashing the GPU.
        writeTextureDescriptor(pending.arrayIndex, white);
        freeTextureIndices_.push_back(pending.arrayIndex);
        return true; });
}

Renderer::TextureSlot &Renderer::textureSlot(const std::string &name)
{
    auto found = textures_.find(name);
    if (found != textures_.end())
        return found->second;

    // First use: hand the file to the loader thread and carry on. Decoding a
    // large image can take longer than a frame, so the main thread must not
    // do it. Quads using the texture are skipped until processFinishedLoads
    // sees the result.
    TextureSlot slot{};
    slot.state = TextureSlot::State::Loading;
    slot.requestId = ++nextRequestId_;
    loader_.request(name, FileSystem::assetPath(name), slot.requestId);
    // References to unordered_map elements stay valid when the map grows,
    // so callers may keep this reference for the rest of the frame.
    return textures_.emplace(name, std::move(slot)).first->second;
}

void Renderer::finishLoad(const std::string &name, TextureSlot &slot, const DecodedImage &image,
                          TextureFormat format)
{
    // Failed entries keep array index 0, the white texture, which is square,
    // so their aspect ratio stays 1. They are remembered, so a missing file
    // is not retried every frame.
    auto fail = [&](const std::string &reason)
    {
        std::cerr << reason << ", drawing \"" << name << "\" white\n";
        slot = TextureSlot{};
        slot.state = TextureSlot::State::Failed;
    };

    if (!image.error.empty())
        return fail(image.error);

    releaseFinishedResources();
    if (freeTextureIndices_.empty() && nextTextureIndex_ >= maxTextures_)
        return fail("Texture limit of " + std::to_string(maxTextures_) + " reached");

    try
    {
        // Copies the pixels into a staging buffer and creates the image. No
        // GPU work runs yet, so this is quick.
        slot.texture = std::make_unique<Texture>(context_, image.pixels.data(), image.width, image.height, format);
    }
    catch (const std::exception &e)
    {
        return fail(e.what());
    }

    // Reuse a released slot first, so the array stays compact.
    if (!freeTextureIndices_.empty())
    {
        slot.arrayIndex = freeTextureIndices_.back();
        freeTextureIndices_.pop_back();
    }
    else
    {
        slot.arrayIndex = nextTextureIndex_++;
    }
    writeTextureDescriptor(slot.arrayIndex, *slot.texture);
    nameTexture(context_.device(), *slot.texture, name);
    // The pixels wait in a staging buffer; the next frame uploads them
    // before it draws.
    pendingUploads_.push_back(slot.texture.get());
    slot.aspectRatio = static_cast<float>(slot.texture->width()) /
                       static_cast<float>(slot.texture->height());
    slot.state = TextureSlot::State::Ready;
}

void Renderer::processFinishedLoads()
{
    for (const DecodedImage &image : loader_.takeFinished())
    {
        // The texture may have been unloaded, or unloaded and requested
        // again, while it was decoding. Only the newest request counts.
        auto found = textures_.find(image.name);
        if (found == textures_.end() || found->second.state != TextureSlot::State::Loading ||
            found->second.requestId != image.requestId)
            continue;
        finishLoad(image.name, found->second, image);
    }
}

const Renderer::FontSlot &Renderer::fontSlot(const std::string &name)
{
    auto found = fonts_.find(name);
    if (found != fonts_.end())
        return found->second;

    FontSlot &slot = fonts_[name];
    try
    {
        // Reads the file and renders every letter into the atlas image.
        slot.font = std::make_unique<Font>(FileSystem::assetPath(name));
    }
    catch (const std::exception &e)
    {
        // Remembered as failed, so a missing font is not retried every frame.
        std::cerr << e.what() << ", text in \"" << name << "\" is not drawn\n";
        return slot;
    }

    // The atlas becomes a texture like any image file, but with one linear
    // channel: it holds distances, not colors. The "font:" prefix keeps its
    // name apart from real image files in textures_.
    slot.textureName = "font:" + name;
    DecodedImage atlas{};
    atlas.name = slot.textureName;
    atlas.requestId = ++nextRequestId_;
    atlas.pixels = slot.font->atlasPixels();
    atlas.width = slot.font->atlasWidth();
    atlas.height = slot.font->atlasHeight();
    TextureSlot &texture = textures_[slot.textureName];
    texture.state = TextureSlot::State::Loading;
    texture.requestId = atlas.requestId;
    finishLoad(slot.textureName, texture, atlas, TextureFormat::LinearR8);
    return slot;
}

void Renderer::appendText(const TextDraw &text, const glm::mat4 &viewProjection)
{
    const FontSlot &font = fontSlot(text.font);
    if (!font.font)
        return;
    const TextureSlot &atlas = textures_.at(font.textureName);
    if (atlas.state != TextureSlot::State::Ready)
        return;

    glyphs_.clear();
    font.font->layout(text.text, text.align, glyphs_);

    // The layout is in atlas pixels with y pointing down. One matrix,
    // textToClip, takes it to the screen:
    //
    //   World:  scale to the requested size, move to the position, then the
    //           camera maps the world to the screen, like any entity.
    //   Screen: the same, but into window pixels. pixelsToClip maps window
    //           pixels to Vulkan's -1..1 screen space. Every instance is
    //           multiplied by the camera in the shader, so the camera is
    //           undone first with its inverse.
    float scale = text.size / Font::BAKE_PIXEL_HEIGHT;
    // The outline is given in the text's units; the shader wants it in
    // distance units, measured at the baked size.
    float outlineWidth = text.outlineWidth > 0.0f ? Font::outlineDistance(text.outlineWidth / scale) : 0.0f;
    glm::mat4 textToSpace = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(text.position, 0.0f)),
                                       glm::vec3(scale, scale, 1.0f));
    glm::mat4 textToClip = textToSpace;
    if (text.space == TextSpace::Screen)
    {
        vk::Extent2D extent = swapchain_.extent();
        glm::mat4 pixelsToClip = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(-1.0f, -1.0f, 0.0f)),
                                            glm::vec3(2.0f / static_cast<float>(extent.width),
                                                      2.0f / static_cast<float>(extent.height), 1.0f));
        textToClip = glm::inverse(viewProjection) * pixelsToClip * textToSpace;
    }

    for (const GlyphQuad &glyph : glyphs_)
    {
        // The shader's quad is a unit square around the origin. Stretch it to
        // the letter's rectangle and move it to the rectangle's center.
        glm::vec2 size = glyph.max - glyph.min;
        glm::vec2 center = (glyph.min + glyph.max) * 0.5f;
        InstanceData instance{};
        instance.model = glm::scale(glm::translate(textToClip, glm::vec3(center, 0.0f)), glm::vec3(size, 1.0f));
        instance.uvRect = glm::vec4(glyph.uvMin, glyph.uvMax - glyph.uvMin);
        instance.color = text.color;
        instance.outlineColor = text.outlineColor;
        instance.outlineWidth = outlineWidth;
        instance.textureIndex = atlas.arrayIndex;
        // Distance fields need linear filtering: blending neighbouring
        // distances is what makes the edges smooth at any size.
        instance.samplerIndex = static_cast<uint32_t>(TextureFilter::Linear);
        instances_.push_back(instance);
    }
}

void Renderer::preloadTexture(const std::string &name)
{
    auto found = textures_.find(name);
    if (found != textures_.end() && found->second.state != TextureSlot::State::Loading)
        return;

    // Decode right here, waiting for it. A queued background decode of the
    // same file is cancelled, and a new request id makes a running one out
    // of date.
    loader_.cancel(name);
    TextureSlot &slot = found != textures_.end() ? found->second : textures_[name];
    slot.state = TextureSlot::State::Loading;
    slot.requestId = ++nextRequestId_;
    finishLoad(name, slot, TextureLoader::decode(name, FileSystem::assetPath(name), slot.requestId));
}

vk::CommandBuffer Renderer::submitTransferUploads()
{
    vk::Device device = context_.device();
    vk::CommandBuffer cmd = device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{transferCommandPool_, vk::CommandBufferLevel::ePrimary, 1})[0];
    DebugUtils::setName(device, cmd, "Transfer upload commands");

    // Copy each texture's pixels into its mip 0, then release the image to
    // the graphics queue family, which builds the mipmaps.
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    {
        DebugUtils::Label label(cmd, "Copy " + std::to_string(pendingUploads_.size()) +
                                         (pendingUploads_.size() == 1 ? " texture" : " textures"),
                                {0.2f, 0.6f, 1.0f, 1.0f});
        for (Texture *texture : pendingUploads_)
        {
            texture->recordCopy(cmd);
            texture->recordRelease(cmd, context_.transferQueueFamily(), context_.graphicsQueueFamily());
        }
    }
    cmd.end();

    // Signal the transfer timeline when the copies are done. The graphics
    // submit of this frame waits for that value.
    uint64_t value = ++transferTimelineValue_;
    vk::CommandBufferSubmitInfo command{cmd};
    vk::SemaphoreSubmitInfo signal{transferTimeline_, value, vk::PipelineStageFlagBits2::eAllCommands};
    context_.transferQueue().submit2(vk::SubmitInfo2{{}, {}, command, signal});
    return cmd;
}

void Renderer::recordTextureUploads(vk::CommandBuffer cmd)
{
    if (pendingUploads_.empty())
        return;

    // Uploads go at the start of the frame's own command buffer, before
    // rendering begins (copies and blits are not allowed inside rendering).
    // Each upload ends with a barrier into the fragment shader, so the draw
    // later in this command buffer sees the finished image. Nothing on the
    // CPU waits for this work.
    bool copiedOnTransferQueue = context_.hasTransferQueue();
    std::string count = std::to_string(pendingUploads_.size()) +
                        (pendingUploads_.size() == 1 ? " texture" : " textures");
    DebugUtils::Label label(cmd, (copiedOnTransferQueue ? "Mipmaps for " : "Upload ") + count,
                            {0.2f, 0.6f, 1.0f, 1.0f});
    for (Texture *texture : pendingUploads_)
    {
        if (copiedOnTransferQueue)
        {
            // The transfer queue already copied the pixels and released the
            // image. Take ownership, then build the mipmaps here, because
            // blits need a graphics queue.
            texture->recordAcquire(cmd, context_.transferQueueFamily(), context_.graphicsQueueFamily());
            texture->recordMipmaps(cmd);
        }
        else
        {
            texture->recordUpload(cmd);
        }
    }
}

void Renderer::createPipelines()
{
    PipelineConfig config{};
    config.vertexShader = FileSystem::shaderPath("triangle.vert.spv");
    config.fragmentShader = FileSystem::shaderPath("triangle.frag.spv");
    config.colorFormat = swapchain_.colorFormat();
    config.samples = swapchain_.samples();
    config.descriptorSetLayouts = {frameSetLayout_, textureSetLayout_};
    // Quads are 2D sprites that may have transparent pixels. They blend with
    // what is behind them and are drawn back to front in FrameData order.
    // Instances are drawn in instance order, so the order is kept.
    config.alphaBlend = true;
    // Size the shader's arrays from the same values the descriptor layout
    // uses, so the two always match.
    config.specializationConstants = {{MAX_TEXTURES_CONSTANT_ID, maxTextures_},
                                      {SAMPLER_COUNT_CONSTANT_ID, SAMPLER_COUNT}};
    config.debugName = "Sprite pipeline";
    spritePipeline_ = std::make_unique<Pipeline>(context_.device(), config);

    // Text: the same settings with a different fragment shader. Same
    // descriptor set layouts and no push constants means the two pipeline
    // layouts are "compatible", so sets bound once serve both pipelines.
    config.fragmentShader = FileSystem::shaderPath("text.frag.spv");
    config.specializationConstants.push_back({SDF_ON_EDGE_CONSTANT_ID, static_cast<uint32_t>(Font::SDF_ON_EDGE)});
    config.debugName = "Text pipeline";
    textPipeline_ = std::make_unique<Pipeline>(context_.device(), config);
}

void Renderer::createSyncObjects()
{
    // Timeline semaphore values track internal GPU progress. Binary
    // semaphores connect acquire/present operations to the window system.
    vk::Device device = context_.device();
    vk::SemaphoreTypeCreateInfo timelineInfo{vk::SemaphoreType::eTimeline, 0};
    timelineSemaphore_ = device.createSemaphore(vk::SemaphoreCreateInfo{{}, &timelineInfo});
    DebugUtils::setName(device, timelineSemaphore_, "Frame timeline");
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        imageAvailable_[i] = device.createSemaphore(vk::SemaphoreCreateInfo{});
        DebugUtils::setName(device, imageAvailable_[i], "Image available, slot " + std::to_string(i));
    }
}

void Renderer::createPerImageResources()
{
    // One command buffer per swapchain image lets each image be recorded
    // independently and reused after its timeline value completes.
    // Presentation semaphores are per image because presentation may still
    // use one after another image has been acquired.
    vk::Device device = context_.device();
    uint32_t count = swapchain_.imageCount();
    commandBuffers_ = device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{commandPool_, vk::CommandBufferLevel::ePrimary, count});
    renderFinished_.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        renderFinished_[i] = device.createSemaphore(vk::SemaphoreCreateInfo{});
        DebugUtils::setName(device, renderFinished_[i], "Render finished, image " + std::to_string(i));
        DebugUtils::setName(device, commandBuffers_[i], "Frame commands, image " + std::to_string(i));
    }
    imageTimelineValues_.assign(count, 0);
}

void Renderer::destroyPerImageResources()
{
    vk::Device device = context_.device();
    for (vk::Semaphore semaphore : renderFinished_)
        device.destroySemaphore(semaphore);
    renderFinished_.clear();
    if (!commandBuffers_.empty())
        device.freeCommandBuffers(commandPool_, commandBuffers_);
    commandBuffers_.clear();
    imageTimelineValues_.clear();
}

void Renderer::onResize()
{
    context_.device().waitIdle();
    destroyPerImageResources();
    swapchain_.recreate();
    createPerImageResources();
    // Viewport and scissor are dynamic, so the pipeline only needs to be
    // rebuilt if the swapchain switched to a different color format.
    if (swapchain_.colorFormat() != spritePipeline_->colorFormat())
        createPipelines();
    swapchainOutOfDate_ = false;
}

void Renderer::waitIdle()
{
    context_.device().waitIdle();
}

void Renderer::drawFrame(const FrameData &frame)
{
    // Step 0: if Vulkan said the swapchain no longer fits the window, rebuild
    // it before drawing.
    if (swapchainOutOfDate_)
        onResize();

    // Step 1: turn every quad into an instance: its final model matrix and
    // its index in the texture array. A texture used for the first time is
    // sent to the loader thread, and its quads appear once it is decoded.
    // A decoded texture's upload is recorded in step 6. Text follows the
    // quads: one instance per letter, so it draws on top.
    processFinishedLoads();
    instances_.clear();
    instances_.reserve(frame.quads.size());
    for (const QuadDraw &quad : frame.quads)
    {
        const TextureSlot &texture = textureSlot(quad.texture);
        // Still decoding on the loader thread: leave it out of this frame.
        if (texture.state == TextureSlot::State::Loading)
            continue;
        InstanceData instance{};
        instance.model = quad.model;
        if (quad.fit == TextureFit::KeepAspect)
        {
            // The shader's quad is a unit square. Widen or narrow it to the
            // image's proportions so pictures are not squashed. This scale
            // is applied first, in the quad's own space, so rotation and the
            // entity's scale act on the correctly shaped sprite.
            instance.model = glm::scale(quad.model, glm::vec3(texture.aspectRatio, 1.0f, 1.0f));
        }
        else if (quad.fit == TextureFit::Crop)
        {
            // The quad's own proportions: the lengths of its x and y axes in
            // the matrix. Rotation does not change those lengths.
            float quadAspect = glm::length(glm::vec3(quad.model[0])) / glm::length(glm::vec3(quad.model[1]));
            // Show the largest middle part of the image with the quad's
            // proportions, by narrowing the texture coordinates. A wider
            // image loses its sides, a taller one its top and bottom.
            if (texture.aspectRatio > quadAspect)
            {
                float width = quadAspect / texture.aspectRatio;
                instance.uvRect = {(1.0f - width) * 0.5f, 0.0f, width, 1.0f};
            }
            else
            {
                float height = texture.aspectRatio / quadAspect;
                instance.uvRect = {0.0f, (1.0f - height) * 0.5f, 1.0f, height};
            }
        }
        instance.textureIndex = texture.arrayIndex;
        instance.samplerIndex = static_cast<uint32_t>(quad.filter);
        instance.color = quad.color;
        instances_.push_back(instance);
    }
    // Sprites fill the start of the instance buffer, letters the rest. Each
    // pipeline draws its own range.
    uint32_t spriteCount = static_cast<uint32_t>(instances_.size());
    for (const TextDraw &text : frame.texts)
        appendText(text, frame.viewProjection);
    uint32_t instanceCount = static_cast<uint32_t>(instances_.size());
    uint32_t textCount = instanceCount - spriteCount;

    vk::Device device = context_.device();

    // Step 2: wait until the GPU finished the last frame that used this
    // frame slot, so its buffers and acquire semaphore are free again.
    if (frameTimelineValues_[currentFrame_] != 0)
    {
        if (device.waitSemaphores(vk::SemaphoreWaitInfo{{}, timelineSemaphore_, frameTimelineValues_[currentFrame_]}, UINT64_MAX) != vk::Result::eSuccess)
            throw std::runtime_error("Failed to wait for frame timeline value");
    }
    // The GPU has made progress, so textures unloaded earlier may now be free.
    releaseFinishedResources();

    // Step 3: ask the swapchain for an image to draw into. The call returns
    // the index at once; imageAvailable is signaled later, when the image is
    // really free. The GPU waits on that semaphore, not the CPU.
    uint32_t imageIndex = 0;
    try
    {
        imageIndex = device.acquireNextImageKHR(swapchain_.handle(), UINT64_MAX, imageAvailable_[currentFrame_]).value;
    }
    catch (const vk::OutOfDateKHRError &)
    {
        swapchainOutOfDate_ = true;
        return;
    }

    // Step 4: the swapchain may return an image whose command buffer is still
    // running from an older frame. Wait for that frame if it is newer than
    // the one step 2 already waited for.
    if (imageTimelineValues_[imageIndex] > frameTimelineValues_[currentFrame_])
    {
        if (device.waitSemaphores(vk::SemaphoreWaitInfo{{}, timelineSemaphore_, imageTimelineValues_[imageIndex]}, UINT64_MAX) != vk::Result::eSuccess)
            throw std::runtime_error("Failed to wait for swapchain image timeline value");
    }

    // Step 5: the GPU has finished with this frame slot, so its camera and
    // instance buffers can be overwritten.
    CameraUniform camera{frame.viewProjection};
    cameraBuffers_[currentFrame_].write(&camera, sizeof(camera));
    if (instanceCount > 0)
    {
        ensureInstanceCapacity(currentFrame_, instanceCount);
        instanceBuffers_[currentFrame_].write(instances_.data(), sizeof(InstanceData) * instanceCount);
    }

    // Step 6: record this frame's commands into the image's command buffer.
    // With a transfer queue, the copies of new textures are submitted there
    // first. This frame's graphics work then waits for them (step 7).
    vk::CommandBuffer transferCommands{};
    if (!pendingUploads_.empty() && context_.hasTransferQueue())
        transferCommands = submitTransferUploads();

    // The draws are recorded first, on the recording threads, into
    // secondary command buffers. The main thread waits for them, then
    // records the primary command buffer, which executes them.
    std::vector<vk::CommandBuffer> secondaries = recordDrawJobs(planDrawJobs(spriteCount, textCount));
    vk::CommandBuffer cmd = commandBuffers_[imageIndex];
    cmd.reset();
    recordCommandBuffer(cmd, imageIndex, frame, secondaries);

    // Step 7: submit. The GPU waits for imageAvailable before writing color,
    // then signals renderFinished for presentation and the next timeline
    // value so the CPU can later tell when this frame is done.
    uint64_t signalValue = ++nextTimelineValue_;
    // If texture copies ran on the transfer queue, also wait for them, but
    // only at the transfer stage, where the mipmap blits start.
    std::vector<vk::SemaphoreSubmitInfo> waits{
        vk::SemaphoreSubmitInfo{imageAvailable_[currentFrame_], 0, vk::PipelineStageFlagBits2::eColorAttachmentOutput}};
    if (transferCommands)
        waits.push_back(vk::SemaphoreSubmitInfo{transferTimeline_, transferTimelineValue_, vk::PipelineStageFlagBits2::eTransfer});
    vk::CommandBufferSubmitInfo command{cmd};
    std::array<vk::SemaphoreSubmitInfo, 2> signals{
        vk::SemaphoreSubmitInfo{renderFinished_[imageIndex], 0, vk::PipelineStageFlagBits2::eAllGraphics},
        vk::SemaphoreSubmitInfo{timelineSemaphore_, signalValue, vk::PipelineStageFlagBits2::eAllGraphics}};
    context_.graphicsQueue().submit2(vk::SubmitInfo2{{}, waits, command, signals});
    // Remember which timeline value marks the end of this frame, for both
    // the slot and the image, then move on to the other slot.
    frameTimelineValues_[currentFrame_] = signalValue;
    // This frame carried the pending uploads. Their staging buffers and the
    // transfer command buffer must live until the GPU finishes it, so they
    // are freed by timeline value.
    if (!pendingUploads_.empty())
    {
        UploadRelease release{{}, transferCommands, signalValue};
        for (Texture *texture : pendingUploads_)
            release.stagingBuffers.push_back(texture->takeStagingBuffer());
        uploadReleases_.push_back(std::move(release));
        pendingUploads_.clear();
    }
    imageTimelineValues_[imageIndex] = signalValue;
    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;

    // Step 8: hand the image to the presentation engine. It waits for
    // renderFinished on the GPU, then shows the image on screen.
    vk::SwapchainKHR swapchain = swapchain_.handle();
    try
    {
        // eSuboptimalKHR still presents correctly, so it is not treated as
        // an error. Window resizes are reported by the Window class.
        (void)context_.graphicsQueue().presentKHR(
            vk::PresentInfoKHR{renderFinished_[imageIndex], swapchain, imageIndex});
    }
    catch (const vk::OutOfDateKHRError &)
    {
        swapchainOutOfDate_ = true;
    }
}

uint32_t Renderer::recordingThreadCount()
{
    if (const char *value = std::getenv("VULKAN_STUDY_RECORDING_THREADS"))
    {
        int wanted = std::atoi(value);
        if (wanted > 0)
            return std::min(static_cast<uint32_t>(wanted), MAX_RECORDING_THREADS);
    }
    // hardware_concurrency is 0 when the system cannot tell.
    uint32_t cores = std::thread::hardware_concurrency();
    return std::clamp(cores, 1u, MAX_RECORDING_THREADS);
}

void Renderer::createRecordingPools()
{
    vk::Device device = context_.device();
    for (uint32_t slot = 0; slot < MAX_FRAMES_IN_FLIGHT; ++slot)
        for (uint32_t thread = 0; thread < recordingThreads_.threadCount(); ++thread)
        {
            // Transient: the command buffers are recorded once, used for one
            // frame, and thrown away together by resetting the whole pool.
            vk::CommandPool pool = device.createCommandPool(
                vk::CommandPoolCreateInfo{vk::CommandPoolCreateFlagBits::eTransient, context_.graphicsQueueFamily()});
            // Secondary: it cannot be submitted to a queue on its own, only
            // executed from a primary command buffer.
            vk::CommandBuffer buffer = device.allocateCommandBuffers(
                vk::CommandBufferAllocateInfo{pool, vk::CommandBufferLevel::eSecondary, 1}).front();
            std::string where = ", thread " + std::to_string(thread) + ", slot " + std::to_string(slot);
            DebugUtils::setName(device, pool, "Recording pool" + where);
            DebugUtils::setName(device, buffer, "Draw commands" + where);
            recordingPools_[slot].push_back(pool);
            secondaryBuffers_[slot].push_back(buffer);
        }
}

std::vector<std::vector<Renderer::DrawRange>> Renderer::planDrawJobs(uint32_t spriteCount, uint32_t textCount) const
{
    const std::array<float, 4> spriteColor{0.3f, 0.9f, 0.4f, 1.0f};
    const std::array<float, 4> textColor{0.9f, 0.8f, 0.3f, 1.0f};
    std::vector<std::vector<DrawRange>> jobs;
    uint32_t threads = recordingThreads_.threadCount();

    // Sprites are split into equal chunks, one per thread, but only when
    // each chunk has MIN_SPRITES_PER_THREAD or more. A thread is kept for
    // the text if there is more than one.
    if (spriteCount > 0)
    {
        uint32_t spriteThreads = threads - (textCount > 0 && threads > 1 ? 1 : 0);
        uint32_t chunks = std::clamp(spriteCount / MIN_SPRITES_PER_THREAD, 1u, spriteThreads);
        uint32_t first = 0;
        for (uint32_t i = 0; i < chunks; ++i)
        {
            // The remainder goes to the first chunks, one each.
            uint32_t count = spriteCount / chunks + (i < spriteCount % chunks ? 1 : 0);
            std::string label = "Sprites: " + std::to_string(count) + (count == 1 ? " instance" : " instances");
            if (chunks > 1)
                label += " from " + std::to_string(first);
            jobs.push_back({DrawRange{spritePipeline_.get(), first, count, label, spriteColor}});
            first += count;
        }
    }

    // The letters follow the sprites in the instance buffer, so their draw
    // starts at spriteCount. With no thread to spare, the last job records
    // them after its sprites.
    if (textCount > 0)
    {
        DrawRange text{textPipeline_.get(), spriteCount, textCount,
                       "Text: " + std::to_string(textCount) + (textCount == 1 ? " letter" : " letters"), textColor};
        if (jobs.size() < threads)
            jobs.push_back({text});
        else
            jobs.back().push_back(text);
    }
    return jobs;
}

std::vector<vk::CommandBuffer> Renderer::recordDrawJobs(const std::vector<std::vector<DrawRange>> &jobs)
{
    // Throw away the commands this slot recorded last time. That frame is
    // done: step 2 of drawFrame waited for it. This runs before the threads
    // start, so no thread is using the pools.
    vk::Device device = context_.device();
    for (vk::CommandPool pool : recordingPools_[currentFrame_])
        device.resetCommandPool(pool);

    // Job i always runs on thread i (job 0 on this one) and records into
    // the command buffer of pool i, so no pool is ever used by two threads.
    std::vector<vk::CommandBuffer> secondaries;
    std::vector<std::function<void()>> work;
    for (size_t i = 0; i < jobs.size(); ++i)
    {
        vk::CommandBuffer secondary = secondaryBuffers_[currentFrame_][i];
        secondaries.push_back(secondary);
        work.push_back([this, secondary, &ranges = jobs[i]] { recordSecondary(secondary, ranges); });
    }
    recordingThreads_.run(work);
    return secondaries;
}

void Renderer::recordSecondary(vk::CommandBuffer secondary, const std::vector<DrawRange> &ranges) const
{
    // A secondary command buffer that draws inside the primary's rendering
    // must say what it draws into: the same color format and sample count
    // the primary's beginRendering uses. RenderPassContinue marks it as
    // running inside rendering that the primary began.
    vk::Format colorFormat = swapchain_.colorFormat();
    vk::CommandBufferInheritanceRenderingInfo rendering{};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &colorFormat;
    rendering.rasterizationSamples = swapchain_.samples();
    vk::CommandBufferInheritanceInfo inheritance{};
    inheritance.pNext = &rendering;
    secondary.begin(vk::CommandBufferBeginInfo{
        vk::CommandBufferUsageFlagBits::eOneTimeSubmit | vk::CommandBufferUsageFlagBits::eRenderPassContinue,
        &inheritance});

    // A secondary inherits no state from the primary or from other
    // secondaries, so each one binds everything its draws need. Set 0: this
    // slot's camera and instances. Set 1: every texture. The sets stay
    // valid across the pipeline switch because the layouts are compatible.
    vk::Extent2D extent = swapchain_.extent();
    std::array<vk::DescriptorSet, 2> sets{frameDescriptorSets_[currentFrame_], textureDescriptorSet_};
    secondary.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, spritePipeline_->layout(), 0, sets, {});
    secondary.setViewport(0, vk::Viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1});
    secondary.setScissor(0, vk::Rect2D{{0, 0}, extent});
    secondary.bindIndexBuffer(quadIndexBuffer_.handle(), 0, vk::IndexType::eUint32);

    for (const DrawRange &range : ranges)
    {
        DebugUtils::Label label(secondary, range.label, range.labelColor);
        secondary.bindPipeline(vk::PipelineBindPoint::eGraphics, range.pipeline->handle());
        // One draw for the whole range: 6 indices per quad. The vertex
        // shader reads instances[gl_InstanceIndex], which counts from
        // firstInstance.
        secondary.drawIndexed(6, range.count, 0, 0, range.firstInstance);
    }
    secondary.end();
}

void Renderer::recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex, const FrameData &frame,
                                   const std::vector<vk::CommandBuffer> &secondaries)
{
    cmd.begin(vk::CommandBufferBeginInfo{});

    // Labels group commands in RenderDoc's event list. The outer label
    // covers the whole frame; inner ones mark its parts. It is closed with
    // endLabel just before cmd.end(), because a label cannot stay open past
    // the end of a command buffer.
    DebugUtils::beginLabel(cmd, "Frame, swapchain image " + std::to_string(imageIndex),
                           {0.9f, 0.9f, 0.9f, 1.0f});

    recordTextureUploads(cmd);

    // Prepare the swapchain image for color writes. The source stage is
    // color attachment output because that is the stage the submit waits on
    // for imageAvailable. Using the same stage chains the two, so the layout
    // change cannot happen before the presentation engine releases the image.
    imageBarrier(cmd, swapchain_.image(imageIndex), vk::ImageAspectFlagBits::eColor,
                 vk::ImageLayout::eUndefined, vk::ImageLayout::eColorAttachmentOptimal,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, {},
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite);

    // Dynamic Rendering describes the attachments directly. There is only a
    // color attachment: no depth image is needed because sprites are drawn
    // back to front.
    vk::RenderingAttachmentInfo color{};
    color.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
    color.loadOp = vk::AttachmentLoadOp::eClear;
    color.clearValue = vk::ClearValue{vk::ClearColorValue{
        frame.clearColor.r, frame.clearColor.g, frame.clearColor.b, frame.clearColor.a}};
    if (swapchain_.samples() != vk::SampleCountFlagBits::e1)
    {
        // MSAA: draw into the multisampled image. When rendering ends, the
        // GPU resolves it: each pixel's samples are averaged and written to
        // the swapchain image. Edge pixels that a triangle only partly
        // covers get a blend of sprite and background, which is what makes
        // edges smooth. The samples themselves are not needed afterwards,
        // so they are not stored (storeOp don't care).
        //
        // The image is shared by every frame. Its barrier waits for color
        // writes from earlier frames, including the previous resolve, before
        // this frame clears it. Undefined as the old layout is fine because
        // the clear replaces every sample.
        imageBarrier(cmd, swapchain_.msaaImage(), vk::ImageAspectFlagBits::eColor,
                     vk::ImageLayout::eUndefined, vk::ImageLayout::eColorAttachmentOptimal,
                     vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite,
                     vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                     vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite);
        color.imageView = swapchain_.msaaImageView();
        color.storeOp = vk::AttachmentStoreOp::eDontCare;
        color.resolveMode = vk::ResolveModeFlagBits::eAverage;
        color.resolveImageView = swapchain_.imageView(imageIndex);
        color.resolveImageLayout = vk::ImageLayout::eColorAttachmentOptimal;
    }
    else
    {
        color.imageView = swapchain_.imageView(imageIndex);
        color.storeOp = vk::AttachmentStoreOp::eStore;
    }

    // With ContentsSecondaryCommandBuffers, everything drawn inside this
    // rendering comes from secondary command buffers, executed in the order
    // given: sprites before text, so text still blends on top. That order
    // is fixed no matter which thread finished recording first.
    vk::Extent2D extent = swapchain_.extent();
    vk::RenderingFlags renderingFlags =
        secondaries.empty() ? vk::RenderingFlags{} : vk::RenderingFlagBits::eContentsSecondaryCommandBuffers;
    // Inside such a rendering only executeCommands may be recorded, so the
    // label goes around the rendering rather than inside it.
    {
        DebugUtils::Label drawsLabel(cmd, "Draws: " + std::to_string(secondaries.size()) + " secondary " +
                                              (secondaries.size() == 1 ? "command buffer" : "command buffers"),
                                     {0.5f, 0.7f, 1.0f, 1.0f});
        cmd.beginRendering(vk::RenderingInfo{renderingFlags, vk::Rect2D{{0, 0}, extent}, 1, 0, 1, &color});
        if (!secondaries.empty())
            cmd.executeCommands(secondaries);
        cmd.endRendering();
    }

    // Make color writes visible to the presentation engine.
    imageBarrier(cmd, swapchain_.image(imageIndex), vk::ImageAspectFlagBits::eColor,
                 vk::ImageLayout::eColorAttachmentOptimal, vk::ImageLayout::ePresentSrcKHR,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite,
                 vk::PipelineStageFlagBits2::eBottomOfPipe, {});
    DebugUtils::endLabel(cmd);
    cmd.end();
}
