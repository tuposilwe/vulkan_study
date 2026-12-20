#pragma once

#include "renderer/VulkanCommon.hpp"

#include <filesystem>
#include <vector>

// Everything needed to build one graphics pipeline.
struct PipelineConfig
{
    std::filesystem::path vertexShader;
    std::filesystem::path fragmentShader;
    vk::Format colorFormat = vk::Format::eUndefined;
    vk::Format depthFormat = vk::Format::eUndefined;
    // Layouts in set-number order: element 0 is set 0, and so on.
    std::vector<vk::DescriptorSetLayout> descriptorSetLayouts;
    // Push constants are small per-draw values, such as an object's transform.
    uint32_t pushConstantSize = 0;
    vk::ShaderStageFlags pushConstantStages{};
    // Mix each new pixel with what is already on screen using its alpha, so
    // transparent parts of an image show what is behind them.
    bool alphaBlend = false;
    // Compare against the depth image and skip pixels behind closer ones.
    // 2D sprites turn this off and rely on draw order instead.
    bool depthTest = true;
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
