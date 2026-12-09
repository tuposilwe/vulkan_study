#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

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

    VkPhysicalDevice physicalDevice =
        VK_NULL_HANDLE;

    void initWindow()
    {
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");

        glfwWindowHint(
            GLFW_CLIENT_API,
            GLFW_NO_API);

        window = glfwCreateWindow(
            1280,
            720,
            "Vulkan Engine",
            nullptr,
            nullptr);

        if (!window)
            throw std::runtime_error("Window creation failed");
    }

    void initVulkan()
    {
        createInstance();
        selectPhysicalDevice();
    }

    void createInstance()
    {
        VkApplicationInfo appInfo{};

        appInfo.sType =
            VK_STRUCTURE_TYPE_APPLICATION_INFO;

        appInfo.pApplicationName =
            "Vulkan Engine";

        appInfo.applicationVersion =
            VK_MAKE_VERSION(1, 0, 0);

        appInfo.pEngineName =
            "My Engine";

        appInfo.engineVersion =
            VK_MAKE_VERSION(1, 0, 0);

        appInfo.apiVersion =
            VK_API_VERSION_1_0;

        uint32_t extensionCount = 0;

        const char **extensions =
            glfwGetRequiredInstanceExtensions(
                &extensionCount);

        VkInstanceCreateInfo createInfo{};

        createInfo.sType =
            VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;

        createInfo.pApplicationInfo =
            &appInfo;

        createInfo.enabledExtensionCount =
            extensionCount;

        createInfo.ppEnabledExtensionNames =
            extensions;

        if (vkCreateInstance(
                &createInfo,
                nullptr,
                &instance) != VK_SUCCESS)
        {
            throw std::runtime_error(
                "Failed to create Vulkan instance");
        }

        std::cout << "Vulkan instance created!\n";
    }

    void selectPhysicalDevice()
    {
        uint32_t deviceCount = 0;

        vkEnumeratePhysicalDevices(
            instance,
            &deviceCount,
            nullptr);

        if (deviceCount == 0)
            throw std::runtime_error("No Vulkan GPU found");

        std::vector<VkPhysicalDevice> devices(
            deviceCount);

        vkEnumeratePhysicalDevices(
            instance,
            &deviceCount,
            devices.data());

        physicalDevice = devices[0];

        VkPhysicalDeviceProperties properties{};

        vkGetPhysicalDeviceProperties(
            physicalDevice,
            &properties);

        std::cout << "GPU: "
                  << properties.deviceName
                  << '\n';
                  
        std::cout << "Vulkan version: "
          << VK_VERSION_MAJOR(properties.apiVersion)
          << "."
          << VK_VERSION_MINOR(properties.apiVersion)
          << '\n';
    }

    void cleanup()
    {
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