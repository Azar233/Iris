#include "app/WorkspaceAssets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <initializer_list>
#include <set>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}
std::string pathKey(const std::filesystem::path& path) {
#ifdef _WIN32
    return lowercase(path.generic_u8string());
#else
    return path.generic_u8string();
#endif
}
std::filesystem::path expandLongPath(const std::filesystem::path& path) {
#ifdef _WIN32
    // MinGW's weakly_canonical does not expand 8.3 names like MSVC does.
    // Expand the existing prefix so missing declared leaves still have one identity.
    auto prefix=path;std::filesystem::path suffix;
    std::wstring buffer(32768,L'\0');
    while (!prefix.empty()) {
        const auto length=GetLongPathNameW(prefix.c_str(),buffer.data(),static_cast<DWORD>(buffer.size()));
        if (length && length<buffer.size()) {
            const std::filesystem::path expanded(buffer.substr(0,length));
            return suffix.empty()?expanded:expanded/suffix;
        }
        const auto parent=prefix.parent_path();
        if (parent==prefix) break;
        suffix=suffix.empty()?prefix.filename():prefix.filename()/suffix;prefix=parent;
    }
#endif
    return path;
}
std::string canonicalKey(const std::filesystem::path& path) {
    return pathKey(expandLongPath(path));
}

bool endsWith(const std::string& value, const char* suffix) {
    const std::size_t suffixLength = std::char_traits<char>::length(suffix);
    return value.size() >= suffixLength
        && value.compare(value.size() - suffixLength, suffixLength, suffix) == 0;
}

bool containsInsensitive(const std::string& value, const std::string& query) {
    if (query.empty()) return true;
    return lowercase(value).find(lowercase(query)) != std::string::npos;
}

bool isOneOf(const std::string& extension, const std::initializer_list<const char*> values) {
    return std::any_of(values.begin(), values.end(), [&](const char* value) {
        return extension == value;
    });
}

bool classify(const std::filesystem::path& relativePath, WorkspaceAssetCategory& category) {
    const std::string generic = lowercase(relativePath.generic_u8string());
    const std::string extension = lowercase(relativePath.extension().string());
    if (isOneOf(extension, {".glsl", ".frag", ".vert", ".geom"})) category = WorkspaceAssetCategory::Shaders;
    else if (extension == ".myscene") category = WorkspaceAssetCategory::Scenes;
    else if (extension == ".renderjob") category = WorkspaceAssetCategory::RenderJobs;
    else if (isOneOf(extension, {".hdr", ".exr"})) category = WorkspaceAssetCategory::Hdri;
    else if (isOneOf(extension, {".obj", ".dae", ".gltf", ".glb"})) {
        category = WorkspaceAssetCategory::Models;
    } else if (extension == ".mtl") category = WorkspaceAssetCategory::Materials;
    else if (isOneOf(extension, {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".ppm"})) {
        category = WorkspaceAssetCategory::Textures;
    } else {
        return false;
    }
    return true;
}

bool isInternalSceneFixture(const std::filesystem::path& relativePath) {
    const std::string generic = lowercase(relativePath.generic_u8string());
    constexpr const char* fixturePrefix = "assets/scenes/fixtures/";
    if (generic.rfind(fixturePrefix, 0U) == 0U) return true;

    // copy_directory intentionally does not remove files from an existing build tree. Keep an
    // upgraded editor from rediscovering the former top-level fixture copies until that build tree
    // is rebuilt from scratch.
    static constexpr std::array<const char*, 22> migratedFixtureNames{{
        "01_multi_model_hierarchy.myscene",
        "02_pbr_materials.myscene",
        "03_deferred_ssao_taa.myscene",
        "04_volume_glass.myscene",
        "05_glass_caustics.myscene",
        "06_prism_spectrum.myscene",
        "07_local_lights.myscene",
        "08_instancing_lod.myscene",
        "09_gpu_animation.myscene",
        "10_reference_pathtracer_pbr_hdri.myscene",
        "11_reference_pathtracer_lights.myscene",
        "12_reference_pathtracer_volume.myscene",
        "13_polyhaven_studio_lounge.myscene",
        "14_polyhaven_material_gallery.myscene",
        "15_stylized_clean_toon_gallery.myscene",
        "16_stylized_painterly_interior.myscene",
        "17_stylized_night_aurora_outdoor.myscene",
        "18_atmosphere_sky.myscene",
        "19_coastal_cascades.myscene",
        "20_ocean_synthesis.myscene",
        "21_ocean_depth.myscene",
        "22_ocean_underwater.myscene"
    }};
    const std::string filename = lowercase(relativePath.filename().string());
    const std::filesystem::path parent = relativePath.parent_path();
    return lowercase(parent.generic_u8string()) == "assets/scenes"
        && std::find(migratedFixtureNames.begin(), migratedFixtureNames.end(), filename)
            != migratedFixtureNames.end();
}

void hashBytes(std::uint64_t& hash, const void* data, std::size_t size) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t index = 0U; index < size; ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ULL;
    }
}

std::uint64_t previewCacheKey(const std::filesystem::path& relativePath,
                              std::uintmax_t sizeBytes,
                              const std::filesystem::file_time_type& modified) {
    std::uint64_t hash = 1469598103934665603ULL;
    const std::string path = relativePath.generic_u8string();
    hashBytes(hash, path.data(), path.size());
    hashBytes(hash, &sizeBytes, sizeof(sizeBytes));
    const auto ticks = modified.time_since_epoch().count();
    hashBytes(hash, &ticks, sizeof(ticks));
    return hash;
}

} // namespace

const char* workspaceAssetCategoryName(WorkspaceAssetCategory category) {
    switch (category) {
        case WorkspaceAssetCategory::Scenes: return "Scenes";
        case WorkspaceAssetCategory::Models: return "Models";
        case WorkspaceAssetCategory::Materials: return "Materials";
        case WorkspaceAssetCategory::Textures: return "Textures";
        case WorkspaceAssetCategory::Hdri: return "HDRI";
        case WorkspaceAssetCategory::RenderJobs: return "RenderJobs";
        case WorkspaceAssetCategory::Shaders: return "Shaders";
        case WorkspaceAssetCategory::Count: return "All assets";
    }
    return "Unknown";
}

const char* workspaceAssetCategoryBadge(WorkspaceAssetCategory category) {
    switch (category) {
        case WorkspaceAssetCategory::Scenes: return "SCENE";
        case WorkspaceAssetCategory::Models: return "MODEL";
        case WorkspaceAssetCategory::Materials: return "MAT";
        case WorkspaceAssetCategory::Textures: return "TEX";
        case WorkspaceAssetCategory::Hdri: return "HDRI";
        case WorkspaceAssetCategory::RenderJobs: return "JOB";
        case WorkspaceAssetCategory::Shaders: return "GLSL";
        case WorkspaceAssetCategory::Count: break;
    }
    return "ASSET";
}

bool WorkspaceAssetCatalog::refresh(const std::filesystem::path& sourceRoot,
                                    std::string& error) {
    try {
        const auto base = projectContent_.empty() ? sourceRoot : projectContent_.parent_path();
        const auto assetRoot = projectContent_.empty() ? sourceRoot / "assets" : projectContent_;
        if (!std::filesystem::is_directory(assetRoot)) {
            error = "Workspace asset root does not exist: " + assetRoot.string();
            return false;
        }

        std::vector<WorkspaceAssetRecord> candidate;
        std::set<std::string> identities;
        std::unordered_map<std::string,std::string> canonicalKeys;
        decltype(folders_) folders;
        std::vector<std::filesystem::path> roots{assetRoot};
        if (projectContent_.empty()) roots.push_back(sourceRoot / "shaders");
        for (const auto& scanRoot : roots) {
        if (!std::filesystem::is_directory(scanRoot)) continue;
        const auto rootFolder = scanRoot.lexically_relative(base);
        folders[{}].push_back(rootFolder);
        folders.try_emplace(rootFolder);
        auto iterator = std::filesystem::recursive_directory_iterator(
            scanRoot, std::filesystem::directory_options::skip_permission_denied);
        for (; iterator != std::filesystem::recursive_directory_iterator{}; ++iterator) {
            const auto& entry = *iterator;
            const auto relative = rootFolder == "."
                ? rootFolder / entry.path().lexically_relative(scanRoot)
                : entry.path().lexically_relative(base);
            if (projectContent_.empty() && lowercase(relative.generic_u8string()) == "assets/scenes/fixtures") {
                iterator.disable_recursion_pending();
                continue;
            }
            if (!projectContent_.empty()) {
                const auto resolved = std::filesystem::weakly_canonical(entry.path()).lexically_relative(projectContent_);
                if (resolved.empty() || resolved.is_absolute() || *resolved.begin() == "..") {
                    iterator.disable_recursion_pending();
                    continue;
                }
            }
            if (entry.is_directory()) {
                folders[relative.parent_path()].push_back(relative);
                folders.try_emplace(relative);
                continue;
            }
            if (!entry.is_regular_file()) continue;
            // Stage and regression scenes remain directly loadable by the acceptance tools, but
            // they are implementation fixtures rather than projects a user should choose from the
            // Content Browser or File > Open bundled scene.
            if (projectContent_.empty() && isInternalSceneFixture(relative)) continue;
            WorkspaceAssetCategory category;
            if (!classify(relative, category)) continue;
            const auto canonical=std::filesystem::weakly_canonical(entry.path());
            const bool shaderAsset=category==WorkspaceAssetCategory::Shaders;
            const auto identity=canonicalKey(canonical);
            const bool inserted=identities.insert(identity).second;
            if (shaderAsset && !inserted) continue;
            std::error_code sizeError;
            const std::uintmax_t size = entry.file_size(sizeError);
            std::error_code timeError;
            const auto modified = entry.last_write_time(timeError);
            candidate.push_back(WorkspaceAssetRecord{
                category,
                shaderAsset?canonical:entry.path().lexically_normal(),
                relative,
                entry.path().filename().u8string(),
                lowercase(entry.path().extension().string()),
                sizeError ? 0U : size,
                previewCacheKey(projectContent_.empty() ? relative : canonical, sizeError ? 0U : size,
                                timeError ? std::filesystem::file_time_type{} : modified),
                false
            });
            canonicalKeys.emplace(pathKey(candidate.back().path),identity);
        }
        }
        std::sort(candidate.begin(), candidate.end(), [](const auto& left, const auto& right) {
            if (left.category != right.category) return left.category < right.category;
            return lowercase(left.relativePath.generic_u8string())
                < lowercase(right.relativePath.generic_u8string());
        });
        std::unordered_map<std::string,std::size_t> canonicalIndex;
        for (std::size_t index=0;index<candidate.size();++index)
            canonicalIndex.emplace(canonicalKeys.at(pathKey(candidate[index].path)),index);
        records_ = std::move(candidate);
        canonicalIndex_=std::move(canonicalIndex);
        for (auto& [parent, children] : folders) std::sort(children.begin(), children.end());
        folders_ = std::move(folders);
        ++generation_;
        error.clear();
        return true;
    } catch (const std::exception& exception) {
        error = "Workspace asset refresh failed: " + std::string(exception.what());
        return false;
    }
}

bool WorkspaceAssetCatalog::mountProjectContent(const std::filesystem::path& content, std::string& error) {
    std::error_code ec;
    const auto canonical = std::filesystem::canonical(content, ec);
    if (content.empty() || ec) {
        error = "Cannot open asset folder: " + content.u8string();
        return false;
    }
    WorkspaceAssetCatalog candidate;
    candidate.generation_ = generation_;
    candidate.projectContent_ = canonical;
    if (!candidate.refresh({}, error)) return false;
    *this = std::move(candidate);
    return true;
}



std::size_t WorkspaceAssetCatalog::count(WorkspaceAssetCategory category) const {
    return static_cast<std::size_t>(std::count_if(records_.begin(), records_.end(),
        [category](const auto& record) { return record.category == category; }));
}

const WorkspaceAssetRecord* WorkspaceAssetCatalog::find(const std::filesystem::path& path) const {
    if (path.empty()) return nullptr;
    const auto normalized = pathKey(path.lexically_normal());
    const auto found = std::find_if(records_.begin(), records_.end(), [&](const auto& record) {
        return pathKey(record.path) == normalized;
    });
    if (found!=records_.end()) return &*found;
    std::error_code error;
    const auto canonical=std::filesystem::weakly_canonical(path,error);
    if (error) return nullptr;
    const auto identity=canonicalIndex_.find(canonicalKey(canonical));
    return identity==canonicalIndex_.end()?nullptr:&records_[identity->second];
}

std::vector<const WorkspaceAssetRecord*> WorkspaceAssetCatalog::filter(
    WorkspaceAssetCategory category,
    const std::string& query,
    const std::string& extension,
    WorkspaceAssetSort sort,
    const std::filesystem::path& folder
) const {
    std::vector<const WorkspaceAssetRecord*> result;
    const std::string normalizedExtension = lowercase(extension);
    for (const auto& record : records_) {
        if (category != WorkspaceAssetCategory::Count && record.category != category) continue;
        if (!folder.empty() && record.relativePath.parent_path() != folder) {
            if (query.empty() || record.relativePath.is_absolute()) continue;
            const auto relative = record.relativePath.lexically_relative(folder);
            if (relative.empty() || *relative.begin() == "..") continue;
        }
        if (!normalizedExtension.empty() && record.extension != normalizedExtension) continue;
        if (!containsInsensitive(record.displayName, query)
            && !containsInsensitive(record.relativePath.generic_u8string(), query)) continue;
        result.push_back(&record);
    }
    std::sort(result.begin(), result.end(), [sort](const auto* left, const auto* right) {
        if (sort == WorkspaceAssetSort::Size && left->sizeBytes != right->sizeBytes) {
            return left->sizeBytes > right->sizeBytes;
        }
        return lowercase(left->relativePath.generic_u8string())
            < lowercase(right->relativePath.generic_u8string());
    });
    return result;
}

std::vector<std::string> WorkspaceAssetCatalog::extensions(
    WorkspaceAssetCategory category
) const {
    std::set<std::string> unique;
    for (const auto& record : records_) {
        if (!projectContent_.empty() && record.relativePath.is_absolute()) continue;
        if (category == WorkspaceAssetCategory::Count || record.category == category) unique.emplace(record.extension);
    }
    return {unique.begin(), unique.end()};
}
