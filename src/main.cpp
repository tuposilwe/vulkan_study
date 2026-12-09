#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <cstdlib>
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
        {
            glfwPollEvents();
        }

        cleanup();
    }

private:
    GLFWwindow *window = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily = 0;

    void initWindow()
    {
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        window = glfwCreateWindow(1280, 720, "Vulkan Engine", nullptr, nullptr);
        if (!window)
            throw std::runtime_error("Window creation failed");
    }

    // Set up Vulkan in dependency order: instance, GPU, then logical device.
    void initVulkan()
    {
        createInstance();
        selectPhysicalDevice();
        createLogicalDevice();
    }

    void createInstance()
    {
        VkApplicationInfo appInfo{};
        appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        appInfo.pApplicationName = "Vulkan Engine";
        appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.pEngineName = "My Engine";
        appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
        appInfo.apiVersion = VK_API_VERSION_1_0;

        uint32_t extensionCount = 0;
        const char **extensions = glfwGetRequiredInstanceExtensions(&extensionCount);

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.pApplicationInfo = &appInfo;
        createInfo.enabledExtensionCount = extensionCount;
        createInfo.ppEnabledExtensionNames = extensions;

        if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS)
            throw std::runtime_error("Failed to create Vulkan instance");

        std::cout << "Vulkan instance created!\n";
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

    // Destroy the device before its instance, then release the window.
    void cleanup()
    {
        if (device != VK_NULL_HANDLE)
            vkDestroyDevice(device, nullptr);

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


