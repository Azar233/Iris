#include "app/Application.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include "render/GpuModel.h"
#include "render/Renderer.h"
#include <imgui.h>
#include <imgui_internal.h>
#include "app/EditorUi.h"
#include "app/EditorDomain.h"
#include <cfloat>
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include "app/FileDialog.h"
#include "app/WorkspaceFileActions.h"
#include <iomanip>
#include <fstream>

namespace {
using EditorUi::EditorIcon;
using EditorUi::iconUv;
std::string formatAssetSize(std::uintmax_t bytes) {
    static constexpr std::array<const char*, 4> units{"B", "KB", "MB", "GB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0U;
    while (value >= 1024.0 && unit + 1U < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    char text[64]{};
    std::snprintf(text, sizeof(text), unit == 0U ? "%.0f %s" : "%.1f %s", value, units[unit]);
    return text;
}

void drawAssetIcon(unsigned int texture, EditorIcon icon, ImVec2 top, ImVec2 bottom,
                   ImU32 tint = IM_COL32(191, 216, 244, 255)) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float size = std::min(bottom.x - top.x, bottom.y - top.y) * 0.72f;
    const ImVec2 center((top.x + bottom.x) * 0.5f, (top.y + bottom.y) * 0.5f);
    draw->AddImage(static_cast<ImTextureID>(static_cast<std::uintptr_t>(texture)),
                   ImVec2(center.x - size * 0.5f, center.y - size * 0.5f),
                   ImVec2(center.x + size * 0.5f, center.y + size * 0.5f), iconUv(icon, false), iconUv(icon, true),
                   tint);
}

std::string fitAssetLabel(std::string label, float width) {
    if (ImGui::CalcTextSize(label.c_str()).x <= width) return label;
    while (!label.empty() && ImGui::CalcTextSize((label + "...").c_str()).x > width) {
        std::size_t end = label.size() - 1U;
        while (end > 0U && (static_cast<unsigned char>(label[end]) & 0xC0U) == 0x80U) --end;
        label.resize(end);
    }
    return label + "...";
}

bool drawAssetFolderCard(const std::filesystem::path& folder, float iconHeight, unsigned int icons, bool selected) {
    const float width = ImGui::GetContentRegionAvail().x;
    const float labelHeight = ImGui::GetTextLineHeightWithSpacing();
    ImGui::PushID(folder.generic_u8string().c_str());
    const bool activated = ImGui::Selectable("##FolderCard", selected, ImGuiSelectableFlags_AllowDoubleClick,
                                             ImVec2(width, iconHeight + labelHeight * 2.0f));
    const auto top = ImGui::GetItemRectMin();
    const auto bottom = ImGui::GetItemRectMax();
    if (icons != 0U) {
        drawAssetIcon(icons, EditorIcon::Folder, top, ImVec2(bottom.x, top.y + iconHeight),
                      IM_COL32(218, 174, 100, 255));
    }
    const auto label = fitAssetLabel(folder.filename().u8string(), width);
    ImGui::GetWindowDrawList()->AddText(
        ImVec2(top.x + (bottom.x - top.x - ImGui::CalcTextSize(label.c_str()).x) * 0.5f, top.y + iconHeight),
        ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", folder.generic_u8string().c_str());
    ImGui::PopID();
    return activated;
}
} // namespace

void Application::drawLogProfilePanel() {
    ImGui::TextWrapped("%s", statusMessage_.c_str());
    if (pendingModelImport_.has_value()) {
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - pendingModelImport_->startedAt)
                .count();
        const float activity = static_cast<float>(std::fmod(elapsed * 0.35, 1.0));
        ImGui::ProgressBar(activity, ImVec2(-1.0f, 0.0f), "Importing on CPU...");
    }
    ImGui::Separator();

    if (EditorUi::section("Runtime profile", true)) {
        ImGui::Text("CPU frame: %.2f ms", cpuFrameTimeMilliseconds_);
        if (renderer_->hasGpuFrameTime()) {
            ImGui::Text("GPU frame: %.3f ms", renderer_->gpuFrameTimeMilliseconds());
        } else {
            ImGui::TextDisabled("GPU frame: collecting...");
        }
        ImGui::Text("Draw calls: %zu | triangles: %zu | active passes: %zu", renderer_->drawCallCount(),
                    loadedTriangleCount_, renderer_->activePassNames().size());
        ImGui::Text("RenderTarget estimate: %.1f MiB | opaque traffic: %.1f MiB/frame",
                    static_cast<double>(renderer_->estimatedRenderMemoryBytes()) / (1024.0 * 1024.0),
                    static_cast<double>(renderer_->estimatedOpaqueTrafficBytesPerFrame()) / (1024.0 * 1024.0));
        if (lastLoadTotalMilliseconds_ > 0.0) {
            ImGui::TextDisabled("Last load: %.1f ms CPU + %.1f ms GPU = %.1f ms", lastCpuImportMilliseconds_,
                                lastGpuUploadMilliseconds_, lastLoadTotalMilliseconds_);
        }
        if (!renderer_->activePassNames().empty() && ImGui::TreeNode("GPU passes")) {
            for (std::size_t passIndex = 0; passIndex < renderer_->activePassNames().size(); ++passIndex) {
                const std::string& passName = renderer_->activePassNames()[passIndex];
                const auto timing =
                    std::find_if(renderer_->gpuPassTimings().begin(), renderer_->gpuPassTimings().end(),
                                 [&](const GpuPassTiming& candidate) { return candidate.name == passName; });
                if (timing != renderer_->gpuPassTimings().end()) {
                    ImGui::BulletText("%s: %.3f ms", passName.c_str(), timing->milliseconds);
                } else {
                    ImGui::BulletText("%s: collecting...", passName.c_str());
                }
            }
            ImGui::TreePop();
        }
    }

    drawDiagnostics();
}

void Application::drawAssetsPanel() {
    ImGui::SetNextWindowSizeConstraints(EditorUi::minimumDockedPanelSize, ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin(EditorUi::label("Project###Workspace"))) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginTabBar("WorkspaceTabs")) {
        const ImGuiTabItemFlags assetsTabFlags =
            focusAssetsTab_ ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        if (ImGui::BeginTabItem("Assets", nullptr, assetsTabFlags)) {
            focusAssetsTab_ = false;
            if (const auto* browser = assetBrowserCatalog(); browser == nullptr) {
                ImGui::TextWrapped(
                    "%s", EditorUi::chinese
                              ? "打开工程或场景，或先保存当前场景，即可浏览其资源。"
                              : "Open a project or scene, or save the current scene to browse its assets.");
                if (ImGui::Button(EditorUi::label("Open project or scene...")))
                    editorSession_.request(EditorCommand{EditorCommandType::OpenSceneDialog});
            } else {
                const auto& folders = browser->folders();
                const auto root = folders.at(std::filesystem::path{}).front();
                if (contentFolder_.empty() || folders.find(contentFolder_) == folders.end()) contentFolder_ = root;
                updateAssetThumbnail();
                const auto queueAssetAction = [&](const WorkspaceAssetRecord& asset) {
                    EditorCommand command;
                    switch (asset.category) {
                        case WorkspaceAssetCategory::Scenes:
                            command.type = EditorCommandType::OpenSceneAsset;
                            break;
                        case WorkspaceAssetCategory::Shaders:
                            command.type = EditorCommandType::OpenWorkspaceSource;
                            break;
                        case WorkspaceAssetCategory::Models:
                            command.type = EditorCommandType::ImportModelAsset;
                            break;
                        case WorkspaceAssetCategory::RenderJobs:
                            command.type = EditorCommandType::SelectRenderJobAsset;
                            break;
                        default:
                            return;
                    }
                    command.text = asset.path.u8string();
                    editorSession_.request(std::move(command));
                };
                const auto hasAssetAction = [](WorkspaceAssetCategory category) {
                    return category == WorkspaceAssetCategory::Scenes ||
                           category == WorkspaceAssetCategory::Shaders ||
                           category == WorkspaceAssetCategory::Models ||
                           category == WorkspaceAssetCategory::RenderJobs;
                };

                if (ImGui::ArrowButton("##ToggleAssetFolders",
                                       contentFoldersExpanded_ ? ImGuiDir_Left : ImGuiDir_Right)) {
                    contentFoldersExpanded_ = !contentFoldersExpanded_;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", contentFoldersExpanded_ ? "Collapse project folders"
                                                                    : "Expand project folders");
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(std::min(300.0f, ImGui::GetContentRegionAvail().x * 0.45f));
                ImGui::InputTextWithHint("##ContentSearch", "Search assets...", contentSearch_.data(),
                                         contentSearch_.size());
                ImGui::SameLine();
                if (ImGui::SmallButton("Refresh")) {
                    editorSession_.request(EditorCommand{EditorCommandType::RefreshAssetCatalog});
                }

                if (workspaceProject_) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(EditorUi::chinese ? "在资源管理器中打开###RevealContent"
                                                             : "Show Content###RevealContent")) {
                        WorkspaceFileRequest request;
                        std::string error;
                        if (!prepareWorkspaceFileRequest(workspaceProject_->content, true, request, error) ||
                            !launchWorkspaceFileRequest(request, error))
                            statusMessage_ = error;
                    }
                }
                if (!selectedWorkspaceFolder_.empty() && folders.find(selectedWorkspaceFolder_) == folders.end())
                    selectedWorkspaceFolder_.clear();
                const auto selectFolder = [&](const std::filesystem::path& folder) {
                    contentFolder_ = folder;
                    contentCategory_ = static_cast<int>(WorkspaceAssetCategory::Count);
                    contentExtensionFilter_.clear();
                    selectedWorkspaceFolder_.clear();
                    selectedWorkspaceAsset_.clear();
                };
                const auto activateFolderEntry = [&](const std::filesystem::path& folder) {
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) ||
                        ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
                        selectFolder(folder);
                    } else {
                        selectedWorkspaceFolder_ = folder;
                        selectedWorkspaceAsset_.clear();
                    }
                };
                const bool showFolderSidebar =
                    contentFoldersExpanded_ && ImGui::GetContentRegionAvail().x >= 530.0f;
                if (showFolderSidebar) {
                    const float sidebarWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.23f, 150.0f, 205.0f);
                    if (ImGui::BeginChild("AssetFolders", ImVec2(sidebarWidth, 0.0f), true)) {
                        if (workspaceProject_) {
                            ImGui::TextUnformatted(workspaceProject_->manifest.stem().u8string().c_str());
                            ImGui::Separator();
                        }
                        const auto drawFolders = [&](const auto& self,
                                                     const std::filesystem::path& parent) -> void {
                            const auto group = folders.find(parent);
                            if (group == folders.end()) return;
                            for (const auto& folder : group->second) {
                                const bool leaf = folders.at(folder).empty();
                                ImGuiTreeNodeFlags flags =
                                    ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
                                if (leaf) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
                                if (folder == contentFolder_) flags |= ImGuiTreeNodeFlags_Selected;
                                if (parent.empty()) flags |= ImGuiTreeNodeFlags_DefaultOpen;
                                ImGui::PushID(folder.generic_u8string().c_str());
                                const bool open =
                                    ImGui::TreeNodeEx("folder", flags, "%s", folder.filename().u8string().c_str());
                                if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) selectFolder(folder);
                                if (ImGui::IsItemHovered())
                                    ImGui::SetTooltip("%s", folder.generic_u8string().c_str());
                                if (open && !leaf) {
                                    self(self, folder);
                                    ImGui::TreePop();
                                }
                                ImGui::PopID();
                            }
                        };
                        drawFolders(drawFolders, {});
                    }
                    ImGui::EndChild();
                    ImGui::SameLine();
                    ImGui::BeginGroup();
                } else {
                    const auto current = contentFolder_.generic_u8string();
                    ImGui::SetNextItemWidth(std::min(245.0f, ImGui::GetContentRegionAvail().x));
                    if (ImGui::BeginCombo("##AssetFolder", current.c_str())) {
                        for (const auto& [folder, children] : folders) {
                            if (folder.empty()) continue;
                            if (ImGui::Selectable(folder.generic_u8string().c_str(), folder == contentFolder_))
                                selectFolder(folder);
                        }
                        ImGui::EndCombo();
                    }
                }

                if (contentFolder_ != root) {
                    if (ImGui::SmallButton(EditorUi::chinese ? "上一级###AssetFolderUp" : "Up###AssetFolderUp"))
                        selectFolder(contentFolder_.parent_path());
                    ImGui::SameLine();
                    ImGui::TextUnformatted(contentFolder_.generic_u8string().c_str());
                }
                const auto activeCategory = static_cast<WorkspaceAssetCategory>(contentCategory_);
                ImGui::SetNextItemWidth(std::min(155.0f, ImGui::GetContentRegionAvail().x));
                if (ImGui::BeginCombo("##AssetCategory", workspaceAssetCategoryName(activeCategory))) {
                    for (int index = static_cast<int>(WorkspaceAssetCategory::Count); index >= 0; --index) {
                        const auto category = static_cast<WorkspaceAssetCategory>(index);
                        if (ImGui::Selectable(workspaceAssetCategoryName(category), contentCategory_ == index)) {
                            contentCategory_ = index;
                            contentExtensionFilter_.clear();
                            selectedWorkspaceAsset_.clear();
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                const auto extensions = browser->extensions(activeCategory);
                ImGui::SetNextItemWidth(135.0f);
                const char* extensionPreview =
                    contentExtensionFilter_.empty() ? "All types" : contentExtensionFilter_.c_str();
                if (ImGui::BeginCombo("##AssetExtension", extensionPreview)) {
                    if (ImGui::Selectable("All types", contentExtensionFilter_.empty())) {
                        contentExtensionFilter_.clear();
                    }
                    for (const std::string& extension : extensions) {
                        if (ImGui::Selectable(extension.c_str(), contentExtensionFilter_ == extension)) {
                            contentExtensionFilter_ = extension;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(120.0f);
                const char* sortPreview = contentSortMode_ == 0 ? "Name" : "Size";
                if (ImGui::BeginCombo("##AssetSort", sortPreview)) {
                    if (ImGui::Selectable("Name", contentSortMode_ == 0)) contentSortMode_ = 0;
                    if (ImGui::Selectable("Size", contentSortMode_ == 1)) contentSortMode_ = 1;
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton(contentGridView_ ? "Grid: On" : "Grid: Off")) {
                    contentGridView_ = !contentGridView_;
                }

                const auto visibleAssets = browser->filter(
                    activeCategory, contentSearch_.data(), contentExtensionFilter_,
                    contentSortMode_ == 0 ? WorkspaceAssetSort::Name : WorkspaceAssetSort::Size, contentFolder_);
                const auto folderGroup = folders.find(contentFolder_);
                const std::vector<std::filesystem::path> noFolders;
                const auto& visibleFolders =
                    contentSearch_[0] == '\0' && folderGroup != folders.end() ? folderGroup->second : noFolders;
                if (contentGridView_) {
                    for (const WorkspaceAssetRecord* asset : visibleAssets) {
                        if (!asset->missing && isPreviewableAsset(asset->category) &&
                            uploadedThumbnails_.find(asset->path) == uploadedThumbnails_.end()) {
                            requestAssetThumbnail(*asset);
                            break;
                        }
                    }
                }
                const WorkspaceAssetRecord* selectedAsset = browser->find(selectedWorkspaceAsset_);
                if (selectedAsset && selectedAsset->relativePath.is_absolute()) selectedAsset = nullptr;
                const float reservedHeight = (activeCategory == WorkspaceAssetCategory::Models ? 86.0f : 0.0f) +
                                             (selectedAsset != nullptr ? 82.0f : 0.0f);
                const float resultHeight = std::max(80.0f, ImGui::GetContentRegionAvail().y - reservedHeight);
                if (ImGui::BeginChild("AssetResults", ImVec2(0.0f, resultHeight), true)) {
                    if (visibleAssets.empty() && visibleFolders.empty()) {
                        ImGui::TextDisabled("%s", EditorUi::chinese ? "当前目录没有匹配的资源。"
                                                                    : "No matching assets in this folder.");
                    } else if (contentGridView_) {
                        const float cardWidth = 116.0f;
                        const ImVec2 iconSize(64.0f, 64.0f);
                        const int columns =
                            std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / cardWidth));
                        if (ImGui::BeginTable("AssetGrid", columns, ImGuiTableFlags_SizingStretchSame)) {
                            for (const auto& folder : visibleFolders) {
                                ImGui::TableNextColumn();
                                if (drawAssetFolderCard(folder, iconSize.y, editorIconTexture_,
                                                        folder == selectedWorkspaceFolder_))
                                    activateFolderEntry(folder);
                            }
                            for (const WorkspaceAssetRecord* asset : visibleAssets) {
                                ImGui::TableNextColumn();
                                ImGui::PushID(asset->relativePath.generic_u8string().c_str());
                                const bool selected = selectedWorkspaceAsset_ == asset->path;
                                const auto thumbnail = uploadedThumbnails_.find(asset->path);
                                const float columnLeft = ImGui::GetCursorPosX();
                                const float labelWidth = ImGui::GetContentRegionAvail().x;
                                ImGui::SetCursorPosX(columnLeft + std::max(0.0f, (labelWidth - iconSize.x) * 0.5f));
                                if (asset->category == WorkspaceAssetCategory::Scenes && editorIconTexture_ != 0U) {
                                    ImGui::InvisibleButton("##SceneFileIcon", iconSize);
                                    drawAssetIcon(editorIconTexture_, EditorIcon::Scene, ImGui::GetItemRectMin(),
                                                  ImGui::GetItemRectMax());
                                } else if (thumbnail != uploadedThumbnails_.end() &&
                                           thumbnail->second.texture != 0U) {
                                    ImGui::Image(static_cast<ImTextureID>(
                                                     static_cast<std::uintptr_t>(thumbnail->second.texture)),
                                                 iconSize);
                                } else {
                                    ImGui::InvisibleButton("##ThumbnailPlaceholder", iconSize);
                                    const ImVec2 top = ImGui::GetItemRectMin();
                                    const ImVec2 bottom = ImGui::GetItemRectMax();
                                    if (editorIconTexture_ != 0U) {
                                        const EditorIcon icon =
                                            asset->category == WorkspaceAssetCategory::Models ? EditorIcon::Model
                                            : asset->category == WorkspaceAssetCategory::Textures ||
                                                    asset->category == WorkspaceAssetCategory::Hdri
                                                ? EditorIcon::Image
                                                : EditorIcon::Scene;
                                        drawAssetIcon(editorIconTexture_, icon, top, bottom);
                                    } else {
                                        ImGui::GetWindowDrawList()->AddText(
                                            ImVec2(top.x + 9.0f, top.y + 23.0f), IM_COL32(196, 207, 221, 255),
                                            workspaceAssetCategoryBadge(asset->category));
                                    }
                                    if (thumbnail != uploadedThumbnails_.end() &&
                                        !thumbnail->second.error.empty() && ImGui::IsItemHovered()) {
                                        ImGui::SetTooltip("%s", thumbnail->second.error.c_str());
                                    }
                                }
                                if (selected)
                                    ImGui::GetWindowDrawList()->AddRect(
                                        ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                        IM_COL32(191, 216, 244, 255), 6.0f, 0, 2.0f);
                                if (ImGui::IsItemClicked()) {
                                    selectedWorkspaceFolder_.clear();
                                    selectedWorkspaceAsset_ = asset->path;
                                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                                        queueAssetAction(*asset);
                                }
                                if (ImGui::IsItemHovered()) {
                                    ImGui::SetTooltip("%s", asset->relativePath.generic_u8string().c_str());
                                }
                                ImGui::SetCursorPosX(columnLeft);
                                const auto cardLabel = fitAssetLabel(
                                    (asset->missing ? "[Missing] " : "") + asset->displayName, labelWidth);
                                if (ImGui::InvisibleButton("##CardLabel",
                                                           ImVec2(labelWidth, ImGui::GetTextLineHeight()))) {
                                    selectedWorkspaceFolder_.clear();
                                    selectedWorkspaceAsset_ = asset->path;
                                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                        queueAssetAction(*asset);
                                    }
                                }
                                const ImVec2 labelTop = ImGui::GetItemRectMin();
                                ImGui::GetWindowDrawList()->AddText(
                                    ImVec2(labelTop.x + std::max(0.0f, (labelWidth -
                                                                        ImGui::CalcTextSize(cardLabel.c_str()).x) *
                                                                           0.5f),
                                           labelTop.y),
                                    ImGui::GetColorU32(ImGuiCol_Text), cardLabel.c_str());
                                if (ImGui::IsItemHovered()) {
                                    ImGui::SetTooltip("%s", asset->relativePath.generic_u8string().c_str());
                                }
                                const std::string sizeLabel = asset->extension == ".shadermaterial"
                                                                  ? "ShaderMaterial"
                                                                  : workspaceAssetCategoryBadge(asset->category);
                                ImGui::SetCursorPosX(
                                    columnLeft +
                                    std::max(0.0f, (labelWidth - ImGui::CalcTextSize(sizeLabel.c_str()).x) * 0.5f));
                                ImGui::TextDisabled("%s", sizeLabel.c_str());
                                ImGui::PopID();
                            }
                            ImGui::EndTable();
                        }
                    } else if (ImGui::BeginTable("AssetList", 4,
                                                 ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                                     ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
                        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 72.0f);
                        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 210.0f);
                        ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 82.0f);
                        ImGui::TableHeadersRow();
                        for (const auto& folder : visibleFolders) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::TextUnformatted(EditorUi::chinese ? "文件夹" : "Folder");
                            ImGui::TableSetColumnIndex(1);
                            ImGui::PushID(folder.generic_u8string().c_str());
                            if (ImGui::Selectable(
                                    folder.filename().u8string().c_str(), folder == selectedWorkspaceFolder_,
                                    ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick))
                                activateFolderEntry(folder);
                            ImGui::PopID();
                            ImGui::TableSetColumnIndex(2);
                            ImGui::TextUnformatted(folder.generic_u8string().c_str());
                        }
                        for (const WorkspaceAssetRecord* asset : visibleAssets) {
                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0);
                            ImGui::TextUnformatted(workspaceAssetCategoryBadge(asset->category));
                            ImGui::TableSetColumnIndex(1);
                            ImGui::PushID(asset->relativePath.generic_u8string().c_str());
                            const auto assetLabel = (asset->missing ? "[Missing] " : "") + asset->displayName;
                            if (ImGui::Selectable(assetLabel.c_str(), selectedWorkspaceAsset_ == asset->path,
                                                  ImGuiSelectableFlags_SpanAllColumns)) {
                                selectedWorkspaceFolder_.clear();
                                selectedWorkspaceAsset_ = asset->path;
                                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                    queueAssetAction(*asset);
                                }
                            }
                            if (scrollWorkspaceSelection_ && selectedWorkspaceAsset_ == asset->path) {
                                ImGui::SetScrollHereY(.5f);
                                scrollWorkspaceSelection_ = false;
                            }

                            ImGui::PopID();
                            ImGui::TableSetColumnIndex(2);
                            ImGui::TextUnformatted(asset->relativePath.generic_u8string().c_str());
                            if (ImGui::IsItemHovered())
                                ImGui::SetTooltip("%s", asset->path.generic_u8string().c_str());
                            ImGui::TableSetColumnIndex(3);
                            ImGui::TextUnformatted(asset->missing ? "Missing"
                                                                  : formatAssetSize(asset->sizeBytes).c_str());
                        }
                        ImGui::EndTable();
                    }
                }
                ImGui::EndChild();

                if (selectedAsset != nullptr) {
                    ImGui::SeparatorText(EditorUi::label("Asset details"));
                    ImGui::Text("%s | %s", workspaceAssetCategoryBadge(selectedAsset->category),
                                selectedAsset->displayName.c_str());
                    ImGui::TextDisabled("%s | %s | preview %016llx",
                                        selectedAsset->relativePath.generic_u8string().c_str(),
                                        formatAssetSize(selectedAsset->sizeBytes).c_str(),
                                        static_cast<unsigned long long>(selectedAsset->previewCacheKey));
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!hasAssetAction(selectedAsset->category));
                    const char* actionLabel =
                        selectedAsset->category == WorkspaceAssetCategory::Shaders      ? "Open source"
                        : selectedAsset->category == WorkspaceAssetCategory::Scenes     ? "Open Scene"
                        : selectedAsset->category == WorkspaceAssetCategory::Models     ? "Import Model"
                        : selectedAsset->category == WorkspaceAssetCategory::RenderJobs ? "Check Job"
                                                                                        : "Read-only metadata";
                    if (ImGui::Button(actionLabel)) queueAssetAction(*selectedAsset);
                    ImGui::EndDisabled();
                }

                if (activeCategory == WorkspaceAssetCategory::Models) {
                    ImGui::SeparatorText(EditorUi::label("Import external model"));
                    ImGui::SetNextItemWidth(std::max(200.0f, ImGui::GetContentRegionAvail().x - 260.0f));
                    ImGui::InputText("##ModelPath", modelPathBuffer_.data(), modelPathBuffer_.size());
                    ImGui::SameLine();
                    const bool loadInProgress = pendingModelImport_.has_value();
                    ImGui::BeginDisabled(loadInProgress);
                    if (ImGui::Button(EditorUi::label("Browse..."))) {
                        std::string dialogError;
                        const auto selected = openModelFileDialog(dialogError);
                        if (selected.has_value()) {
                            const std::string selectedPath = selected->string();
                            std::snprintf(modelPathBuffer_.data(), modelPathBuffer_.size(), "%s",
                                          selectedPath.c_str());
                            EditorCommand command{EditorCommandType::ImportModelAsset};
                            command.text = selected->u8string();
                            editorSession_.request(std::move(command));
                        } else if (!dialogError.empty()) {
                            statusMessage_ = "Open failed: " + dialogError;
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(EditorUi::label("Load entered path"))) {
                        EditorCommand command{EditorCommandType::ImportModelAsset};
                        command.text = std::filesystem::u8path(modelPathBuffer_.data()).u8string();
                        editorSession_.request(std::move(command));
                    }
                    ImGui::EndDisabled();
                }
                if (showFolderSidebar) ImGui::EndGroup();
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Console", nullptr, focusLogTab_ ? ImGuiTabItemFlags_SetSelected : 0)) {
            focusLogTab_ = false;
            drawLogProfilePanel();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

const WorkspaceAssetCatalog* Application::assetBrowserCatalog() {
    if (workspaceProject_) return &workspaceAssets_;
    auto root = currentScenePath_.parent_path();

    if (root != standaloneAssetRoot_) {
        std::string error;
        if (!root.empty() && !standaloneAssets_.mountProjectContent(root, error)) {
            ImGui::TextWrapped("%s", error.c_str());
            return nullptr;
        }
        if (root.empty()) standaloneAssets_ = {};
        standaloneAssetRoot_ = root;
        contentFolder_.clear();
        selectedWorkspaceFolder_.clear();
        if (!standaloneAssets_.find(selectedWorkspaceAsset_)) selectedWorkspaceAsset_.clear();
        contentCategory_ = static_cast<int>(WorkspaceAssetCategory::Count);
        contentSearch_.fill(0);
        contentExtensionFilter_.clear();
        updateWorkspaceAssetViews();
    }
    return root.empty() ? nullptr : &standaloneAssets_;
}

void Application::updateWorkspaceAssetViews() {
    std::vector<std::filesystem::path> models;
    std::vector<std::filesystem::path> scenes;
    for (const WorkspaceAssetRecord& asset : workspaceAssets_.records()) {
        if (asset.category == WorkspaceAssetCategory::Models)
            models.push_back(asset.path);
        else if (asset.category == WorkspaceAssetCategory::Scenes)
            scenes.push_back(asset.path);
    }
    availableModels_ = std::move(models);
    availableScenes_ = std::move(scenes);
    unsupportedModelCount_ = 0U;
    thumbnailCacheGeneration_ = workspaceAssets_.generation();
    std::map<std::filesystem::path, std::uint64_t> keys;
    for (const WorkspaceAssetRecord& asset : workspaceAssets_.records()) {
        if (isPreviewableAsset(asset.category)) {
            keys.emplace(asset.path, assetThumbnailContentKey(asset));
        }
    }
    if (!workspaceProject_) {
        for (const auto& asset : standaloneAssets_.records()) {
            if (isPreviewableAsset(asset.category))
                keys.insert_or_assign(asset.path, assetThumbnailContentKey(asset));
        }
    }
    thumbnailKeys_ = std::move(keys);
    for (auto it = uploadedThumbnails_.begin(); it != uploadedThumbnails_.end();) {
        const auto current = thumbnailKeys_.find(it->first);
        if (current == thumbnailKeys_.end() || current->second != it->second.key) {
            if (it->second.texture != 0U) glDeleteTextures(1, &it->second.texture);
            it = uploadedThumbnails_.erase(it);
        } else {
            ++it;
        }
    }
    if (!selectedWorkspaceAsset_.empty() && workspaceAssets_.find(selectedWorkspaceAsset_) == nullptr &&
        (workspaceProject_ || !standaloneAssets_.find(selectedWorkspaceAsset_))) {
        selectedWorkspaceAsset_.clear();
    }
}

void Application::updateAssetThumbnail() {
    if (!pendingThumbnail_.valid() ||
        pendingThumbnail_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    PendingThumbnail result = pendingThumbnail_.get();
    const auto current = thumbnailKeys_.find(result.path);
    if (current == thumbnailKeys_.end() || current->second != result.key) return;
    UploadedThumbnail uploaded;
    uploaded.key = result.key;
    uploaded.error = result.image.error;
    if (result.image.error.empty() && !result.image.rgba.empty()) {
        GLint previousTexture = 0;
        GLint previousAlignment = 4;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
        glGenTextures(1, &uploaded.texture);
        glBindTexture(GL_TEXTURE_2D, uploaded.texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, AssetThumbnail::width, AssetThumbnail::height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, result.image.rgba.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
    }
    uploadedThumbnails_[result.path] = uploaded;
}

void Application::requestAssetThumbnail(const WorkspaceAssetRecord& asset) {
    if (!isPreviewableAsset(asset.category)) return;
    const auto key = thumbnailKeys_.find(asset.path);
    if (key == thumbnailKeys_.end()) return;
    const auto ready = uploadedThumbnails_.find(asset.path);
    if (ready != uploadedThumbnails_.end() && ready->second.key == key->second) return;
    if (pendingThumbnail_.valid()) return;
    const WorkspaceAssetRecord copy = asset;
    const std::uint64_t contentKey = key->second;
    const std::filesystem::path cache = sourceRoot_ / ".cache" / "asset-thumbnails";
    pendingThumbnail_ = std::async(std::launch::async, [copy, contentKey, cache] {
        PendingThumbnail result;
        result.path = copy.path;
        result.key = contentKey;
        try {
            result.image = loadOrGenerateAssetThumbnail(copy, contentKey, cache);
        } catch (const std::exception& exception) {
            result.image.error = exception.what();
        }
        return result;
    });
}
