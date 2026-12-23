#include "app/Application.h"
#include "app/EditorUi.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>

namespace {
using glm::vec2;
using glm::vec3;
ImVec2 screen(vec2 p) {
    return {p.x, p.y};
}
vec2 point(ImVec2 p) {
    return {p.x, p.y};
}
constexpr ImU32 colors[] = {IM_COL32(255, 73, 66, 255), IM_COL32(99, 220, 78, 255), IM_COL32(64, 151, 255, 255)};
constexpr ImU32 highlight = IM_COL32(255, 218, 45, 255);
constexpr ImU32 edge = IM_COL32(15, 19, 25, 215);
constexpr int center = 3;
constexpr float radius = 70.0f;
} // namespace

void Application::requestTransform(SceneEntityId id, const SceneTransform& value) {
    EditorCommand command{EditorCommandType::SetEntityTransform, id};
    command.transform.translation = {value.translation.x, value.translation.y, value.translation.z};
    command.transform.rotationDegrees = {value.rotationDegrees.x, value.rotationDegrees.y, value.rotationDegrees.z};
    command.transform.scale = {value.scale.x, value.scale.y, value.scale.z};
    editorSession_.request(std::move(command));
}

void Application::drawTransformTools() {
    const auto& io = ImGui::GetIO();
    const bool shortcuts = !transformDrag_ && (ImGui::IsWindowHovered() || ImGui::IsWindowFocused()) &&
                           !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && !io.KeySuper &&
                           !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Right) &&
                           !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
    constexpr ImGuiKey shortcutsByMode[] = {ImGuiKey_W, ImGuiKey_E, ImGuiKey_R};
    if (shortcuts) {
        for (int i = 0; i < 3; ++i) {
            if (!ImGui::IsKeyPressed(shortcutsByMode[i], false)) continue;
            transformMode_ = static_cast<TransformMode>(i);
            showTransform_ = true;
        }
    }
    const char* tips[] = {"Move | Drag center in view plane", "Rotate | Drag a ring",
                          "Scale | Drag center uniformly"};
    const char* zh[] = {"移动 | 拖动中心自由移动", "旋转 | 拖动圆环", "缩放 | 拖动中心等比缩放"};
    for (int i = 0; i < 3; ++i) {
        ImGui::SameLine();
        bool active = showTransform_ && int(transformMode_) == i;
        if (EditorUi::toolbarToggle(ImGui::GetKeyName(shortcutsByMode[i]), &active) && !transformDrag_) {
            transformMode_ = static_cast<TransformMode>(i);
            showTransform_ = active;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", EditorUi::chinese ? zh[i] : tips[i]);
    }
}

// Draw on the viewport image, so handles never enter the render target or temporal history.
bool Application::drawTransformGizmo(const Camera& camera, float aspect) {
    auto& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const auto* entity = scene_.find(selectedSceneEntity_);
    const bool rotating = transformMode_ == TransformMode::Rotate;
    const bool scaling = transformMode_ == TransformMode::Scale;
    if (!showTransform_ || hideSelectionOutlineForAutomation_ || !entity || !entity->visible ||
        !entity->enabledByPreset || (scaling && (entity->light || entity->rigidBody)) ||
        editorSession_.activity() != EditorActivity::Edit) {
        transformDrag_.reset();
        return false;
    }
    if (transformDrag_ && transformDrag_->entity != entity->id) transformDrag_.reset();
    if (transformDrag_ && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        requestTransform(entity->id, transformDrag_->start);
        transformDrag_.reset();
        return true;
    }
    if (!io.MouseDown[0] && !ImGui::IsMouseReleased(0)) transformDrag_.reset();

    const auto* parent = scene_.find(entity->parent);
    const glm::mat4 parentWorld = parent ? parent->worldTransform : glm::mat4(1);
    const glm::mat4 view = camera.viewMatrix();
    const glm::mat4 projection = camera.projectionMatrix(aspect);
    // Pivot precedes asset normalization. Translate in parent space, rotate/scale in local space.
    const glm::vec4 pivot = view * parentWorld * glm::vec4(entity->transform.translation, 1);
    const glm::vec4 clip = projection * pivot;
    if (clip.w <= 0.001f || std::abs(clip.z) > clip.w) {
        transformDrag_.reset();
        return false;
    }
    const vec2 size = point(ImGui::GetItemRectSize());
    const vec2 origin = point(ImGui::GetItemRectMin()) + size * (vec2(.5f) + vec2(.5f, -.5f) * vec2(clip) / clip.w);
    const vec2 mouse = point(io.MousePos);
    const vec2 pixels = .5f * size * vec2(projection[0][0], -projection[1][1]) / clip.w;
    const glm::mat3 toView = glm::mat3(view * parentWorld);
    if (std::abs(glm::determinant(toView)) < 1e-10f || size.x < 2 || size.y < 2) return false;
    const auto& start = transformDrag_ ? transformDrag_->start : entity->transform;
    const glm::quat rotation(glm::radians(start.rotationDegrees));
    const glm::mat3 basis =
        toView * (transformMode_ == TransformMode::Move ? glm::mat3(1) : glm::mat3_cast(rotation));
    // Perspective derivative at the pivot. Keep handles a fixed screen size as the camera zooms.
    auto project = [&](vec3 v) { return pixels * (vec2(v) + vec2(pivot) * (v.z / clip.w)); };
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), true);
    int hit = -1;
    float nearest = 8.0f;
    vec2 direction(0);
    float units = 0;
    auto test = [&](int axis, vec2 a, vec2 b, float step) {
        const vec2 segment = b - a;
        const float length = glm::length(segment);
        if (!hovered || length < .01f) return;
        const vec2 tangent = segment / length;
        const float distance =
            glm::length(mouse - a - tangent * std::clamp(glm::dot(mouse - a, tangent), 0.f, length));
        if (distance < nearest) {
            hit = axis;
            nearest = distance;
            direction = tangent;
            units = step;
        }
    };
    constexpr int segments = 72;
    vec2 paths[3][segments + 1];
    int counts[3]{};
    for (int i = 0; i < 3; ++i) {
        if (rotating) {
            const vec3 a = glm::normalize(basis[(i + 1) % 3]), b = glm::normalize(basis[(i + 2) % 3]);
            const float scale = radius / std::abs(pixels.y);
            for (int j = 0; j <= segments; ++j) {
                const float angle = glm::two_pi<float>() * j / segments;
                paths[i][j] = origin + scale * project(a * std::cos(angle) + b * std::sin(angle));
                if (j) test(i, paths[i][j - 1], paths[i][j], 1.f / radius);
            }
            counts[i] = segments + 1;
        } else {
            const vec2 projected = project(basis[i]);
            const float length = glm::length(projected);
            if (length < .1f * glm::length(basis[i]) * std::abs(pixels.y)) continue;
            const auto axis = projected / length;
            paths[i][0] = origin + axis * 11.f;
            paths[i][1] = origin + axis * radius;
            counts[i] = 2;
            test(i, paths[i][0], paths[i][1], 1.f / length);
        }
    }
    if (hovered && !rotating && glm::distance(mouse, origin) <= 11.f) hit = center;
    if (hit >= 0 && !transformDrag_ && ImGui::IsMouseClicked(0)) {
        ImGui::SetWindowFocus();
        transformDrag_ = TransformDrag{entity->id, hit, start, mouse, direction, units};
    }
    const int active = transformDrag_ ? transformDrag_->axis : hit;
    if (active >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    for (int i = 0; i < 3; ++i) {
        if (!counts[i]) continue;
        const auto color = (active == i || (scaling && active == center)) ? highlight : colors[i];
        for (int j = 1; j < counts[i]; ++j) {
            const auto a = screen(paths[i][j - 1]), b = screen(paths[i][j]);
            draw->AddLine(a, b, edge, 4.f);
            draw->AddLine(a, b, color, 2.5f);
        }
        if (rotating) continue;
        const auto tip = paths[i][1];
        if (scaling) {
            draw->AddRectFilled(screen(tip - vec2(6)), screen(tip + vec2(6)), edge);
            draw->AddRectFilled(screen(tip - vec2(5)), screen(tip + vec2(5)), color);
        } else {
            const vec2 axis = (tip - origin) / radius, side(-axis.y, axis.x);
            draw->AddTriangleFilled(screen(tip + axis * 5.f), screen(tip - axis * 11.f + side * 6.f),
                                    screen(tip - axis * 11.f - side * 6.f), color);
        }
    }
    if (!rotating) {
        draw->AddCircleFilled(screen(origin), 9.f, edge);
        draw->AddCircle(screen(origin), 7.f, active == center ? highlight : IM_COL32_WHITE, 24, 2.f);
        draw->AddCircleFilled(screen(origin), 2.f, active == center ? highlight : IM_COL32_WHITE);
    }
    draw->PopClipRect();
    if (!transformDrag_) return false;

    const auto& drag = *transformDrag_;
    if (ImGui::IsMousePosValid() && (io.MouseDelta.x || io.MouseDelta.y)) {
        const auto delta = mouse - drag.mouse;
        const float along = glm::dot(delta, drag.direction);
        auto value = drag.start;
        if (scaling) {
            const bool uniform = drag.axis == center;
            const float factor = std::exp2((uniform ? delta.x - delta.y : along) / 100.f);
            const auto s = value.scale;
            if (uniform) {
                const float lower = .01f / std::min({s.x, s.y, s.z});
                const float upper = 100.f / std::max({s.x, s.y, s.z});
                if (lower <= upper) value.scale *= std::clamp(factor, lower, upper);
            } else
                value.scale[drag.axis] *= factor;
            value.scale = glm::clamp(value.scale, vec3(.01f), vec3(100.f));
        } else if (rotating) {
            const auto turn = glm::angleAxis(along * drag.unitsPerPixel, glm::mat3(1)[drag.axis]);
            value.rotationDegrees = glm::degrees(glm::eulerAngles(rotation * turn));
        } else if (drag.axis == center) {
            value.translation += glm::inverse(toView) * vec3(delta / pixels, 0);
        } else
            value.translation[drag.axis] += along * drag.unitsPerPixel;
        requestTransform(entity->id, value);
    }
    if (!io.MouseDown[0]) transformDrag_.reset();
    return true;
}
