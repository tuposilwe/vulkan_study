// Pipeline bundles every fixed setting the GPU needs to draw: shaders,
// primitive type, rasterizer, blending and the attachment format.
// Building one is slow, so it is done once at startup, not per frame.
#include "renderer/Pipeline.hpp"

#include "core/FileSystem.hpp"
#include "renderer/DebugUtils.hpp"

#include <array>

namespace
{
vk::ShaderModule loadShaderModule(vk::Device device, const std::filesystem::path &path)
{
    std::vector<char> code = FileSystem::readBinaryFile(path);
    return device.createShaderModule(vk::ShaderModuleCreateInfo{
        {}, code.size(), reinterpret_cast<const uint32_t *>(code.data())});
}
} // namespace

Pipeline::Pipeline(vk::Device device, const PipelineConfig &config)
    : device_(device), colorFormat_(config.colorFormat)
{
    vk::PushConstantRange pushConstantRange{config.pushConstantStages, 0, config.pushConstantSize};
    vk::PipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.setLayoutCount = static_cast<uint32_t>(config.descriptorSetLayouts.size());
    layoutInfo.pSetLayouts = config.descriptorSetLayouts.data();
    layoutInfo.pushConstantRangeCount = config.pushConstantSize > 0 ? 1u : 0u;
    layoutInfo.pPushConstantRanges = &pushConstantRange;
    layout_ = device_.createPipelineLayout(layoutInfo);

    vk::ShaderModule vert = loadShaderModule(device_, config.vertexShader);
    vk::ShaderModule frag = loadShaderModule(device_, config.fragmentShader);

    // Specialization: each map entry says "constant_id N is 4 bytes at this
    // offset in the data block". The driver bakes the values into the
    // compiled shader, so they cost nothing at draw time.
    std::vector<vk::SpecializationMapEntry> specEntries;
    std::vector<uint32_t> specData;
    for (const SpecializationConstant &constant : config.specializationConstants)
    {
        specEntries.push_back(vk::SpecializationMapEntry{
            constant.id, static_cast<uint32_t>(specData.size() * sizeof(uint32_t)), sizeof(uint32_t)});
        specData.push_back(constant.value);
    }
    vk::SpecializationInfo specInfo{
        static_cast<uint32_t>(specEntries.size()), specEntries.data(),
        specData.size() * sizeof(uint32_t), specData.data()};
    const vk::SpecializationInfo *specialization = specEntries.empty() ? nullptr : &specInfo;

    std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
        vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eVertex, vert, "main", specialization},
        vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eFragment, frag, "main", specialization}};

    // The vertex shader generates quad corners from gl_VertexIndex, so no
    // vertex buffer or vertex-input binding is needed yet.
    vk::PipelineVertexInputStateCreateInfo vertexInput{};
    vk::PipelineInputAssemblyStateCreateInfo inputAssembly{{}, vk::PrimitiveTopology::eTriangleList};
    vk::PipelineViewportStateCreateInfo viewportState{{}, 1, nullptr, 1, nullptr};
    vk::PipelineRasterizationStateCreateInfo rasterizer{
        {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise, false, 0, 0, 0, 1.0f};
    // With MSAA the rasterizer tests coverage at several points per pixel,
    // so a triangle edge that covers 2 of 4 samples gives a half-covered
    // pixel. The fragment shader still runs once per pixel; its color is
    // stored in every covered sample.
    vk::PipelineMultisampleStateCreateInfo multisampling{{}, config.samples};
    // Blending decides how a new pixel (source) combines with the pixel
    // already in the image (destination). Standard alpha blending is:
    //
    //   color = source.rgb * source.a + destination.rgb * (1 - source.a)
    //   alpha = source.a           + destination.a   * (1 - source.a)
    //
    // So alpha 1 replaces the old pixel, alpha 0 keeps it, and values in
    // between mix the two. With blending off the new pixel always replaces it.
    vk::PipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.blendEnable = config.alphaBlend;
    blendAttachment.srcColorBlendFactor = vk::BlendFactor::eSrcAlpha;
    blendAttachment.dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
    blendAttachment.colorBlendOp = vk::BlendOp::eAdd;
    blendAttachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
    blendAttachment.dstAlphaBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
    blendAttachment.alphaBlendOp = vk::BlendOp::eAdd;
    blendAttachment.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                                     vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    vk::PipelineColorBlendStateCreateInfo blending{{}, false, vk::LogicOp::eCopy, 1, &blendAttachment};
    // Viewport and scissor are set per frame, so a resize does not need a
    // new pipeline.
    std::array<vk::DynamicState, 2> dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    vk::PipelineDynamicStateCreateInfo dynamicState{{}, dynamicStates};
    // There is no depth attachment and no depth test. Sprites are drawn back
    // to front in FrameData order, so later sprites cover earlier ones. A
    // depth test would also break transparency: a see-through pixel would
    // still write depth and hide whatever is drawn behind it afterwards.
    // Dynamic Rendering replaces a traditional render pass and framebuffer.
    vk::PipelineRenderingCreateInfo rendering{{}, 1, &config.colorFormat};

    vk::GraphicsPipelineCreateInfo info{
        {}, stages, &vertexInput, &inputAssembly, nullptr, &viewportState,
        &rasterizer, &multisampling, nullptr, &blending, &dynamicState,
        layout_, {}, 0};
    info.pNext = &rendering;
    pipeline_ = device_.createGraphicsPipeline({}, info).value;
    DebugUtils::setName(device_, pipeline_, config.debugName);
    DebugUtils::setName(device_, layout_, config.debugName + " layout");

    // The pipeline keeps its own compiled copy of the shaders, so the
    // modules are no longer needed.
    device_.destroyShaderModule(frag);
    device_.destroyShaderModule(vert);
}

Pipeline::~Pipeline()
{
    if (pipeline_)
        device_.destroyPipeline(pipeline_);
    if (layout_)
        device_.destroyPipelineLayout(layout_);
}
