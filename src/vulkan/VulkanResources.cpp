#include "VulkanResources.h"
#include "asset/InputManifest.h"
namespace iris::vulkan::detail {
DeviceResources::~DeviceResources() {
    // Also covers an exception after a partial submit.
    if (b.device) b.f.vkDeviceWaitIdle(b.device);
    if (exportFence) b.f.vkDestroyFence(b.device, exportFence, nullptr);
    if (pipeline) b.f.vkDestroyPipeline(b.device, pipeline, nullptr);
    if (skyPipeline) b.f.vkDestroyPipeline(b.device, skyPipeline, nullptr);
    if (layout) b.f.vkDestroyPipelineLayout(b.device, layout, nullptr);
    if (descriptors) b.f.vkDestroyDescriptorPool(b.device, descriptors, nullptr);
    if (setLayout) b.f.vkDestroyDescriptorSetLayout(b.device, setLayout, nullptr);
    if (sampler) b.f.vkDestroySampler(b.device, sampler, nullptr);
    if (queries) b.f.vkDestroyQueryPool(b.device, queries, nullptr);
    for (auto shader : shaders) b.f.vkDestroyShaderModule(b.device, shader, nullptr);
    for (auto image : textures) {
        if (image.view) b.f.vkDestroyImageView(b.device, image.view, nullptr);
        if (image.handle) b.f.vkDestroyImage(b.device, image.handle, nullptr);
        if (image.memory) b.f.vkFreeMemory(b.device, image.memory, nullptr);
    }
    for (auto buffer : buffers) {
        if (buffer.handle) b.f.vkDestroyBuffer(b.device, buffer.handle, nullptr);
        if (buffer.memory) b.f.vkFreeMemory(b.device, buffer.memory, nullptr);
    }
}

VkDeviceMemory DeviceResources::allocate(const VkMemoryRequirements& requirements, VkMemoryPropertyFlags flags,
                                         bool address, std::uint32_t* selectedType, std::uint32_t* selectedFlags,
                                         bool preferDeviceLocal) {
    VkPhysicalDeviceMemoryProperties properties{};
    b.f.vkGetPhysicalDeviceMemoryProperties(b.physical, &properties);
    for (int pass = 0; pass < (preferDeviceLocal ? 2 : 1); ++pass)
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if (!(requirements.memoryTypeBits & (1U << i)) ||
                (properties.memoryTypes[i].propertyFlags & flags) != flags)
                continue;
            if (preferDeviceLocal && pass == 0 &&
                !(properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
                continue;
            auto allocation = info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
            auto allocationFlags = info<VkMemoryAllocateFlagsInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO);
            allocationFlags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
            if (address) allocation.pNext = &allocationFlags;
            allocation.allocationSize = requirements.size;
            allocation.memoryTypeIndex = i;
            VkDeviceMemory memory{};
            const auto status = b.f.vkAllocateMemory(b.device, &allocation, nullptr, &memory);
            if (preferDeviceLocal && pass == 0 && status == VK_ERROR_OUT_OF_DEVICE_MEMORY) continue;
            check(status, "Allocate raster memory");
            if (selectedType) *selectedType = i;
            if (selectedFlags) *selectedFlags = properties.memoryTypes[i].propertyFlags;
            allocatedBytes += requirements.size;
            if (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                deviceLocalBytes += requirements.size;
            try {
                if (b.diagnosticPath)
                    b.diagnostic("allocation",
                                 ",\"bytes\":" + std::to_string(requirements.size) +
                                     ",\"memoryType\":" + std::to_string(i) +
                                     ",\"memoryFlags\":" + std::to_string(properties.memoryTypes[i].propertyFlags) +
                                     ",\"heap\":" + std::to_string(properties.memoryTypes[i].heapIndex));
            } catch (...) {
                // The caller has not registered ownership of this allocation yet.
                b.f.vkFreeMemory(b.device, memory, nullptr);
                allocatedBytes -= requirements.size;
                if (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                    deviceLocalBytes -= requirements.size;
                throw;
            }
            return memory;
        }
    throw std::runtime_error("Vulkan raster memory type unavailable");
}

DeviceResources::Buffer DeviceResources::buffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* data,
                                                VkMemoryPropertyFlags flags, bool preferDeviceLocal) {
    buffers.push_back({});
    auto& result = buffers.back();
    result.size = std::max<VkDeviceSize>(size, 16);
    auto create = info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    create.size = result.size;
    create.usage = usage;
    create.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(b.f.vkCreateBuffer(b.device, &create, nullptr, &result.handle), "Create raster buffer");
    VkMemoryRequirements requirements{};
    b.f.vkGetBufferMemoryRequirements(b.device, result.handle, &requirements);
    result.memory = allocate(requirements, flags, (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0,
                             &result.memoryType, &result.memoryFlags, preferDeviceLocal);
    check(b.f.vkBindBufferMemory(b.device, result.handle, result.memory, 0), "Bind raster buffer");
    if (data && size) {
        void* mapped{};
        check(b.f.vkMapMemory(b.device, result.memory, 0, size, 0, &mapped), "Map raster buffer");
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        b.f.vkUnmapMemory(b.device, result.memory);
        hostUploadBytes += size;
    }
    b.label(VK_OBJECT_TYPE_BUFFER, result.handle, "Iris.Raster.Buffer." + std::to_string(buffers.size()));
    return result;
}

void DeviceResources::describe(const char* role, const Buffer& value) {
    if (b.diagnosticPath)
        b.diagnostic(role, ",\"bytes\":" + std::to_string(value.size) +
                               ",\"memoryType\":" + std::to_string(value.memoryType) +
                               ",\"memoryFlags\":" + std::to_string(value.memoryFlags));
}

DeviceResources::Buffer DeviceResources::deviceBuffer(VkDeviceSize size) {
    return buffer(size,
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                      VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  nullptr, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
}

void DeviceResources::clearBuffer(VkCommandBuffer command, const Buffer& value) {
    b.f.vkCmdFillBuffer(command, value.handle, 0, value.size, 0);
    auto barrier = info<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.f.vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1,
                             &barrier, 0, nullptr, 0, nullptr);
}

void DeviceResources::readBuffer(const Buffer& source, void* destination) {
    // Export only: allocate staging on demand, never map a GPU working buffer.
    // All callers have completed their producer; reuse the existing fenced command.
    DeviceResources staging(b);
    const auto target = staging.buffer(source.size, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    auto& frame = b.frames[0];
    check(b.f.vkWaitForFences(b.device, 1, &frame.fence, VK_TRUE, UINT64_MAX), "Wait buffer export");
    // A failed export submit must not leave the renderer's fence unsignalled.
    // Staging owns this fence and drains work before destroying it on any exit.
    auto fence = info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    check(b.f.vkCreateFence(b.device, &fence, nullptr, &staging.exportFence), "Create buffer export fence");
    check(b.f.vkResetCommandBuffer(frame.command, 0), "Reset buffer export");
    auto begin = info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    check(b.f.vkBeginCommandBuffer(frame.command, &begin), "Begin buffer export");
    auto barrier = info<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.f.vkCmdPipelineBarrier(frame.command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             1, &barrier, 0, nullptr, 0, nullptr);
    const VkBufferCopy copy{0, 0, source.size};
    b.f.vkCmdCopyBuffer(frame.command, source.handle, target.handle, 1, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    b.f.vkCmdPipelineBarrier(frame.command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                             &barrier, 0, nullptr, 0, nullptr);
    check(b.f.vkEndCommandBuffer(frame.command), "End buffer export");
    auto submit = info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.command;
    check(b.f.vkQueueSubmit(b.queue, 1, &submit, staging.exportFence), "Submit buffer export");
    check(b.f.vkWaitForFences(b.device, 1, &staging.exportFence, VK_TRUE, UINT64_MAX), "Complete buffer export");
    void* mapped{};
    check(b.f.vkMapMemory(b.device, target.memory, 0, target.size, 0, &mapped), "Map buffer export");
    std::memcpy(destination, mapped, static_cast<std::size_t>(source.size));
    b.f.vkUnmapMemory(b.device, target.memory);
    staging.describe("export-staging", target);
}

DeviceResources::Image DeviceResources::image(std::uint32_t width, std::uint32_t height, VkFormat format,
                                              VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                              std::uint32_t levels) {
    textures.push_back({});
    auto& result = textures.back();
    auto create = info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    create.imageType = VK_IMAGE_TYPE_2D;
    create.format = format;
    create.extent = {width, height, 1};
    create.mipLevels = levels;
    create.arrayLayers = 1;
    create.samples = VK_SAMPLE_COUNT_1_BIT;
    create.tiling = VK_IMAGE_TILING_OPTIMAL;
    create.usage = usage;
    create.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(b.f.vkCreateImage(b.device, &create, nullptr, &result.handle), "Create raster image");
    VkMemoryRequirements requirements{};
    b.f.vkGetImageMemoryRequirements(b.device, result.handle, &requirements);
    result.memory = allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(b.f.vkBindImageMemory(b.device, result.handle, result.memory, 0), "Bind raster image");
    auto view = info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    view.image = result.handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {aspect, 0, levels, 0, 1};
    check(b.f.vkCreateImageView(b.device, &view, nullptr, &result.view), "Create raster view");
    b.label(VK_OBJECT_TYPE_IMAGE, result.handle, "Iris.Raster.Image." + std::to_string(textures.size()));
    return result;
}

void DeviceResources::transition(VkCommandBuffer command, Image image, VkImageLayout oldLayout,
                                 VkImageLayout newLayout, VkPipelineStageFlags src, VkPipelineStageFlags dst,
                                 VkAccessFlags source, VkAccessFlags destination, VkImageAspectFlags aspect,
                                 std::uint32_t levels) {
    auto barrier = info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcAccessMask = source;
    barrier.dstAccessMask = destination;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.handle;
    barrier.subresourceRange = {aspect, 0, levels, 0, 1};
    b.f.vkCmdPipelineBarrier(command, src, dst, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

DeviceResources::Image DeviceResources::texture(VkCommandBuffer command, std::uint32_t width, std::uint32_t height,
                                                const std::vector<glm::vec4>& pixels, VkPipelineStageFlags consumer,
                                                bool mipmaps, DeviceResources* uploads) {
    if (!width || !height || pixels.size() != static_cast<std::size_t>(width) * height)
        throw std::runtime_error("Invalid Vulkan texture extent");
    // Filter decoded linear texels, including alpha and tangent-space normals.
    // Keep PT's level-zero sampling contract unless the raster caller opts in.
    std::vector<glm::vec4> texels;
    std::vector<VkBufferImageCopy> copies;
    std::uint32_t w = width, h = height;
    std::size_t offset = 0;
    do {
        VkBufferImageCopy copy{};
        copy.bufferOffset = offset * sizeof(glm::vec4);
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<std::uint32_t>(copies.size()), 0, 1};
        copy.imageExtent = {w, h, 1};
        copies.push_back(copy);
        if (!mipmaps || (w == 1 && h == 1)) break;
        if (texels.empty()) texels = pixels;
        const auto nextW = std::max(1U, w / 2), nextH = std::max(1U, h / 2);
        const auto nextOffset = texels.size();
        texels.resize(nextOffset + static_cast<std::size_t>(nextW) * nextH);
        for (std::uint32_t y = 0; y < nextH; ++y)
            for (std::uint32_t x = 0; x < nextW; ++x) {
                glm::vec4 sum(0);
                std::uint32_t count = 0;
                // Include the last row/column of odd and one-dimensional images.
                for (auto sy = y * h / nextH; sy < (y + 1) * h / nextH; ++sy)
                    for (auto sx = x * w / nextW; sx < (x + 1) * w / nextW; ++sx) {
                        sum += texels[offset + static_cast<std::size_t>(sy) * w + sx];
                        ++count;
                    }
                texels[nextOffset + static_cast<std::size_t>(y) * nextW + x] = sum / static_cast<float>(count);
            }
        offset = nextOffset;
        w = nextW;
        h = nextH;
    } while (true);
    const auto& upload = texels.empty() ? pixels : texels;
    const auto levels = static_cast<std::uint32_t>(copies.size());
    const auto staging =
        (uploads ? *uploads : *this)
            .buffer(upload.size() * sizeof(glm::vec4), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, upload.data());
    const auto result =
        image(width, height, VK_FORMAT_R32G32B32A32_SFLOAT,
              VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, levels);
    ++textureUploads;
    transition(command, result, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_IMAGE_ASPECT_COLOR_BIT, levels);
    b.f.vkCmdCopyBufferToImage(command, staging.handle, result.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels,
                               copies.data());
    transition(command, result, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_TRANSFER_BIT, consumer, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_IMAGE_ASPECT_COLOR_BIT, levels);
    return result;
}

VkShaderModule DeviceResources::shader(const std::filesystem::path& path) {
    capture::recordInput(path);
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) throw std::runtime_error("Cannot open Vulkan shader: " + path.string());
    const auto bytes = input.tellg();
    if (bytes <= 0 || bytes % 4 != 0) throw std::runtime_error("Invalid SPIR-V size: " + path.string());
    std::vector<std::uint32_t> code(static_cast<std::size_t>(bytes) / 4);
    input.seekg(0);
    input.read(reinterpret_cast<char*>(code.data()), bytes);
    if (!input || code[0] != 0x07230203) throw std::runtime_error("Invalid SPIR-V: " + path.string());
    auto create = info<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    create.codeSize = static_cast<std::size_t>(bytes);
    create.pCode = code.data();
    shaders.reserve(shaders.size() + 1);
    VkShaderModule result{};
    check(b.f.vkCreateShaderModule(b.device, &create, nullptr, &result), "Create raster shader");
    shaders.push_back(result);
    return result;
}

} // namespace iris::vulkan::detail
