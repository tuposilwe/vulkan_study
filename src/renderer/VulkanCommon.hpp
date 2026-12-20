#pragma once

// Every renderer file includes Vulkan through this header so the include
// order stays correct: Vulkan first, then VMA.
#include <vulkan/vulkan.hpp>
#include <vma/vk_mem_alloc.h>
