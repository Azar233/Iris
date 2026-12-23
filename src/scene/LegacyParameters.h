#pragma once
// Serialized values in legacy Scene / Job files; no registry or module execution.
#include <string>
#include <vector>
#include <glm/vec3.hpp>

enum class ModuleParameterType {
    Bool = 0,
    Int,
    Float,
    Color,
    Enum,
    Asset
};

struct ModuleParameterValue {
    ModuleParameterType type{ModuleParameterType::Float};
    bool boolean{false};
    int integer{0};
    float number{0.0f};
    glm::vec3 color{1.0f};
    // Asset path, or the selected Enum label.
    std::string text;
};

// One persisted override. `overrides()` reports only parameters whose current
// value differs from the registered default, so a scene round trip stays minimal
// and deterministic.
struct ModuleParameterOverride {
    std::string id;
    ModuleParameterValue value;
};
