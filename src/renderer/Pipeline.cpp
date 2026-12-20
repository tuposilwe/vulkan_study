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
    vk::PipelineColorBlendAttachmentState blendAttachment{
        false, vk::BlendFactor::eZero, vk::BlendFactor::eZero,
        vk::BlendOp::eAdd, vk::BlendFactor::eZero, vk::BlendFactor::eZero,
        vk::BlendOp::eAdd, vk::ColorComponentFlags{0xF}};
    vk::PipelineColorBlendStateCreateInfo blending{{}, false, vk::LogicOp::eCopy, 1, &blendAttachment};
    // Viewport and scissor are set per frame, so a resize does not need a
    // new pipeline.
    std::array<vk::DynamicState, 2> dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    vk::PipelineDynamicStateCreateInfo dynamicState{{}, dynamicStates};
    // Enable the depth test so closer fragments hide fragments behind them.
    vk::PipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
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
