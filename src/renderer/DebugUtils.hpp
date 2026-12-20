#pragma once

#include "renderer/VulkanCommon.hpp"

#include <array>
#include <cstdint>
#include <string>

// Names and labels for debugging tools such as RenderDoc and the validation
// layer, using the VK_EXT_debug_utils extension.
//
// - setName gives a Vulkan object a readable name, so RenderDoc shows
//   "Texture textures/krita.jfif" instead of "Image 42", and validation
//   errors mention the name.
// - Label marks a section of a command buffer, which RenderDoc shows as a
//   folder in its event list.
//
// Everything here does nothing if the extension is not enabled, so it is
// safe to call in any build. See docs/debugging.md.
namespace DebugUtils
{
// Loads the extension's functions. VulkanContext calls this once after
// creating the device.
void init(vk::Instance instance, vk::Device device);
bool enabled();

void setObjectName(vk::Device device, vk::ObjectType type, uint64_t handle, const std::string &name);

// Names any Vulkan-Hpp handle, for example setName(device, image, "Player").
template <typename Handle>
void setName(vk::Device device, Handle handle, const std::string &name)
{
    if (!enabled() || !handle)
        return;
    static_assert(sizeof(void *) == sizeof(uint64_t), "Handle conversion assumes a 64-bit build");
    // Every Vulkan-Hpp handle knows its object type and its C handle type.
    auto raw = static_cast<typename Handle::CType>(handle);
    setObjectName(device, Handle::objectType, reinterpret_cast<uint64_t>(raw), name);
}

void beginLabel(vk::CommandBuffer cmd, const std::string &name, const std::array<float, 4> &color);
void endLabel(vk::CommandBuffer cmd);

// Opens a label in the constructor and closes it in the destructor, so a
// section can never be left open by mistake.
class Label
{
public:
    Label(vk::CommandBuffer cmd, const std::string &name,
          const std::array<float, 4> &color = {0.5f, 0.5f, 0.5f, 1.0f})
        : cmd_(cmd)
    {
        beginLabel(cmd_, name, color);
    }
    ~Label() { endLabel(cmd_); }

    Label(const Label &) = delete;
    Label &operator=(const Label &) = delete;

private:
    vk::CommandBuffer cmd_;
};
} // namespace DebugUtils
