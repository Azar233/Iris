#include "app/WorkspaceProject.h"

#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace {

std::string extension(const std::filesystem::path& path) {
    auto result = path.extension().u8string();
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

bool inside(const std::filesystem::path& path, const std::filesystem::path& root) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != ".." && relative != ".";
}

constexpr const char* sceneFolders[] = {
    "Assets", "Assets/Models", "Assets/Materials", "Assets/Textures", "Shaders", "Jobs"
};

} // namespace

bool loadWorkspaceProject(const std::filesystem::path& path, WorkspaceProject& project, std::string& error) {
    try {
        if (extension(path) != workspaceProjectExtension || !std::filesystem::is_regular_file(path)
            || std::filesystem::file_size(path) > 64U * 1024U) {
            throw std::runtime_error("Expected an .irisproject file of at most 64 KiB");
        }
        std::ifstream stream(path, std::ios::binary);
        if (!stream) throw std::runtime_error("Cannot read project file");
        std::string text(64U * 1024U + 1U, '\0');
        stream.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(stream.gcount()));
        if (stream.bad() || text.size() > 64U * 1024U || text.find('\0') != std::string::npos)
            throw std::runtime_error("Invalid project file contents");
        rapidjson::Document json;
        json.Parse<rapidjson::kParseValidateEncodingFlag>(text.data(), text.size());
        if (json.HasParseError() || !json.IsObject()) throw std::runtime_error("Invalid project JSON");
        std::set<std::string> fields;
        for (const auto& member : json.GetObject()) {
            if (!fields.emplace(member.name.GetString(), member.name.GetStringLength()).second)
                throw std::runtime_error("Duplicate project field");
        }
        if (!json.HasMember("version") || !json["version"].IsInt() || json["version"].GetInt() != 1)
            throw std::runtime_error("Unsupported project version");
        if (!json.HasMember("startupScene") || !json["startupScene"].IsString())
            throw std::runtime_error("Missing project startupScene");

        WorkspaceProject candidate;
        candidate.manifest = std::filesystem::canonical(path);
        const auto root = candidate.manifest.parent_path();
        candidate.content = std::filesystem::canonical(root / "Content");
        if (!inside(candidate.content, root) || !std::filesystem::is_directory(candidate.content))
            throw std::runtime_error("Content must be a directory inside the project");
        const std::string sceneText(json["startupScene"].GetString(), json["startupScene"].GetStringLength());
        if (sceneText.find('\0') != std::string::npos) throw std::runtime_error("Invalid startupScene path");
        const auto scene = std::filesystem::u8path(sceneText);
        if (scene.has_root_path() || extension(scene) != ".myscene")
            throw std::runtime_error("startupScene must be a relative .myscene path");
        candidate.startupScene = std::filesystem::canonical(root / scene);
        if (!inside(candidate.startupScene, candidate.content) || extension(candidate.startupScene) != ".myscene"
            || !std::filesystem::is_regular_file(candidate.startupScene))
            throw std::runtime_error("startupScene must be a file inside Content");

        if (json.HasMember("requiredRenderPlugins")) {
            const auto& plugins = json["requiredRenderPlugins"];
            if (!plugins.IsArray() || plugins.Size() > 64) throw std::runtime_error("Invalid requiredRenderPlugins list");
            std::set<std::string> seen;
            for (const auto& entry : plugins.GetArray()) {
                if (!entry.IsString()) throw std::runtime_error("Render plugin IDs must be strings");
                std::string id(entry.GetString(), entry.GetStringLength());
                if (id.empty() || id.size() > 128 || id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != std::string::npos
                    || !seen.insert(id).second) throw std::runtime_error("Invalid or duplicate render plugin ID");
                candidate.requiredRenderPlugins.push_back(std::move(id));
            }
        }
        project = std::move(candidate);
        error.clear();
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool writeNewWorkspaceProject(const std::filesystem::path& manifest, const std::filesystem::path& startupScene,
    std::string& error) {
    const auto relative = startupScene.lexically_relative(manifest.parent_path()).generic_u8string();
    rapidjson::StringBuffer json;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(json);
    writer.SetIndent(' ', 2);
    writer.StartObject();
    writer.Key("version");
    writer.Int(1);
    writer.Key("startupScene");
    writer.String(relative.c_str());
    writer.EndObject();
    // The caller owns the newly created project directory. Publish the descriptor after its scene.
    std::ofstream stream(manifest, std::ios::binary | std::ios::out);
    stream << json.GetString() << '\n';
    stream.close();
    if (!stream) {
        error = "Cannot write project file: " + manifest.u8string();
        return false;
    }
    error.clear();
    return true;
}

bool createWorkspaceSceneDirectory(const std::filesystem::path& parent, const std::filesystem::path& name,
    std::filesystem::path& scene, std::string& error) {
    const auto text = name.u8string();
    if (text.empty() || name != name.filename() || name.has_root_path() || text.find_first_of("<>:\"/\\|?*") != std::string::npos
        || text.back() == '.' || text.back() == ' ') {
        error = "Choose a valid scene name.";
        return false;
    }
    const auto root = parent / name;
    auto path = root / name;
    path += ".myscene";
    std::error_code ec;
    if (!std::filesystem::create_directory(root, ec)) {
        error = ec ? ec.message() : "Scene folder already exists: " + root.u8string();
        return false;
    }
    for (const char* folder : sceneFolders) {
        if (!std::filesystem::create_directory(root / folder, ec)) {
            error = ec ? ec.message() : "Cannot create scene folder: " + (root / folder).u8string();
            removeNewWorkspaceSceneDirectory(path);
            return false;
        }
    }
    scene = std::move(path);
    error.clear();
    return true;
}

void removeNewWorkspaceSceneDirectory(const std::filesystem::path& scene) {
    if (scene.empty()) return;
    const auto root = scene.parent_path();
    std::error_code ec;
    std::filesystem::remove(scene, ec);
    for (auto it = std::rbegin(sceneFolders); it != std::rend(sceneFolders); ++it) {
        std::filesystem::remove(root / *it, ec);
    }
    std::filesystem::remove(root, ec);
}
