// Renderer runs one frame at a time: wait, acquire, record, submit, present.
// docs/renderer-guide.md sections 4 to 6 explain each step with diagrams.
#include "renderer/Renderer.hpp"

#include "core/FileSystem.hpp"
#include "renderer/DebugUtils.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <iostream>
#include <stdexcept>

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

// Names a texture's image, view and sampler so RenderDoc lists them by file.
void nameTexture(vk::Device device, const Texture &texture, const std::string &name)
{
    DebugUtils::setName(device, texture.image(), "Texture " + name);
    DebugUtils::setName(device, texture.imageView(), "Texture view " + name);
    DebugUtils::setName(device, texture.sampler(), "Sampler " + name);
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

    createDescriptors();

    // A 1x1 white texture for quads without a texture, or whose file failed
    // to load. It is stored under the empty name, always at array index 0.
    const uint32_t whitePixel = 0xFFFFFFFF;
    TextureSlot white{std::make_unique<Texture>(context_, &whitePixel, 1, 1)};
    white.arrayIndex = nextTextureIndex_++;
    writeTextureDescriptor(white.arrayIndex, *white.texture);
    nameTexture(device, *white.texture, "white fallback");
    textures_.emplace("", std::move(white));

    createPipeline();
    createSyncObjects();
    createPerImageResources();

    auto extent = swapchain_.extent();
    std::cout << "Swapchain: " << extent.width << "x" << extent.height << "\n";
}

Renderer::~Renderer()
{
    vk::Device device = context_.device();
    device.waitIdle();
    destroyPerImageResources();
    for (vk::Semaphore semaphore : imageAvailable_)
        device.destroySemaphore(semaphore);
    device.destroySemaphore(timelineSemaphore_);
    device.destroyDescriptorPool(descriptorPool_);
    device.destroyDescriptorSetLayout(textureSetLayout_);
    device.destroyDescriptorSetLayout(frameSetLayout_);
    device.destroyCommandPool(commandPool_);
    // Buffers, textures, pipeline, swapchain and context clean up in their
    // own destructors after this body runs.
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

    // Set 1, only one for the whole program. Binding 0 is an array of
    // MAX_TEXTURES textures. "Partially bound" allows entries that were never
    // written, so textures can be added one at a time as they load.
    vk::DescriptorSetLayoutBinding textureBinding{
        0, vk::DescriptorType::eCombinedImageSampler, MAX_TEXTURES, vk::ShaderStageFlagBits::eFragment};
    vk::DescriptorBindingFlags textureBindingFlags = vk::DescriptorBindingFlagBits::ePartiallyBound;
    vk::DescriptorSetLayoutBindingFlagsCreateInfo textureFlagsInfo{textureBindingFlags};
    vk::DescriptorSetLayoutCreateInfo textureLayoutInfo{{}, textureBinding};
    textureLayoutInfo.pNext = &textureFlagsInfo;
    textureSetLayout_ = device.createDescriptorSetLayout(textureLayoutInfo);
    DebugUtils::setName(device, frameSetLayout_, "Set 0 layout: camera and instances");
    DebugUtils::setName(device, textureSetLayout_, "Set 1 layout: texture array");

    std::array<vk::DescriptorPoolSize, 3> poolSizes{
        vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, MAX_FRAMES_IN_FLIGHT},
        vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, MAX_FRAMES_IN_FLIGHT},
        vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, MAX_TEXTURES}};
    descriptorPool_ = device.createDescriptorPool(
        vk::DescriptorPoolCreateInfo{{}, MAX_FRAMES_IN_FLIGHT + 1, poolSizes});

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
    // Fill one entry of the texture array. This is only called right after a
    // texture upload, and VulkanContext::immediateSubmit waits for the whole
    // queue to go idle, so no submitted frame is still using this set.
    vk::DescriptorImageInfo imageInfo{
        texture.sampler(), texture.imageView(), vk::ImageLayout::eShaderReadOnlyOptimal};
    vk::WriteDescriptorSet write{textureDescriptorSet_, 0, arrayIndex, 1,
                                 vk::DescriptorType::eCombinedImageSampler, &imageInfo};
    context_.device().updateDescriptorSets(write, {});
}

const Renderer::TextureSlot &Renderer::textureSlot(const std::string &name)
{
    auto found = textures_.find(name);
    if (found != textures_.end())
        return found->second;

    // Failed or over-limit entries use array index 0, the white texture,
    // which is square, so their aspect ratio stays 1.
    TextureSlot slot{};
    if (nextTextureIndex_ >= MAX_TEXTURES)
    {
        std::cerr << "Texture limit of " << MAX_TEXTURES << " reached, drawing \"" << name << "\" white\n";
    }
    else
    {
        try
        {
            slot.texture = std::make_unique<Texture>(context_, FileSystem::assetPath(name));
            slot.arrayIndex = nextTextureIndex_++;
            writeTextureDescriptor(slot.arrayIndex, *slot.texture);
            nameTexture(context_.device(), *slot.texture, name);
            slot.aspectRatio = static_cast<float>(slot.texture->width()) /
                               static_cast<float>(slot.texture->height());
        }
        catch (const std::exception &e)
        {
            // A missing image should not crash the game. Warn once and
            // remember the failure so the file is not retried every frame.
            std::cerr << e.what() << ", drawing it white\n";
            slot = TextureSlot{};
        }
    }
    // References to unordered_map elements stay valid when the map grows,
    // so callers may keep this reference for the rest of the frame.
    return textures_.emplace(name, std::move(slot)).first->second;
}

void Renderer::preloadTexture(const std::string &name)
{
    textureSlot(name);
}

void Renderer::createPipeline()
{
    PipelineConfig config{};
    config.vertexShader = FileSystem::shaderPath("triangle.vert.spv");
    config.fragmentShader = FileSystem::shaderPath("triangle.frag.spv");
    config.colorFormat = swapchain_.colorFormat();
    config.descriptorSetLayouts = {frameSetLayout_, textureSetLayout_};
    // Quads are 2D sprites that may have transparent pixels. They blend with
    // what is behind them and are drawn back to front in FrameData order.
    // Instances are drawn in instance order, so the order is kept.
    config.alphaBlend = true;
    // Size the shader's texture array from the same constant the descriptor
    // layout uses, so the two always match.
    config.specializationConstants = {{MAX_TEXTURES_CONSTANT_ID, MAX_TEXTURES}};
    config.debugName = "Sprite pipeline";
    pipeline_ = std::make_unique<Pipeline>(context_.device(), config);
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
    if (swapchain_.colorFormat() != pipeline_->colorFormat())
        createPipeline();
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
    // loaded here, before this frame's GPU work starts.
    instances_.clear();
    instances_.reserve(frame.quads.size());
    for (const QuadDraw &quad : frame.quads)
    {
        const TextureSlot &texture = textureSlot(quad.texture);
        InstanceData instance{};
        // The shader's quad is a unit square. Widen or narrow it to the
        // image's proportions so pictures are not squashed. This scale is
        // applied first, in the quad's own space, so rotation and the
        // entity's scale act on the correctly shaped sprite.
        instance.model = glm::scale(quad.model, glm::vec3(texture.aspectRatio, 1.0f, 1.0f));
        instance.textureIndex = texture.arrayIndex;
        instances_.push_back(instance);
    }
    uint32_t instanceCount = static_cast<uint32_t>(instances_.size());

    vk::Device device = context_.device();

    // Step 2: wait until the GPU finished the last frame that used this
    // frame slot, so its buffers and acquire semaphore are free again.
    if (frameTimelineValues_[currentFrame_] != 0)
    {
        if (device.waitSemaphores(vk::SemaphoreWaitInfo{{}, timelineSemaphore_, frameTimelineValues_[currentFrame_]}, UINT64_MAX) != vk::Result::eSuccess)
            throw std::runtime_error("Failed to wait for frame timeline value");
    }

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
    vk::CommandBuffer cmd = commandBuffers_[imageIndex];
    cmd.reset();
    recordCommandBuffer(cmd, imageIndex, frame, instanceCount);

    // Step 7: submit. The GPU waits for imageAvailable before writing color,
    // then signals renderFinished for presentation and the next timeline
    // value so the CPU can later tell when this frame is done.
    uint64_t signalValue = ++nextTimelineValue_;
    vk::SemaphoreSubmitInfo wait{imageAvailable_[currentFrame_], 0, vk::PipelineStageFlagBits2::eColorAttachmentOutput};
    vk::CommandBufferSubmitInfo command{cmd};
    std::array<vk::SemaphoreSubmitInfo, 2> signals{
        vk::SemaphoreSubmitInfo{renderFinished_[imageIndex], 0, vk::PipelineStageFlagBits2::eAllGraphics},
        vk::SemaphoreSubmitInfo{timelineSemaphore_, signalValue, vk::PipelineStageFlagBits2::eAllGraphics}};
    context_.graphicsQueue().submit2(vk::SubmitInfo2{{}, wait, command, signals});
    // Remember which timeline value marks the end of this frame, for both
    // the slot and the image, then move on to the other slot.
    frameTimelineValues_[currentFrame_] = signalValue;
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

void Renderer::recordCommandBuffer(vk::CommandBuffer cmd, uint32_t imageIndex, const FrameData &frame,
                                   uint32_t instanceCount)
{
    cmd.begin(vk::CommandBufferBeginInfo{});

    // Labels group commands in RenderDoc's event list. The outer label
    // covers the whole frame; inner ones mark its parts. It is closed with
    // endLabel just before cmd.end(), because a label cannot stay open past
    // the end of a command buffer.
    DebugUtils::beginLabel(cmd, "Frame, swapchain image " + std::to_string(imageIndex),
                           {0.9f, 0.9f, 0.9f, 1.0f});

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
    color.imageView = swapchain_.imageView(imageIndex);
    color.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
    color.loadOp = vk::AttachmentLoadOp::eClear;
    color.storeOp = vk::AttachmentStoreOp::eStore;
    color.clearValue = vk::ClearValue{vk::ClearColorValue{
        frame.clearColor.r, frame.clearColor.g, frame.clearColor.b, frame.clearColor.a}};

    vk::Extent2D extent = swapchain_.extent();
    cmd.beginRendering(vk::RenderingInfo{{}, vk::Rect2D{{0, 0}, extent}, 1, 0, 1, &color});

    if (instanceCount > 0)
    {
        DebugUtils::Label spritesLabel(cmd, "Sprites: " + std::to_string(instanceCount) +
                                                (instanceCount == 1 ? " instance" : " instances"),
                                       {0.3f, 0.9f, 0.4f, 1.0f});
        cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline_->handle());
        // Set 0: this slot's camera and instances. Set 1: every texture.
        std::array<vk::DescriptorSet, 2> sets{frameDescriptorSets_[currentFrame_], textureDescriptorSet_};
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_->layout(), 0, sets, {});
        cmd.setViewport(0, vk::Viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1});
        cmd.setScissor(0, vk::Rect2D{{0, 0}, extent});
        cmd.bindIndexBuffer(quadIndexBuffer_.handle(), 0, vk::IndexType::eUint32);

        // One draw call for every quad: 6 indices per quad, instanceCount
        // quads. The vertex shader reads instances[gl_InstanceIndex], and
        // instances are processed in order, so later quads still blend on
        // top of earlier ones.
        cmd.drawIndexed(6, instanceCount, 0, 0, 0);
    }
    cmd.endRendering();

    // Make color writes visible to the presentation engine.
    imageBarrier(cmd, swapchain_.image(imageIndex), vk::ImageAspectFlagBits::eColor,
                 vk::ImageLayout::eColorAttachmentOptimal, vk::ImageLayout::ePresentSrcKHR,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite,
                 vk::PipelineStageFlagBits2::eBottomOfPipe, {});
    DebugUtils::endLabel(cmd);
    cmd.end();
}
