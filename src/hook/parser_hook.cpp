#include "state.hpp"

namespace dt_hook {

static std::string normalize_resource_text(std::string value) {
    for (char& character : value) {
        if (character == '\\') character = '/';
        else character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

void record_parser_diagnostic(const char* message) {
    if (!message || !g_mod_data_valid) return;
    std::string text(message);
    if (text.empty() || text.size() > 4096) text.resize(std::min<size_t>(text.size(), 4096));
    std::string normalized_message = normalize_resource_text(text);
    if (normalized_message.find("fatal:") == std::string::npos) return;
    for (char& character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 32) character = ' ';
    }
    std::wstring decoded;
    if (!utf8_to_wide(text, decoded)) {
        std::string printable;
        printable.reserve(text.size());
        for (unsigned char byte : text) printable.push_back(byte >= 32 && byte < 127 ? static_cast<char>(byte) : '?');
        text = std::move(printable);
        if (!utf8_to_wide(text, decoded)) return;
    }

    std::lock_guard<std::mutex> guard(g_state_mutex);
    size_t matched = g_resources.size();
    size_t match_count = 0;
    for (size_t index = 0; index < g_resources.size(); ++index) {
        std::string path;
        if (!wide_to_utf8(g_resources[index].path, path)) continue;
        path = normalize_resource_text(std::move(path));
        if (!path.empty() && normalized_message.find(path) != std::string::npos) {
            matched = index;
            ++match_count;
        }
    }
    if (match_count != 1) return;

    ActiveResource& resource = g_resources[matched];
    auto existing = std::find_if(g_parser_diagnostics.begin(), g_parser_diagnostics.end(),
        [&resource, &text](const ParserDiagnostic& item) {
            return item.path == resource.path && item.message == text;
        });
    if (existing != g_parser_diagnostics.end()) {
        if (existing->occurrences < 1'000'000) ++existing->occurrences;
    } else {
        if (g_parser_diagnostics.size() >= 256) return;
        g_parser_diagnostics.push_back({resource.path, resource.mod_id, resource.mod, text, 1});
    }
    ++resource.parser_errors;
    const auto mod = std::find_if(g_mods.begin(), g_mods.end(), [&resource](const ActiveMod& item) {
        return item.name == resource.mod && item.id == resource.mod_id;
    });
    if (mod != g_mods.end()) ++mod->parser_errors;
    append_event_locked(resource, "PARSER_ERROR", "ERROR", "GAME", 0, text);
    g_resource_status_dirty.store(true, std::memory_order_relaxed);
    if (g_resource_status_event) SetEvent(g_resource_status_event);
}

int __cdecl common_vfprintf_detour(unsigned long long options, FILE* stream,
                                   const char* format, void* locale, va_list arguments) {
    if (format && std::strstr(format, "fatal:") != nullptr) {
        char message[4096]{};
        va_list copy;
        va_copy(copy, arguments);
        const int length = std::vsnprintf(message, sizeof(message), format, copy);
        va_end(copy);
        if (length >= 0) record_parser_diagnostic(message);
    }
    return g_original_common_vfprintf
        ? g_original_common_vfprintf(options, stream, format, locale, arguments)
        : -1;
}

bool install_parser_diagnostic_hook() {
    HMODULE ucrt = GetModuleHandleW(L"ucrtbase.dll");
    if (!ucrt) ucrt = LoadLibraryW(L"ucrtbase.dll");
    if (!ucrt) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "ucrtbase.dll unavailable (%lu)", GetLastError());
        return false;
    }
    void* target = reinterpret_cast<void*>(GetProcAddress(ucrt, "__stdio_common_vfprintf"));
    if (!target) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "__stdio_common_vfprintf not found (%lu)", GetLastError());
        return false;
    }
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&common_vfprintf_detour),
        reinterpret_cast<void**>(&g_original_common_vfprintf));
    if (created != MH_OK) {
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "parser hook create failed (%d)", static_cast<int>(created));
        return false;
    }
    const MH_STATUS enabled = MH_EnableHook(target);
    if (enabled != MH_OK) {
        MH_RemoveHook(target);
        g_original_common_vfprintf = nullptr;
        g_parser_hook_state = "HOOK_FAILED";
        log_line("WARN", "parser hook enable failed (%d)", static_cast<int>(enabled));
        return false;
    }
    g_parser_hook_state = "ACTIVE";
    log_line("INFO", "parser hook active");
    return true;
}

} // namespace dt_hook
