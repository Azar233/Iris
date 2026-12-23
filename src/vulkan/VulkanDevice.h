#pragma once
#include "vulkan/VulkanBootstrap.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <chrono>
#include <fstream>
#include <filesystem>
namespace iris::vulkan {
namespace detail {
inline void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed: VkResult=" + std::to_string(result));
}
template <class T> T info(VkStructureType type) {
    T value{};
    value.sType = type;
    return value;
}

#define INSTANCE_FUNCTIONS(X)                                                                                      \
    X(vkDestroyInstance)                                                                                           \
    X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceFeatures2)                 \
        X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceQueueFamilyProperties)                              \
            X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                   \
                X(vkGetPhysicalDeviceSurfacePresentModesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR)               \
                    X(vkEnumerateDeviceExtensionProperties) X(vkGetPhysicalDeviceMemoryProperties)                 \
                        X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkDestroySurfaceKHR)
#define DEVICE_FUNCTIONS(X)                                                                                        \
    X(vkDestroyDevice)                                                                                             \
    X(vkDeviceWaitIdle) X(vkGetDeviceQueue) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR)                       \
        X(vkGetSwapchainImagesKHR) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateCommandPool)               \
            X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkCreateSemaphore) X(vkDestroySemaphore)         \
                X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkGetFenceStatus) X(vkResetFences) X(      \
                    vkAcquireNextImageKHR) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)   \
                    X(vkCmdPipelineBarrier) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkQueueSubmit) X(        \
                        vkQueuePresentKHR) X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements)   \
                        X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkCmdCopyImageToBuffer) X(     \
                            vkMapMemory) X(vkUnmapMemory) X(vkCreateImage) X(vkDestroyImage)                       \
                            X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateSampler) X(             \
                                vkDestroySampler) X(vkCmdCopyBufferToImage) X(vkCmdCopyBuffer) X(vkCmdFillBuffer)  \
                                X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreatePipelineLayout)         \
                                    X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines)                        \
                                        X(vkCreateComputePipelines) X(vkCmdDispatch) X(vkDestroyPipeline)          \
                                            X(vkCmdBindPipeline) X(vkCmdBindVertexBuffers) X(vkCmdDraw)            \
                                                X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)     \
                                                    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)           \
                                                        X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
                                                            X(vkCmdBindDescriptorSets) X(vkCmdPushConstants)       \
                                                                X(vkCmdSetViewport) X(vkCmdSetScissor)             \
                                                                    X(vkCreateQueryPool) X(vkDestroyQueryPool)     \
                                                                        X(vkCmdResetQueryPool)                     \
                                                                            X(vkCmdWriteTimestamp)                 \
                                                                                X(vkGetQueryPoolResults)
struct Functions {
#define DECLARE(name) PFN_##name name{nullptr};
    INSTANCE_FUNCTIONS(DECLARE)
    DEVICE_FUNCTIONS(DECLARE)
    DECLARE(vkCreateDebugUtilsMessengerEXT)
    DECLARE(vkDestroyDebugUtilsMessengerEXT) DECLARE(vkSetDebugUtilsObjectNameEXT)
        DECLARE(vkCmdBeginDebugUtilsLabelEXT) DECLARE(vkCmdEndDebugUtilsLabelEXT) DECLARE(vkGetBufferDeviceAddress)
            DECLARE(vkCreateAccelerationStructureKHR) DECLARE(vkDestroyAccelerationStructureKHR)
                DECLARE(vkGetAccelerationStructureBuildSizesKHR) DECLARE(vkGetAccelerationStructureDeviceAddressKHR)
                    DECLARE(vkCmdBuildAccelerationStructuresKHR) DECLARE(vkCreateRayTracingPipelinesKHR)
                        DECLARE(vkGetRayTracingShaderGroupHandlesKHR) DECLARE(vkCmdTraceRaysKHR)
#undef DECLARE
};

struct Bootstrap {
    Functions f;
    GLFWwindow* window{nullptr};
    bool glfwInitialized{false};
    VkInstance instance{VK_NULL_HANDLE};
    VkDebugUtilsMessengerEXT messenger{VK_NULL_HANDLE};
    VkSurfaceKHR surface{VK_NULL_HANDLE};
    VkPhysicalDevice physical{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    std::uint32_t family{0};
    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    VkFormat format{VK_FORMAT_UNDEFINED};
    VkExtent2D extent{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    // Present waits belong to acquired images, not frame slots.
    std::vector<VkSemaphore> presentReady;
    VkCommandPool pool{VK_NULL_HANDLE};
    struct Frame {
        VkCommandBuffer command{VK_NULL_HANDLE};
        VkSemaphore acquired{VK_NULL_HANDLE};
        VkFence fence{VK_NULL_HANDLE};
    };
    std::array<Frame, 2> frames{};
    VkBuffer readback{VK_NULL_HANDLE};
    VkDeviceMemory memory{VK_NULL_HANDLE};
    std::atomic<unsigned> warnings{0}, errors{0};
    BootstrapReport report;
    // Opt-in observation only. Diagnostic runs are separate from timing runs.
    const char* diagnosticPath{std::getenv("IRIS_R0_DIAGNOSTICS")};
    std::ofstream diagnosticLog;
    bool debugUtils{false};
    bool rayQueryAvailable{false};
    bool rayTracingPipelineAvailable{false};

    ~Bootstrap() { shutdown(); }
    template <class T> T load(const char* name) {
        const auto address = glfwGetInstanceProcAddress(instance, name);
        if (!address) throw std::runtime_error(std::string("Missing Vulkan entry: ") + name);
        return reinterpret_cast<T>(address);
    }
    template <class Handle> void label(VkObjectType type, Handle handle, const std::string& name) {
        if (!f.vkSetDebugUtilsObjectNameEXT) return;
        auto object = info<VkDebugUtilsObjectNameInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT);
        object.objectType = type;
        if constexpr (std::is_pointer_v<Handle>)
            object.objectHandle = reinterpret_cast<std::uintptr_t>(handle);
        else
            object.objectHandle = static_cast<std::uint64_t>(handle);
        object.pObjectName = name.c_str();
        check(f.vkSetDebugUtilsObjectNameEXT(device, &object), "vkSetDebugUtilsObjectNameEXT");
    }
    void diagnostic(const char* event, const std::string& fields = {});
    void shutdown();
    static VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                  VkDebugUtilsMessageTypeFlagsEXT,
                                                  const VkDebugUtilsMessengerCallbackDataEXT* data, void* user);
    void initialize(bool requireValidation, bool requireSynchronization, bool manageGlfw = true);
    void destroySwapchain();
    void createSwapchain();
    void prepareReadback();
    void draw(unsigned number, bool capture);
};
} // namespace detail
} // namespace iris::vulkan
