// Renderer runs one frame at a time: wait, acquire, record, submit, present.
// docs/renderer-guide.md sections 4 to 6 explain each step with diagrams.
#include "renderer/Renderer.hpp"

#include "core/FileSystem.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <iostream>
#include <stdexcept>

namespace
{
// Matches the CameraUniform block in shaders/triangle.vert.
struct CameraUniform
{
    glm::mat4 viewProjection;
};

// Matches the PushConstants block in shaders/triangle.vert.
struct QuadPushConstants
{
    glm::mat4 model;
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
} // namespace

Renderer::Renderer(const Window &window)
    : context_(window), swapchain_(context_)
{
    vk::Device device = context_.device();
    commandPool_ = device.createCommandPool(vk::CommandPoolCreateInfo{
        vk::CommandPoolCreateFlagBits::eResetCommandBuffer, context_.graphicsQueueFamily()});

    // The quad has four corners. The index buffer reuses them to form two
    // triangles without duplicating any vertex positions.
    constexpr std::array<uint32_t, 6> indices{0, 1, 2, 0, 2, 3};
    quadIndexBuffer_ = Buffer::createDeviceLocal(context_, indices.data(), sizeof(indices),
                                                 vk::BufferUsageFlagBits::eIndexBuffer);

    createDescriptors();

    // A 1x1 white texture for quads without a texture, or whose file failed
    // to load. It is stored under the empty name.
    const uint32_t whitePixel = 0xFFFFFFFF;
    TextureSlot white{std::make_unique<Texture>(context_, &whitePixel, 1, 1)};
    white.descriptorSet = createTextureDescriptor(*white.texture);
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
    device.destroyDescriptorSetLayout(cameraSetLayout_);
    device.destroyCommandPool(commandPool_);
    // Buffers, textures, pipeline, swapchain and context clean up in their
    // own destructors after this body runs.
}

void Renderer::createDescriptors()
{
    vk::Device device = context_.device();

    // Set 0, binding 0: camera matrix for the vertex shader.
    vk::DescriptorSetLayoutBinding cameraBinding{
        0, vk::DescriptorType::eUniformBuffer, 1, vk::ShaderStageFlagBits::eVertex};
    cameraSetLayout_ = device.createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo{{}, cameraBinding});

    // Set 1, binding 0: texture and sampler for the fragment shader. Each
    // texture gets its own set, and the right one is bound before each draw.
    vk::DescriptorSetLayoutBinding textureBinding{
        0, vk::DescriptorType::eCombinedImageSampler, 1, vk::ShaderStageFlagBits::eFragment};
    textureSetLayout_ = device.createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo{{}, textureBinding});

    std::array<vk::DescriptorPoolSize, 2> poolSizes{
        vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, MAX_FRAMES_IN_FLIGHT},
        vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, MAX_TEXTURES}};
    descriptorPool_ = device.createDescriptorPool(
        vk::DescriptorPoolCreateInfo{{}, MAX_FRAMES_IN_FLIGHT + MAX_TEXTURES, poolSizes});

    // Each frame slot has its own camera buffer, so the CPU can update one
    // while the GPU still reads the other.
    std::array<vk::DescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> layouts;
    layouts.fill(cameraSetLayout_);
    auto sets = device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo{descriptorPool_, layouts});

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    {
        cameraDescriptorSets_[i] = sets[i];
        cameraBuffers_[i] = Buffer(context_.allocator(), sizeof(CameraUniform),
                                   vk::BufferUsageFlagBits::eUniformBuffer, true);

        vk::DescriptorBufferInfo bufferInfo{cameraBuffers_[i].handle(), 0, sizeof(CameraUniform)};
        vk::WriteDescriptorSet write{sets[i], 0, 0, 1, vk::DescriptorType::eUniformBuffer, nullptr, &bufferInfo};
        device.updateDescriptorSets(write, {});
    }
}

vk::DescriptorSet Renderer::createTextureDescriptor(const Texture &texture)
{
    vk::Device device = context_.device();
    vk::DescriptorSet set = device.allocateDescriptorSets(
        vk::DescriptorSetAllocateInfo{descriptorPool_, textureSetLayout_})[0];
    vk::DescriptorImageInfo imageInfo{
        texture.sampler(), texture.imageView(), vk::ImageLayout::eShaderReadOnlyOptimal};
    vk::WriteDescriptorSet write{set, 0, 0, 1, vk::DescriptorType::eCombinedImageSampler, &imageInfo};
    device.updateDescriptorSets(write, {});
    return set;
}

const Renderer::TextureSlot &Renderer::textureSlot(const std::string &name)
{
    auto found = textures_.find(name);
    if (found != textures_.end())
        return found->second;

    // Failed or over-limit entries fall back to the white texture, which is
    // square, so their aspect ratio stays 1.
    TextureSlot slot{};
    if (textures_.size() >= MAX_TEXTURES)
    {
        std::cerr << "Texture limit of " << MAX_TEXTURES << " reached, drawing \"" << name << "\" white\n";
        slot.descriptorSet = textures_.at("").descriptorSet;
    }
    else
    {
        try
        {
            slot.texture = std::make_unique<Texture>(context_, FileSystem::assetPath(name));
            slot.descriptorSet = createTextureDescriptor(*slot.texture);
            slot.aspectRatio = static_cast<float>(slot.texture->width()) /
                               static_cast<float>(slot.texture->height());
        }
        catch (const std::exception &e)
        {
            // A missing image should not crash the game. Warn once and
            // remember the failure so the file is not retried every frame.
            std::cerr << e.what() << ", drawing it white\n";
            slot.texture.reset();
            slot.descriptorSet = textures_.at("").descriptorSet;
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
    config.depthFormat = swapchain_.depthFormat();
    config.descriptorSetLayouts = {cameraSetLayout_, textureSetLayout_};
    config.pushConstantSize = sizeof(QuadPushConstants);
    config.pushConstantStages = vk::ShaderStageFlagBits::eVertex;
    // Quads are 2D sprites that may have transparent pixels. They blend with
    // what is behind them and are drawn back to front in FrameData order, so
    // the depth test is off. The depth image stays for future 3D pipelines.
    config.alphaBlend = true;
    config.depthTest = false;
    pipeline_ = std::make_unique<Pipeline>(context_.device(), config);
}

void Renderer::createSyncObjects()
{
    // Timeline semaphore values track internal GPU progress. Binary
    // semaphores connect acquire/present operations to the window system.
    vk::Device device = context_.device();
    vk::SemaphoreTypeCreateInfo timelineInfo{vk::SemaphoreType::eTimeline, 0};
    timelineSemaphore_ = device.createSemaphore(vk::SemaphoreCreateInfo{{}, &timelineInfo});
    for (vk::Semaphore &semaphore : imageAvailable_)
        semaphore = device.createSemaphore(vk::SemaphoreCreateInfo{});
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
    for (vk::Semaphore &semaphore : renderFinished_)
        semaphore = device.createSemaphore(vk::SemaphoreCreateInfo{});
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

    // Step 1: look up every texture first. A texture used for the first time is
    // loaded here, before this frame's GPU work starts.
    std::vector<const TextureSlot *> quadTextures;
    quadTextures.reserve(frame.quads.size());
    for (const QuadDraw &quad : frame.quads)
        quadTextures.push_back(&textureSlot(quad.texture));

    vk::Device device = context_.device();

    // Step 2: wait until the GPU finished the last frame that used this
    // frame slot, so its camera buffer and acquire semaphore are free again.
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

    // Step 5: the GPU has finished with this frame slot, so its camera
    // buffer can be overwritten.
    CameraUniform camera{frame.viewProjection};
    cameraBuffers_[currentFrame_].write(&camera, sizeof(camera));

    // Step 6: record this frame's commands into the image's command buffer.
    vk::CommandBuffer cmd = commandBuffers_[imageIndex];
    cmd.reset();
    recordCommandBuffer(cmd, imageIndex, frame, quadTextures);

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
                                   const std::vector<const TextureSlot *> &quadTextures)
{
    cmd.begin(vk::CommandBufferBeginInfo{});

    // Prepare the swapchain image for color writes. The source stage is
    // color attachment output because that is the stage the submit waits on
    // for imageAvailable. Using the same stage chains the two, so the layout
    // change cannot happen before the presentation engine releases the image.
    imageBarrier(cmd, swapchain_.image(imageIndex), vk::ImageAspectFlagBits::eColor,
                 vk::ImageLayout::eUndefined, vk::ImageLayout::eColorAttachmentOptimal,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, {},
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite);

    // Prepare the depth image. There is only one depth image, shared by every
    // frame in flight, so this barrier also waits for the previous frame's
    // depth tests to finish before this frame clears and reuses it.
    const vk::PipelineStageFlags2 depthStages =
        vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests;
    imageBarrier(cmd, swapchain_.depthImage(), vk::ImageAspectFlagBits::eDepth,
                 vk::ImageLayout::eUndefined, vk::ImageLayout::eDepthStencilAttachmentOptimal,
                 depthStages, vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                 depthStages, vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite);

    // Dynamic Rendering describes the attachments directly.
    vk::RenderingAttachmentInfo color{};
    color.imageView = swapchain_.imageView(imageIndex);
    color.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
    color.loadOp = vk::AttachmentLoadOp::eClear;
    color.storeOp = vk::AttachmentStoreOp::eStore;
    color.clearValue = vk::ClearValue{vk::ClearColorValue{
        frame.clearColor.r, frame.clearColor.g, frame.clearColor.b, frame.clearColor.a}};
    // Clear depth to 1.0, the farthest value with the eLess comparison.
    vk::RenderingAttachmentInfo depth{};
    depth.imageView = swapchain_.depthImageView();
    depth.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
    depth.loadOp = vk::AttachmentLoadOp::eClear;
    depth.storeOp = vk::AttachmentStoreOp::eDontCare;
    depth.clearValue = vk::ClearValue{vk::ClearDepthStencilValue{1.0f, 0}};

    vk::Extent2D extent = swapchain_.extent();
    cmd.beginRendering(vk::RenderingInfo{{}, vk::Rect2D{{0, 0}, extent}, 1, 0, 1, &color, &depth});
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline_->handle());
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_->layout(), 0, cameraDescriptorSets_[currentFrame_], {});
    cmd.setViewport(0, vk::Viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1});
    cmd.setScissor(0, vk::Rect2D{{0, 0}, extent});
    cmd.bindIndexBuffer(quadIndexBuffer_.handle(), 0, vk::IndexType::eUint32);

    // Each quad gets its own model matrix through a push constant, then the
    // same six indices draw it as two triangles.
    vk::DescriptorSet boundTexture{};
    for (size_t i = 0; i < frame.quads.size(); ++i)
    {
        const TextureSlot &texture = *quadTextures[i];

        // Rebind set 1 only when the texture changes between quads.
        if (texture.descriptorSet != boundTexture)
        {
            boundTexture = texture.descriptorSet;
            cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_->layout(), 1, boundTexture, {});
        }

        // The shader's quad is a unit square. Widen or narrow it to the
        // image's proportions so pictures are not squashed. This scale is
        // applied first, in the quad's own space, so rotation and the
        // entity's scale act on the correctly shaped sprite.
        glm::mat4 model = glm::scale(frame.quads[i].model, glm::vec3(texture.aspectRatio, 1.0f, 1.0f));
        QuadPushConstants push{model};
        cmd.pushConstants<QuadPushConstants>(pipeline_->layout(), vk::ShaderStageFlagBits::eVertex, 0, push);
        cmd.drawIndexed(6, 1, 0, 0, 0);
    }
    cmd.endRendering();

    // Make color writes visible to the presentation engine.
    imageBarrier(cmd, swapchain_.image(imageIndex), vk::ImageAspectFlagBits::eColor,
                 vk::ImageLayout::eColorAttachmentOptimal, vk::ImageLayout::ePresentSrcKHR,
                 vk::PipelineStageFlagBits2::eColorAttachmentOutput, vk::AccessFlagBits2::eColorAttachmentWrite,
                 vk::PipelineStageFlagBits2::eBottomOfPipe, {});
    cmd.end();
}
