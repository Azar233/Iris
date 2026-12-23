#pragma once
#include "VulkanDevice.h"
#include <glm/vec4.hpp>

namespace iris::vulkan::detail {
// Owns the handles of one pipeline, scene or image generation. Buffer and Image
// values are views. The device must outlive the owner, including failed builds.
struct DeviceResources {
    Bootstrap& b;
    struct Buffer {
        VkBuffer handle{};
        VkDeviceMemory memory{};
        VkDeviceSize size{};
        std::uint32_t memoryType{}, memoryFlags{};
    };
    struct Image {
        VkImage handle{};
        VkDeviceMemory memory{};
        VkImageView view{};
    };
    std::vector<Buffer> buffers;
    std::vector<Image> textures;
    std::vector<VkShaderModule> shaders;
    VkSampler sampler{};
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool descriptors{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{}, skyPipeline{};
    VkQueryPool queries{};
    VkFence exportFence{};
    std::uint64_t allocatedBytes{0};
    std::uint64_t deviceLocalBytes{0};
    std::uint64_t hostUploadBytes{0};
    std::uint32_t textureUploads{0}, pipelineCreations{0};
    explicit DeviceResources(Bootstrap& owner) : b(owner) {}
    DeviceResources(const DeviceResources&) = delete;
    DeviceResources& operator=(const DeviceResources&) = delete;
    ~DeviceResources();
    VkDeviceMemory allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags flags,
                            bool address = false, std::uint32_t* selectedType = nullptr,
                            std::uint32_t* selectedFlags = nullptr, bool preferDeviceLocal = false);
    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* data = nullptr,
                  VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                  bool preferDeviceLocal = false);
    void describe(const char* role, const Buffer& value);
    Buffer deviceBuffer(VkDeviceSize size);
    void clearBuffer(VkCommandBuffer command, const Buffer& value);
    void readBuffer(const Buffer& source, void* destination);
    Image image(std::uint32_t width, std::uint32_t height, VkFormat format, VkImageUsageFlags usage,
                VkImageAspectFlags aspect, std::uint32_t levels = 1);
    void transition(VkCommandBuffer command, Image image, VkImageLayout oldLayout, VkImageLayout newLayout,
                    VkPipelineStageFlags src, VkPipelineStageFlags dst, VkAccessFlags source,
                    VkAccessFlags destination, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                    std::uint32_t levels = 1);
    Image texture(VkCommandBuffer command, std::uint32_t width, std::uint32_t height,
                  const std::vector<glm::vec4>& pixels,
                  VkPipelineStageFlags consumer = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, bool mipmaps = false,
                  DeviceResources* uploads = nullptr);
    VkShaderModule shader(const std::filesystem::path& path);
    void createPipeline(const std::filesystem::path& directory, bool rayQuery = false, bool alphaMask = false);
};

} // namespace iris::vulkan::detail
