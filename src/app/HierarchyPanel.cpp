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
#include <functional>

void Application::drawScenePanel() {
    ImGui::SetNextWindowSizeConstraints(EditorUi::minimumDockedPanelSize, ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin(EditorUi::label("Hierarchy###Hierarchy"))) {
        ImGui::End();
        return;
    }

    const std::string sceneName = currentScenePath_.empty() ? (EditorUi::chinese ? "未命名场景" : "Untitled Scene")
                                                            : currentScenePath_.stem().u8string();
    ImGui::TextDisabled("%s", sceneName.c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && !currentScenePath_.empty()) {
        ImGui::SetTooltip("%s", currentScenePath_.u8string().c_str());
    }
    ImGui::BeginDisabled(pendingModelImport_.has_value());
    if (ImGui::Button(EditorUi::chinese ? "添加灯光" : "Add Light")) ImGui::OpenPopup("AddSceneLight");
    const bool lightUi =
        std::getenv("MYRENDERER_LIGHT_UI_INTERACTION") != nullptr && !pendingModelImport_.has_value();
    if (lightUi && lightUiInteractionPhase_ < 2) {
        auto& io = ImGui::GetIO();
        if (lightUiInteractionPhase_ == 0) {
            const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            io.AddFocusEvent(true);
            io.AddMousePosEvent((a.x + b.x) / 2, (a.y + b.y) / 2);
            io.AddMouseButtonEvent(0, true);
        } else
            io.AddMouseButtonEvent(0, false);
        ++lightUiInteractionPhase_;
    } else if (lightUi && lightUiInteractionPhase_ >= 4 && !lightUiInteractionComplete_) {
        const auto* selected = scene_.find(selectedSceneEntity_);
        if (selected && selected->light && selected->light->type == LocalLightType::Point) {
            lightUiInteractionComplete_ = true;
            std::cout << "Light entity UI interaction: PASS (Add Light -> Point)\n";
        }
    }

    if (ImGui::BeginPopup("AddSceneLight")) {
        if (ImGui::MenuItem("Point Light"))
            editorSession_.request(EditorCommand{EditorCommandType::AddLightEntity, 0U, 0U});
        if (lightUi && lightUiInteractionPhase_ == 2 && !ImGui::IsWindowAppearing()) {
            const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            ImGui::GetIO().AddMousePosEvent((a.x + b.x) / 2, (a.y + b.y) / 2);
            ImGui::GetIO().AddMouseButtonEvent(0, true);
            ++lightUiInteractionPhase_;
        } else if (lightUi && lightUiInteractionPhase_ == 3) {
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            ++lightUiInteractionPhase_;
        }

        if (ImGui::MenuItem("Spot Light"))
            editorSession_.request(EditorCommand{EditorCommandType::AddLightEntity, 0U, 1U});
        ImGui::EndPopup();
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    if (!scene_.entities().empty()) {
        const char* rootLabel =
            EditorUi::chinese ? "场景根节点（拖放对象到此）" : "Scene root (drop an object here)";
        ImGui::Selectable(rootLabel, false, ImGuiSelectableFlags_SpanAvailWidth);
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MYRENDERER_SCENE_ENTITY")) {
                if (payload->DataSize == sizeof(SceneEntityId)) {
                    const auto id = *static_cast<const SceneEntityId*>(payload->Data);
                    editorSession_.request(
                        EditorCommand{EditorCommandType::SetEntityParent, id, invalidSceneEntityId});
                }
            }
            ImGui::EndDragDropTarget();
        }

        std::unordered_map<SceneEntityId, std::vector<const SceneEntity*>> children;
        std::vector<const SceneEntity*> roots;
        for (const SceneEntity& entity : scene_.entities()) {
            if (!entity.enabledByPreset) continue;
            const SceneEntity* parent = scene_.find(entity.parent);
            if (parent != nullptr && parent->enabledByPreset)
                children[entity.parent].push_back(&entity);
            else
                roots.push_back(&entity);
        }
        const auto drawEntity = [&](const auto& self, const SceneEntity& entity) -> void {
            const std::string stableId = std::to_string(entity.id);
            ImGui::PushID(stableId.c_str());
            bool visible = entity.visible;
            if (EditorUi::Checkbox("##Visibility", &visible)) {
                editorSession_.request(
                    EditorCommand{EditorCommandType::SetEntityVisibility, entity.id, 0U, visible});
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", EditorUi::chinese ? (visible ? "可见" : "隐藏")
                                                          : (visible ? "Visible" : "Hidden"));
            }
            ImGui::SameLine(0.0f, 4.0f);
            const auto childIt = children.find(entity.id);
            const bool hasChildren = childIt != children.end() && !childIt->second.empty();
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                                       (selectedSceneEntity_ == entity.id ? ImGuiTreeNodeFlags_Selected : 0);
            if (hasChildren)
                flags |= ImGuiTreeNodeFlags_DefaultOpen;
            else
                flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            const bool open = ImGui::TreeNodeEx(
                "##SceneEntity", flags, "%s%s",
                entity.light ? (entity.light->type == LocalLightType::Spot ? "[Spot] " : "[Point] ") : "",
                EditorUi::entityName(entity.name));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) ||
                (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
                selectEntity(entity.id);
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", EditorUi::entityName(entity.name));
            if (ImGui::BeginDragDropSource()) {
                const SceneEntityId id = entity.id;
                ImGui::SetDragDropPayload("MYRENDERER_SCENE_ENTITY", &id, sizeof(id));
                ImGui::TextUnformatted(EditorUi::entityName(entity.name));
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MYRENDERER_SCENE_ENTITY")) {
                    if (payload->DataSize == sizeof(SceneEntityId)) {
                        const auto id = *static_cast<const SceneEntityId*>(payload->Data);
                        if (id != entity.id) {
                            editorSession_.request(
                                EditorCommand{EditorCommandType::SetEntityParent, id, entity.id});
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
            const float nameWidth = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 28.0f;
            if (ImGui::CalcTextSize(EditorUi::entityName(entity.name)).x > nameWidth) {
                ImGui::TextWrapped("%s", EditorUi::entityName(entity.name));
            }
            if (hasChildren && open) {
                for (const SceneEntity* child : childIt->second) self(self, *child);
                ImGui::TreePop();
            }
            ImGui::PopID();
        };
        for (const SceneEntity* root : roots) drawEntity(drawEntity, *root);

        ImGui::Separator();
        ImGui::BeginDisabled(selectedSceneEntity_ == invalidSceneEntityId);
        if (ImGui::Button(EditorUi::label("Duplicate selected"))) {
            editorSession_.request(EditorCommand{EditorCommandType::DuplicateEntity,
                                                 static_cast<std::uint64_t>(selectedSceneEntity_)});
        }
        ImGui::SameLine();
        if (ImGui::Button(EditorUi::label("Delete"))) {
            editorSession_.request(
                EditorCommand{EditorCommandType::DeleteEntity, static_cast<std::uint64_t>(selectedSceneEntity_)});
        }
        ImGui::EndDisabled();
        if (SceneEntity* selected = scene_.find(selectedSceneEntity_)) {
            const char* parentName = EditorUi::chinese ? "无" : "None";
            if (const SceneEntity* parent = scene_.find(selected->parent)) parentName = EditorUi::entityName(parent->name);
            if (ImGui::BeginCombo(EditorUi::label("Parent"), parentName)) {
                if (ImGui::Selectable(EditorUi::label("None"), selected->parent == invalidSceneEntityId)) {
                    editorSession_.request(EditorCommand{EditorCommandType::SetEntityParent,
                                                         static_cast<std::uint64_t>(selected->id),
                                                         static_cast<std::uint64_t>(invalidSceneEntityId)});
                }
                for (const SceneEntity& candidate : scene_.entities()) {
                    if (candidate.id == selected->id) continue;
                    ImGui::PushID(&candidate);
                    const bool isParent = candidate.id == selected->parent;
                    if (ImGui::Selectable(EditorUi::entityName(candidate.name), isParent)) {
                        editorSession_.request(EditorCommand{EditorCommandType::SetEntityParent,
                                                             static_cast<std::uint64_t>(selected->id),
                                                             static_cast<std::uint64_t>(candidate.id)});
                    }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
        }
        if (EditorUi::section("Scene statistics")) {
            ImGui::TextDisabled("Entities: %zu", scene_.size());
            ImGui::TextDisabled("Meshes: %zu", loadedMeshCount_);
            ImGui::TextDisabled("Submeshes: %zu", loadedSubmeshCount_);
            ImGui::TextDisabled("Vertices: %zu", loadedVertexCount_);
            ImGui::TextDisabled("Triangles: %zu", loadedTriangleCount_);
            if (lightStressDemoEnabled_) {
                ImGui::TextDisabled("Local lights: %zu", rendererSettings_.localLights.size());
            }
            if (instanceStressDemoEnabled_) {
                ImGui::TextDisabled("Visible / culled: %zu / %zu", renderer_->visibleInstanceCount(),
                                    renderer_->culledInstanceCount());
            }
        }
    } else {
        ImGui::TextDisabled("%s", EditorUi::chinese ? "场景为空" : "Scene is empty");
    }

    if (ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        editorSession_.request(
            EditorCommand{EditorCommandType::DeleteEntity, static_cast<std::uint64_t>(selectedSceneEntity_)});
    }
    ImGui::End();
}
