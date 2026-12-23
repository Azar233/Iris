#pragma once
#include "VulkanRaster.h"
#include "asset/InputManifest.h"
#include "pathtracer/SceneSnapshot.h"
#include <map>
#include <cstring>
#include <chrono>
#include <fstream>
namespace iris::vulkan::detail {
// Stream the consumed inputs without allocating a second copy of large assets.
// Content checks also preserve the public CPU interface's in-place edit behavior.
struct RasterFingerprint {
    std::uint64_t value{14695981039346656037ULL};
    void bytes(const void* data, std::size_t size) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i) {
            value ^= p[i];
            value *= 1099511628211ULL;
        }
    }
    template <class T> void add(const T& data) { bytes(&data, sizeof(data)); }
    template <class T> void vector(const std::vector<T>& data) {
        add(data.size());
        bytes(data.data(), data.size() * sizeof(T));
    }
    void text(const std::string& data) {
        add(data.size());
        bytes(data.data(), data.size());
    }
};
// Re-read every byte, but only repeat the serial FNV chain when bytes change.
// Keep this private: capture manifests retain their original independent checks.
struct RasterFileInputs {
    struct Entry {
        std::string bytes, fingerprint;
        bool used{true};
    };
    std::map<std::filesystem::path, Entry> entries;
    struct Range {
        std::uint32_t first, count;
        std::int32_t material;
    };
    struct MeshEntry {
        std::string vertices, indices;
        std::vector<Range> parts;
        std::uint64_t prefix{}, value{};
        std::uint64_t tangentPrefix{}, tangentValue{};
        bool tangentValid{false};
        bool used{true};
    };
    std::map<std::pair<std::uintptr_t, std::size_t>, MeshEntry> meshes;
    struct Frame {
        RasterFileInputs& inputs;
        RasterStatistics& stats;
        Frame(RasterFileInputs& in, RasterStatistics& s) : inputs(in), stats(s) {
            for (auto& item : inputs.entries) item.second.used = false;
            for (auto& item : inputs.meshes) item.second.used = false;
        }
        ~Frame() {
            for (auto it = inputs.entries.begin(); it != inputs.entries.end();) {
                if (!it->second.used)
                    it = inputs.entries.erase(it);
                else {
                    stats.fileContentCacheBytes += it->second.bytes.capacity();
                    ++it;
                }
            }
            for (auto it = inputs.meshes.begin(); it != inputs.meshes.end();) {
                if (!it->second.used)
                    it = inputs.meshes.erase(it);
                else {
                    stats.meshContentCacheBytes += it->second.vertices.capacity() + it->second.indices.capacity() +
                                                   it->second.parts.capacity() * sizeof(Range);
                    ++it;
                }
            }
        }
    };
    void mesh(std::uintptr_t owner, std::size_t index, const MeshData& source, RasterFingerprint& key,
              RasterStatistics& stats) {
        const auto vertexBytes = source.vertices.size() * sizeof(Vertex),
                   indexBytes = source.indices.size() * sizeof(std::uint32_t);
        const auto id = std::make_pair(owner, index);
        const auto found = meshes.find(id);
        stats.meshContentReadBytes += vertexBytes + indexBytes + source.submeshes.size() * sizeof(Range);
        bool same = found != meshes.end() && found->second.prefix == key.value &&
                    found->second.vertices.size() == vertexBytes && found->second.indices.size() == indexBytes &&
                    found->second.parts.size() == source.submeshes.size();
        if (same && vertexBytes)
            same = std::memcmp(found->second.vertices.data(), source.vertices.data(), vertexBytes) == 0;
        if (same && indexBytes)
            same = std::memcmp(found->second.indices.data(), source.indices.data(), indexBytes) == 0;
        for (std::size_t i = 0; same && i < source.submeshes.size(); ++i) {
            const auto& a = source.submeshes[i];
            const auto& c = found->second.parts[i];
            same = a.firstIndex == c.first && a.indexCount == c.count && a.materialIndex == c.material;
        }
        if (same) {
            found->second.used = true;
            key.value = found->second.value;
            ++stats.meshContentCacheHits;
            return;
        }
        // Retain the exact original FNV stream, including its incoming state.
        // Full byte comparison still catches in-place edits; no revision/mtime shortcut.
        MeshEntry next;
        next.prefix = key.value;
        key.add(source.vertices.size());
        for (const auto& vertex : source.vertices) {
            key.add(vertex.position);
            key.add(vertex.normal);
            key.add(vertex.texCoord0);
        }
        key.vector(source.indices);
        key.add(source.submeshes.size());
        for (const auto& part : source.submeshes) {
            key.add(part.firstIndex);
            key.add(part.indexCount);
            key.add(part.materialIndex);
        }
        next.value = key.value;
        stats.meshContentHashBytes += source.vertices.size() * (sizeof(glm::vec3) * 2 + sizeof(glm::vec2)) +
                                      indexBytes + source.submeshes.size() * sizeof(Range) +
                                      3 * sizeof(std::size_t);
        if (vertexBytes) next.vertices.assign(reinterpret_cast<const char*>(source.vertices.data()), vertexBytes);
        if (indexBytes) next.indices.assign(reinterpret_cast<const char*>(source.indices.data()), indexBytes);
        for (const auto& part : source.submeshes)
            next.parts.push_back({part.firstIndex, part.indexCount, part.materialIndex});
        // Publish only after every allocation succeeds. A failure leaves the live GPU scene alone.
        meshes.insert_or_assign(id, std::move(next));
    }
    void tangents(std::uintptr_t owner, std::size_t index, const MeshData& source, RasterFingerprint& key) {
        // mesh() has just compared every Vertex byte. Replacing a changed
        // record invalidates this memo too, including tangent-only edits.
        auto& entry = meshes.at(std::make_pair(owner, index));
        if (entry.tangentValid && entry.tangentPrefix == key.value) {
            key.value = entry.tangentValue;
            return;
        }
        entry.tangentPrefix = key.value;
        for (const auto& vertex : source.vertices) key.add(vertex.tangent);
        entry.tangentValue = key.value;
        entry.tangentValid = true;
    }
    capture::InputFile snapshot(const std::filesystem::path& path, RasterStatistics& stats) {
        capture::InputFile result;
        result.path = std::filesystem::absolute(path).lexically_normal();
        result.exists = std::filesystem::is_regular_file(result.path);
        if (!result.exists) {
            entries.erase(result.path);
            return result;
        }
#ifdef _WIN32
        // Avoid the CRT stream read overhead without retaining an open file or
        // relying on metadata. Sharing permits replacement between snapshots.
        struct File {
            HANDLE value;
            ~File() {
                if (value != INVALID_HANDLE_VALUE) CloseHandle(value);
            }
        } file{CreateFileW(result.path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (file.value == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Cannot read capture input: " + result.path.string());
#else
        std::ifstream file(result.path, std::ios::binary);
        if (!file) throw std::runtime_error("Cannot read capture input: " + result.path.string());
#endif
        auto found = entries.find(result.path);
        bool changed = found == entries.end();
        if (!changed) found->second.used = true;
        std::string candidate;
        std::size_t offset = 0;
        char block[65536];
        for (;;) {
#ifdef _WIN32
            DWORD received = 0;
            if (!ReadFile(file.value, block, static_cast<DWORD>(sizeof(block)), &received, nullptr))
                throw std::runtime_error("Cannot fingerprint capture input: " + result.path.string());
            const auto count = static_cast<std::size_t>(received);
#else
            file.read(block, sizeof(block));
            const auto count = static_cast<std::size_t>(file.gcount());
            if (!file && !file.eof())
                throw std::runtime_error("Cannot fingerprint capture input: " + result.path.string());
#endif
            if (!count) break;
            stats.fileContentReadBytes += count;
            if (!changed && (count > found->second.bytes.size() - offset ||
                             std::memcmp(found->second.bytes.data() + offset, block, count) != 0)) {
                changed = true;
                candidate.assign(found->second.bytes.data(), offset);
            }
            if (changed) candidate.append(block, count);
            offset += count;
        }
        if (!changed && offset != found->second.bytes.size()) {
            changed = true;
            candidate.assign(found->second.bytes.data(), offset);
        }
        result.bytes = offset;
        if (changed) {
            result.fingerprint = capture::fingerprintBytes(candidate);
            stats.fileContentHashBytes += candidate.size();
            entries.insert_or_assign(result.path, Entry{std::move(candidate), result.fingerprint, true});
        } else
            result.fingerprint = found->second.fingerprint;
        return result;
    }
};
inline std::uint64_t rasterAssetKey(const pathtracer::SceneSnapshot& scene, RasterStatistics& stats,
                                    RasterFileInputs& files) {
    const auto start = std::chrono::steady_clock::now();
    RasterFingerprint key;
    key.add(scene.assets().size());
    for (const auto& asset : scene.assets()) {
        key.add(reinterpret_cast<std::uintptr_t>(asset.model.get()));
        const auto& model = *asset.model;
        key.add(model.meshes.size());
        const auto meshStart = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < model.meshes.size(); ++i)
            files.mesh(reinterpret_cast<std::uintptr_t>(asset.model.get()), i, model.meshes[i], key, stats);
        stats.meshFingerprintMilliseconds +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - meshStart).count();
        key.add(model.materials.size());
        for (const auto& material : model.materials) {
            key.add(material.baseColorFactor);
            key.add(material.emissiveFactor);
            key.add(material.metallicFactor);
            key.add(material.roughnessFactor);
            key.add(material.baseColorTextureIndex);
            key.add(material.normalTextureIndex);
            key.add(material.metallicRoughnessTextureIndex);
            key.add(material.transmissionFactor);
            key.add(material.alphaMode);
            key.add(material.alphaCutoff);
            key.add(material.doubleSided);
        }
        const auto textureStart = std::chrono::steady_clock::now();
        key.add(model.textures.size());
        for (const auto& texture : model.textures) {
            key.add(texture.width);
            key.add(texture.height);
            key.add(texture.srgb);
            key.vector(texture.encodedData);
            key.vector(texture.rgbaPixels);
            key.text(texture.sourcePath.generic_u8string());
            const auto inputStart = std::chrono::steady_clock::now();
            capture::recordInput(texture.sourcePath);
            if (texture.rgbaPixels.empty() && texture.encodedData.empty() && !texture.sourcePath.empty())
                key.text(files.snapshot(texture.sourcePath, stats).fingerprint);
            stats.textureInputMilliseconds +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - inputStart).count();
        }
        stats.textureFingerprintMilliseconds +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - textureStart).count();
    }
    // Descriptor order follows the actual draw list, including repeated meshes.
    key.add(scene.instances().size());
    for (const auto& instance : scene.instances()) {
        key.add(instance.assetIndex);
        key.add(instance.meshIndex);
    }
    stats.assetFingerprintMilliseconds =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return key.value;
}

} // namespace iris::vulkan::detail
