#pragma once

#include "renderer/VulkanCommon.hpp"

#include <filesystem>
#include <string>
#include <vector>

// A value that fills in a "layout(constant_id = N) const uint" in a shader
// when the pipeline is built. This lets C++ decide numbers the shader uses,
// such as an array size, so the two can never disagree.
struct SpecializationConstant
{
    uint32_t id = 0;
    uint32_t value = 0;
};

// Everything needed to build one graphics pipeline.
struct PipelineConfig
{
    std::filesystem::path vertexShader;
    std::filesystem::path fragmentShader;
    vk::Format colorFormat = vk::Format::eUndefined;
    // Must match the samples of the color attachment it draws into.
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;
    // Layouts in set-number order: element 0 is set 0, and so on.
    std::vector<vk::DescriptorSetLayout> descriptorSetLayouts;
    // Push constants are small per-draw values, such as an object's transform.
    uint32_t pushConstantSize = 0;
    vk::ShaderStageFlags pushConstantStages{};
    // Mix each new pixel with what is already on screen using its alpha, so
    // transparent parts of an image show what is behind them.
    bool alphaBlend = false;
    // Given to both shader stages. A stage ignores ids it does not declare.
    std::vector<SpecializationConstant> specializationConstants;
    // Shown in RenderDoc and validation messages.
    std::string debugName = "Pipeline";
};

// A graphics pipeline and its layout, built for Dynamic Rendering.
class Pipeline
{
public:
    Pipeline(vk::Device device, const PipelineConfig &config);
    ~Pipeline();

    Pipeline(const Pipeline &) = delete;
    Pipeline &operator=(const Pipeline &) = delete;

    vk::Pipeline handle() const { return pipeline_; }
    vk::PipelineLayout layout() const { return layout_; }
    vk::Format colorFormat() const { return colorFormat_; }

private:
    vk::Device device_{};
    vk::PipelineLayout layout_{};
    vk::Pipeline pipeline_{};
    vk::Format colorFormat_ = vk::Format::eUndefined;
};
