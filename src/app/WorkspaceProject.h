#pragma once

#include <filesystem>
#include <string>
#include <vector>

inline constexpr const char* workspaceProjectExtension = ".irisproject";

struct WorkspaceProject {
    std::filesystem::path manifest;
    std::filesystem::path content;
    std::filesystem::path startupScene;
    std::vector<std::string> requiredRenderPlugins;
};

bool loadWorkspaceProject(const std::filesystem::path& path, WorkspaceProject& project, std::string& error);
bool writeNewWorkspaceProject(const std::filesystem::path& manifest, const std::filesystem::path& startupScene,
    std::string& error);
bool createWorkspaceSceneDirectory(const std::filesystem::path& parent, const std::filesystem::path& name,
    std::filesystem::path& scene, std::string& error);
void removeNewWorkspaceSceneDirectory(const std::filesystem::path& scene);
