#pragma once
// Read-only compatibility data for old Scene files. No factories, GPU services or execution.
#include "scene/LegacyParameters.h"
#include <cmath>
#include <string>

namespace iris {
inline constexpr float shaderSceneMaximumTimeStep = 0.25f;
struct ShaderSceneHistoryPolicy {
    bool resetOnParameters{true};
    bool resetOnCamera{true};
    float maximumTimeStep{shaderSceneMaximumTimeStep};
};
inline bool operator==(const ShaderSceneHistoryPolicy& a, const ShaderSceneHistoryPolicy& b) {
    return a.resetOnParameters == b.resetOnParameters && a.resetOnCamera == b.resetOnCamera
        && a.maximumTimeStep == b.maximumTimeStep;
}
inline bool operator!=(const ShaderSceneHistoryPolicy& a, const ShaderSceneHistoryPolicy& b) { return !(a == b); }
inline bool validateShaderSceneHistoryPolicy(const ShaderSceneHistoryPolicy& policy, std::string& error) {
    if (!std::isfinite(policy.maximumTimeStep) || policy.maximumTimeStep < .001f || policy.maximumTimeStep > 10.f) {
        error = "ShaderScene history maximumTimeStep must be finite and within 0.001..10 seconds"; return false;
    }
    error.clear(); return true;
}
inline bool updateShaderSceneHistoryPolicy(ShaderSceneHistoryPolicy& stored,
    const ShaderSceneHistoryPolicy& requested, bool& changed, std::string& error) {
    changed = false;
    if (!validateShaderSceneHistoryPolicy(requested, error)) return false;
    changed = stored != requested;
    stored = requested; return true;
}
}
#include <string>
#include <vector>
#include <set>
#include <cctype>
struct RendererSettings;
namespace iris {
struct RenderPluginActivation { std::string id; bool enabled{true}; };
using RenderPluginConfiguration=std::vector<RenderPluginActivation>;
// Only unbound parameters live here. Legacy bindings continue to own their
// fields, so a stored override cannot shadow an existing renderer control.
struct RenderPluginParameterValues {
    std::string pluginId;
    int schemaVersion{1};
    std::vector<ModuleParameterOverride> values;
};
using RenderPluginParameterStore = std::vector<RenderPluginParameterValues>;
inline bool pluginEnabled(const RenderPluginConfiguration& config,const std::string& id){
    for(const auto& entry:config)if(entry.id==id)return entry.enabled;
    return true; // Old scenes default to every compiled capability enabled.
}
inline bool validPluginConfigurationShape(const RenderPluginConfiguration& config,std::string& error){
    if(config.size()>64){error="Too many render plugin entries";return false;}
    std::set<std::string> ids;
    for(const auto& entry:config){
        if(entry.id.empty()||entry.id.size()>128||!ids.insert(entry.id).second){error="Invalid/duplicate render plugin ID";return false;}
        for(unsigned char c:entry.id)if(!std::isalnum(c)&&c!='.'&&c!='_'&&c!='-'){error="Invalid render plugin ID";return false;}
    }
    return true;
}
}

namespace iris {
struct ShaderMaterialBinding {
    std::string resource;
    std::vector<ModuleParameterOverride> parameters;
};
} // namespace iris
