#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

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
        selectPhysicalDevice();
        createLogicalDevice();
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

    // Pick the first GPU that has an available graphics queue.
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
            // Queue families expose the kinds of work a GPU can perform.
            uint32_t queueFamilyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(
                candidate, &queueFamilyCount, nullptr);

            std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(
                candidate, &queueFamilyCount, queueFamilies.data());

            for (uint32_t i = 0; i < queueFamilyCount; ++i)
            {
                // Require an available queue that supports graphics commands.
                if (queueFamilies[i].queueCount > 0 &&
                    (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                {
                    physicalDevice = candidate;
                    graphicsQueueFamily = i;
                    break;
                }
            }

            if (physicalDevice != VK_NULL_HANDLE)
                break;
        }

        if (physicalDevice == VK_NULL_HANDLE)
            throw std::runtime_error("No Vulkan GPU with a graphics queue found");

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

        if (vkCreateDevice(physicalDevice, &createInfo, nullptr, &device) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan logical device");

        // Retrieve the queue requested above so later rendering code can use it.
        vkGetDeviceQueue(device, graphicsQueueFamily, 0, &graphicsQueue);
        std::cout << "Logical device created with graphics queue!\n";
    }

    // Destroy Vulkan objects in reverse creation order.
    void cleanup()
    {
        if (device != VK_NULL_HANDLE)
            vkDestroyDevice(device, nullptr);

        if (debugMessenger != VK_NULL_HANDLE)
        {
            auto destroyFunction = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyFunction)
                destroyFunction(instance, debugMessenger, nullptr);
        }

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


