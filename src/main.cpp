#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <cstdlib>
#include <iostream>
#include <stdexcept>

#include <VkBootstrap.h>
#include <vulkan/vulkan.hpp>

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
    GLFWwindow *window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    vkb::Instance vkbInstance{};
    vkb::Device vkbDevice{};
    vkb::Swapchain vkbSwapchain{};

    void initWindow()
    {
        if (!glfwInit())
            throw std::runtime_error("GLFW initialization failed");

        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        window = glfwCreateWindow(1280, 720, "Vulkan Engine", nullptr, nullptr);
        if (!window)
            throw std::runtime_error("Window creation failed");
    }

    // Set up the Vulkan instance, select a GPU, create a device, and build a swapchain.
    void initVulkan()
    {
        vkb::InstanceBuilder instanceBuilder;
        auto instanceResult = instanceBuilder
                                   .set_app_name("Vulkan Engine")
                                   .set_engine_name("Vulkan Study")
                                   .require_api_version(1, 0, 0)
                                   .request_validation_layers()
                                   .use_default_debug_messenger()
                                   .build();
        if (!instanceResult)
            throw std::runtime_error(
                "Failed to create Vulkan instance: " + instanceResult.error().message());
        vkbInstance = instanceResult.value();

        if (glfwCreateWindowSurface(vkbInstance.instance, window, nullptr, &surface) != VK_SUCCESS)
            throw std::runtime_error("Failed to create window surface");

        vkb::PhysicalDeviceSelector selector{vkbInstance};
        auto physicalDeviceResult = selector.set_surface(surface).select();
        if (!physicalDeviceResult)
            throw std::runtime_error(
                "Failed to select a Vulkan GPU: " + physicalDeviceResult.error().message());

        vkb::DeviceBuilder deviceBuilder{physicalDeviceResult.value()};
        auto deviceResult = deviceBuilder.build();
        if (!deviceResult)
            throw std::runtime_error(
                "Failed to create logical device: " + deviceResult.error().message());
        vkbDevice = deviceResult.value();

        vkb::SwapchainBuilder swapchainBuilder{vkbDevice};
        auto swapchainResult = swapchainBuilder.build();
        if (!swapchainResult)
            throw std::runtime_error(
                "Failed to create swapchain: " + swapchainResult.error().message());
        vkbSwapchain = swapchainResult.value();

        auto imagesResult = vkbSwapchain.get_images();
        if (!imagesResult)
            throw std::runtime_error(
                "Failed to retrieve swapchain images: " + imagesResult.error().message());

        const auto properties = physicalDeviceResult.value().properties;
        const vk::Extent2D extent{
            vkbSwapchain.extent.width,
            vkbSwapchain.extent.height};
        const vk::Format swapchainFormat =
            static_cast<vk::Format>(vkbSwapchain.image_format);
        std::cout << "Vulkan instance created with validation layers!\n"
                  << "GPU: " << properties.deviceName << '\n'
                  << "Vulkan version: " << VK_VERSION_MAJOR(properties.apiVersion) << "."
                  << VK_VERSION_MINOR(properties.apiVersion) << '\n'
                  << "Logical device and graphics queue created!\n"
                  << "Swapchain created with " << imagesResult.value().size() << " images at "
                  << extent.width << "x" << extent.height
                  << " (" << vk::to_string(swapchainFormat) << ")\n";
    }

    // Destroy Vulkan objects in reverse creation order.
    void cleanup()
    {
        if (vkbDevice.device != VK_NULL_HANDLE)
        {
            if (vkbSwapchain.swapchain != VK_NULL_HANDLE)
                vkDestroySwapchainKHR(vkbDevice.device, vkbSwapchain.swapchain, nullptr);
            vkDestroyDevice(vkbDevice.device, nullptr);
        }

        if (surface != VK_NULL_HANDLE && vkbInstance.instance != VK_NULL_HANDLE)
            vkDestroySurfaceKHR(vkbInstance.instance, surface, nullptr);
        if (vkbInstance.instance != VK_NULL_HANDLE)
            vkb::destroy_instance(vkbInstance);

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

