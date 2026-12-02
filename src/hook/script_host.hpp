#pragma once

#include <string>
#include <vector>

namespace dt_hook {

struct ScriptTransformResult {
    bool modified = false;
    unsigned int hooks_matched = 0;
    unsigned int hooks_modified = 0;
    std::wstring last_mod_id;
    std::wstring last_mod_name;
    std::string error;
};

struct ScriptHostSummary {
    unsigned int loaded_scripts = 0;
    unsigned int failed_scripts = 0;
    unsigned int registered_hooks = 0;
    unsigned int patches_applied = 0;
    unsigned int runtime_errors = 0;
    std::vector<std::string> recent_errors;
};

void script_host_shutdown();
bool script_host_load_source(const std::wstring& mod_id, const std::wstring& mod_name,
                             const std::wstring& script_label, const std::string& source_code,
                             std::string& error_out);
bool script_host_initialize_from_session();
bool script_host_has_matching_hooks(const std::wstring& resource_path);
ScriptTransformResult apply_resource_scripts(const std::wstring& resource_path,
                                             std::vector<char>& bytes);
ScriptHostSummary script_host_summary();

} // namespace dt_hook
