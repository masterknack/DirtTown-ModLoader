#pragma once

#include <string>
#include <vector>

namespace dt_hook {

// Reserved interface for the embedded Lua 5.4 script host (planned for v0.8.4 / v0.9.0 SDK).
// Keeps resource and UI hooks decoupled from scripting runtime details.
struct ScriptTransformResult {
    bool modified = false;
    std::string error;
};

inline ScriptTransformResult apply_resource_scripts(const std::wstring& /*resource_path*/,
                                                    std::vector<char>& /*bytes*/) {
    return {};
}

} // namespace dt_hook
