#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

class VulkanApp
{
public:
    void run()
    {
        initWindow();
        initVulkan();

        while (!glfwWindowShouldClose(window))
            glfwPollEvents();

        cleanup();
    }

private:
    const std::vector<const char *> validationLayers = {
        "VK_LAYER_KHRONOS_validation"};

    GLFWwindow *window = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> swapchainImages;
    VkFormat swapchainImageFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchainExtent{};
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = 0;

    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
        VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT *callbackData,
        void *userData)
    {
        (void)messageSeverity;
        (void)messageType;
        (void)userData;
        std::cerr << "Validation layer: " << callbackData->pMessage << '\n';
        return VK_FALSE;
    }

    VkDebugUtilsMessengerCreateInfoEXT makeDebugMessengerInfo()
    {
        VkDebugUtilsMessengerCreateInfoEXT createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        createInfo.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        createInfo.messageType =
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        createInfo.pfnUserCallback = debugCallback;
        return createInfo;
    }

    void initWindow()
    {
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        window = glfwCreateWindow(1280, 720, "Vulkan Engine", nullptr, nullptr);
        if (!window)
            throw std::runtime_error("Window creation failed");
    }

    // Set up Vulkan in dependency order: instance, debug messenger, GPU, then device.
    void initVulkan()
    {
        createInstance();
        setupDebugMessenger();
        createSurface();
        selectPhysicalDevice();
        createLogicalDevice();
        createSwapchain();
    }

    bool checkValidationLayerSupport()
    {
        uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> availableLayers(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

        for (const char *requiredLayer : validationLayers)
        {
            bool found = false;
            for (const auto &layer : availableLayers)
            {
                if (std::strcmp(requiredLayer, layer.layerName) == 0)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
                return false;
        }
        return true;
    }

    // Enable GLFW's surface extensions plus debug utils and the validation layer.
    void createInstance()
    {
        if (!checkValidationLayerSupport())
            throw std::runtime_error(
                "VK_LAYER_KHRONOS_validation is missing; install it with the Vulkan SDK");

        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "Vulkan Engine";
        appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.pEngineName = "My Engine";
        appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.apiVersion = VK_API_VERSION_1_0;

        uint32_t glfwExtensionCount = 0;
        const char **glfwExtensions =
            glfwGetRequiredInstanceExtensions(&glfwExtensionCount);
        if (!glfwExtensions)
            throw std::runtime_error("GLFW could not provide Vulkan extensions");

        std::vector<const char *> extensions(
            glfwExtensions, glfwExtensions + glfwExtensionCount);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

        VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo =
            makeDebugMessengerInfo();

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.pApplicationInfo = &appInfo;
        createInfo.enabledExtensionCount =
            static_cast<uint32_t>(extensions.size());
        createInfo.ppEnabledExtensionNames = extensions.data();
        createInfo.enabledLayerCount =
            static_cast<uint32_t>(validationLayers.size());
        createInfo.ppEnabledLayerNames = validationLayers.data();
        // Also capture validation messages raised while creating the instance.
        createInfo.pNext = &debugCreateInfo;

        if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan instance");

        std::cout << "Vulkan instance created with validation layers!\n";
    }

    VkResult createDebugUtilsMessenger(
        VkInstance instance,
        const VkDebugUtilsMessengerCreateInfoEXT *createInfo,
        const VkAllocationCallbacks *allocator,
        VkDebugUtilsMessengerEXT *messenger)
    {
        auto createFunction = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        if (!createFunction)
            return VK_ERROR_EXTENSION_NOT_PRESENT;
        return createFunction(instance, createInfo, allocator, messenger);
    }

    void setupDebugMessenger()
    {
        VkDebugUtilsMessengerCreateInfoEXT createInfo = makeDebugMessengerInfo();
        if (createDebugUtilsMessenger(instance, &createInfo, nullptr,
                                      &debugMessenger) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan debug messenger");
    }

    // Keep the surface limits and supported display options together.
    struct SwapchainSupportDetails
    {
        VkSurfaceCapabilitiesKHR capabilities{};
        std::vector<VkSurfaceFormatKHR> formats;
        std::vector<VkPresentModeKHR> presentModes;
    };

    void createSurface()
    {
        if (glfwCreateWindowSurface(instance, window, nullptr, &surface) != VK_SUCCESS)
            throw std::runtime_error("Failed to create window surface");
    }

    // Query which swapchain settings this GPU can use with our window.
    SwapchainSupportDetails querySwapchainSupport(VkPhysicalDevice candidate)
    {
        SwapchainSupportDetails details;
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(candidate, surface, &details.capabilities);

        uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &count, nullptr);
        details.formats.resize(count);
        if (count > 0)
            vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &count, details.formats.data());

        count = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &count, nullptr);
        details.presentModes.resize(count);
        if (count > 0)
            vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &count, details.presentModes.data());
        return details;
    }

    // Swapchain functions are provided by this device extension.
    bool supportsSwapchainExtension(VkPhysicalDevice candidate)
    {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, available.data());
        for (const auto &extension : available)
        {
            if (std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0)
                return true;
        }
        return false;
    }
    // Pick a GPU with the swapchain extension and a queue that can both draw and present.
    void selectPhysicalDevice()
    {
        uint32_t deviceCount = 0;
        vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
        if (deviceCount == 0)
            throw std::runtime_error("No Vulkan GPU found");

        std::vector<VkPhysicalDevice> devices(deviceCount);
        vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());

        for (VkPhysicalDevice candidate : devices)
        {
            if (!supportsSwapchainExtension(candidate))
                continue;

            uint32_t familyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
            std::vector<VkQueueFamilyProperties> families(familyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());

            for (uint32_t i = 0; i < familyCount; ++i)
            {
                VkBool32 canPresent = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &canPresent);
                if (families[i].queueCount > 0 &&
                    (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && canPresent)
                {
                    SwapchainSupportDetails support = querySwapchainSupport(candidate);
                    if (support.formats.empty() || support.presentModes.empty())
                        continue;
                    physicalDevice = candidate;
                    graphicsQueueFamily = i;
                    break;
                }
            }
            if (physicalDevice != VK_NULL_HANDLE)
                break;
        }

        if (physicalDevice == VK_NULL_HANDLE)
            throw std::runtime_error("No GPU supports graphics, presentation, and swapchains");

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        std::cout << "GPU: " << properties.deviceName << '\n';
        std::cout << "Vulkan version: "
                  << VK_VERSION_MAJOR(properties.apiVersion) << "."
                  << VK_VERSION_MINOR(properties.apiVersion) << '\n';
    }
    // Create the app-facing device and request one queue from the chosen family.
    void createLogicalDevice()
    {
        const float queuePriority = 1.0f;

        VkDeviceQueueCreateInfo queueCreateInfo{};
        queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueCreateInfo.queueFamilyIndex = graphicsQueueFamily;
        queueCreateInfo.queueCount = 1;
        queueCreateInfo.pQueuePriorities = &queuePriority;

        // Leave optional GPU features disabled until the app needs them.
        VkPhysicalDeviceFeatures deviceFeatures{};
        VkDeviceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        createInfo.pQueueCreateInfos = &queueCreateInfo;
        createInfo.queueCreateInfoCount = 1;
        createInfo.pEnabledFeatures = &deviceFeatures;
        const char *deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        createInfo.enabledExtensionCount = 1;
        createInfo.ppEnabledExtensionNames = deviceExtensions;

        if (vkCreateDevice(physicalDevice, &createInfo, nullptr, &device) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan logical device");

        // Retrieve the queue requested above so later rendering code can use it.
        vkGetDeviceQueue(device, graphicsQueueFamily, 0, &graphicsQueue);
        std::cout << "Logical device created with graphics queue!\n";
    }

    // Prefer a common 8-bit sRGB format; otherwise use the first supported one.
    VkSurfaceFormatKHR chooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR> &formats)
    {
        for (const auto &format : formats)
        {
            if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
                format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return format;
        }
        return formats.front();
    }

    // Mailbox can reduce latency; FIFO is the guaranteed fallback.
    VkPresentModeKHR choosePresentMode(const std::vector<VkPresentModeKHR> &modes)
    {
        for (VkPresentModeKHR mode : modes)
        {
            if (mode == VK_PRESENT_MODE_MAILBOX_KHR)
                return mode;
        }
        return VK_PRESENT_MODE_FIFO_KHR;
    }

    // Use the window size when the surface does not choose a fixed extent.
    VkExtent2D chooseSwapchainExtent(const VkSurfaceCapabilitiesKHR &capabilities)
    {
        if (capabilities.currentExtent.width != UINT32_MAX)
            return capabilities.currentExtent;

        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        VkExtent2D extent{
            static_cast<uint32_t>(width),
            static_cast<uint32_t>(height)};
        extent.width = std::clamp(extent.width,
                                  capabilities.minImageExtent.width,
                                  capabilities.maxImageExtent.width);
        extent.height = std::clamp(extent.height,
                                   capabilities.minImageExtent.height,
                                   capabilities.maxImageExtent.height);
        return extent;
    }

    // Choose supported settings, create the swapchain, then save its images.
    void createSwapchain()
    {
        SwapchainSupportDetails support = querySwapchainSupport(physicalDevice);
        if (support.formats.empty() || support.presentModes.empty())
            throw std::runtime_error("GPU has no swapchain formats or present modes");
        if (!(support.capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
            throw std::runtime_error("Swapchain images cannot be used as color attachments");

        VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(support.formats);
        VkPresentModeKHR presentMode = choosePresentMode(support.presentModes);
        swapchainExtent = chooseSwapchainExtent(support.capabilities);

        // Request one more image than the minimum, without exceeding the maximum.
        uint32_t imageCount = support.capabilities.minImageCount + 1;
        if (support.capabilities.maxImageCount > 0 &&
            imageCount > support.capabilities.maxImageCount)
            imageCount = support.capabilities.maxImageCount;

        VkCompositeAlphaFlagBitsKHR compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if (!(support.capabilities.supportedCompositeAlpha & compositeAlpha))
        {
            const VkCompositeAlphaFlagBitsKHR options[] = {
                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR};
            for (VkCompositeAlphaFlagBitsKHR option : options)
            {
                if (support.capabilities.supportedCompositeAlpha & option)
                {
                    compositeAlpha = option;
                    break;
                }
            }
        }

        // These settings describe the images and how they will be presented.
        VkSwapchainCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        createInfo.surface = surface;
        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = surfaceFormat.format;
        createInfo.imageColorSpace = surfaceFormat.colorSpace;
        createInfo.imageExtent = swapchainExtent;
        createInfo.imageArrayLayers = 1;
        createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        createInfo.preTransform = support.capabilities.currentTransform;
        createInfo.compositeAlpha = compositeAlpha;
        createInfo.presentMode = presentMode;
        createInfo.clipped = VK_TRUE;

        if (vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan swapchain");

        vkGetSwapchainImagesKHR(device, swapchain, &imageCount, nullptr);
        swapchainImages.resize(imageCount);
        vkGetSwapchainImagesKHR(device, swapchain, &imageCount, swapchainImages.data());
        swapchainImageFormat = surfaceFormat.format;
        std::cout << "Swapchain created with " << imageCount << " images at "
                  << swapchainExtent.width << "x" << swapchainExtent.height << std::endl;
    }
    // Destroy Vulkan objects in reverse creation order.
    void cleanup()
    {
        if (device != VK_NULL_HANDLE)
        {
            if (swapchain != VK_NULL_HANDLE)
                vkDestroySwapchainKHR(device, swapchain, nullptr);
            vkDestroyDevice(device, nullptr);
        }

        if (debugMessenger != VK_NULL_HANDLE)
        {
            auto destroyFunction = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyFunction)
                destroyFunction(instance, debugMessenger, nullptr);
        }

        if (surface != VK_NULL_HANDLE)
            vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance != VK_NULL_HANDLE)
            vkDestroyInstance(instance, nullptr);

        if (window)
            glfwDestroyWindow(window);
        glfwTerminate();
    }
};

int main()
{
    try
    {
        VulkanApp app;
        app.run();
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

