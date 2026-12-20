// Pipeline bundles every fixed setting the GPU needs to draw: shaders,
// primitive type, rasterizer, depth test, blending and attachment formats.
// Building one is slow, so it is done once at startup, not per frame.
#include "renderer/Pipeline.hpp"

#include "core/FileSystem.hpp"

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
    std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
        vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eVertex, vert, "main"},
        vk::PipelineShaderStageCreateInfo{{}, vk::ShaderStageFlagBits::eFragment, frag, "main"}};

    // The vertex shader generates quad corners from gl_VertexIndex, so no
    // vertex buffer or vertex-input binding is needed yet.
    vk::PipelineVertexInputStateCreateInfo vertexInput{};
    vk::PipelineInputAssemblyStateCreateInfo inputAssembly{{}, vk::PrimitiveTopology::eTriangleList};
    vk::PipelineViewportStateCreateInfo viewportState{{}, 1, nullptr, 1, nullptr};
    vk::PipelineRasterizationStateCreateInfo rasterizer{
        {}, false, false, vk::PolygonMode::eFill, vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise, false, 0, 0, 0, 1.0f};
    vk::PipelineMultisampleStateCreateInfo multisampling{{}, vk::SampleCountFlagBits::e1};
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
    // The depth test lets closer fragments hide fragments behind them, no
    // matter the draw order. It does not work for transparent pixels: a
    // see-through pixel would still write depth and hide what is drawn behind
    // it later. Pipelines that blend usually turn it off and sort instead.
    vk::PipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.depthTestEnable = config.depthTest;
    depthStencil.depthWriteEnable = config.depthTest;
    depthStencil.depthCompareOp = vk::CompareOp::eLess;
    // Dynamic Rendering replaces a traditional render pass and framebuffer.
    vk::PipelineRenderingCreateInfo rendering{{}, 1, &config.colorFormat, config.depthFormat};

    vk::GraphicsPipelineCreateInfo info{
        {}, stages, &vertexInput, &inputAssembly, nullptr, &viewportState,
        &rasterizer, &multisampling, &depthStencil, &blending, &dynamicState,
        layout_, {}, 0};
    info.pNext = &rendering;
    pipeline_ = device_.createGraphicsPipeline({}, info).value;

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
