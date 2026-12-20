// Loads the VK_EXT_debug_utils functions at runtime. The Vulkan loader only
// exports core functions directly, so extension functions must be looked up
// by name with vkGetInstanceProcAddr.
#include "renderer/DebugUtils.hpp"

namespace DebugUtils
{
namespace
{
PFN_vkSetDebugUtilsObjectNameEXT setObjectNameFn = nullptr;
PFN_vkCmdBeginDebugUtilsLabelEXT beginLabelFn = nullptr;
PFN_vkCmdEndDebugUtilsLabelEXT endLabelFn = nullptr;
} // namespace

void init(vk::Instance instance, vk::Device)
{
    VkInstance raw = static_cast<VkInstance>(instance);
    // These return null when the extension is not enabled on the instance.
    // It is enabled whenever the debug messenger is, in VulkanContext.
    setObjectNameFn = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetInstanceProcAddr(raw, "vkSetDebugUtilsObjectNameEXT"));
    beginLabelFn = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
        vkGetInstanceProcAddr(raw, "vkCmdBeginDebugUtilsLabelEXT"));
    endLabelFn = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
        vkGetInstanceProcAddr(raw, "vkCmdEndDebugUtilsLabelEXT"));
}

bool enabled()
{
    return setObjectNameFn != nullptr;
}

void setObjectName(vk::Device device, vk::ObjectType type, uint64_t handle, const std::string &name)
{
    if (!setObjectNameFn)
        return;
    VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = static_cast<VkObjectType>(type);
    info.objectHandle = handle;
    info.pObjectName = name.c_str();
    setObjectNameFn(static_cast<VkDevice>(device), &info);
}

void beginLabel(vk::CommandBuffer cmd, const std::string &name, const std::array<float, 4> &color)
{
    if (!beginLabelFn)
        return;
    VkDebugUtilsLabelEXT label{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
    label.pLabelName = name.c_str();
    for (int i = 0; i < 4; ++i)
        label.color[i] = color[i];
    beginLabelFn(static_cast<VkCommandBuffer>(cmd), &label);
}

void endLabel(vk::CommandBuffer cmd)
{
    if (endLabelFn)
        endLabelFn(static_cast<VkCommandBuffer>(cmd));
}
} // namespace DebugUtils
