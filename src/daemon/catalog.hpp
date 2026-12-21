#pragma once

#include "common/config.hpp"

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lyst {

struct AppEntry {
    std::string id;
    std::string name;
    std::string description;
    std::string executable;
    std::string keywords;
    std::string categories;
    std::string original_name;
    std::vector<std::string> aliases;
    std::string subtitle;
    bool pinned = false;
    std::string command;
    std::string cwd;
    std::optional<bool> terminal;
    std::string icon_override;
    GIcon* icon = nullptr;  // Owned via g_object_ref / unref in AppRecord or Gio holder

    // Pre-normalized search fields (computed once on reload for ultra-fast matching)
    std::string name_cf;
    std::vector<std::pair<std::vector<char32_t>, double>> search_fields;
};

struct HistoryItem {
    int count = 0;
    double last = 0.0;
};

// Score a single token against a pre-normalized UTF-32 text field.
std::optional<double> token_score(const std::vector<char32_t>& needle, const std::vector<char32_t>& text);

// Precompute search fields on an AppEntry (useful for tests & synthetic entries).
void prepare_search_fields(AppEntry& entry);

// Match query against a prepared AppEntry (supports Russian aliases & QWERTY<->ЙЦУКЕН).
std::optional<double> match_score(const AppEntry& entry, std::string_view query);

// Expand Freedesktop Exec field codes (%i, %%, %c, %k, strip %[fFuUdDnNvm]).
std::vector<std::string> expand_desktop_exec(std::string_view exec_line, std::string_view app_name,
                                             std::string_view desktop_filename, std::string_view icon_name);

class Catalog {
public:
    using SpawnFn = std::function<void(const std::vector<std::string>& argv, const std::string& cwd)>;

    explicit Catalog(const Config& config, std::optional<std::filesystem::path> state_path = std::nullopt,
                     bool load_system_apps = true);
    ~Catalog();

    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;

    void reload(const Config& config);
    void set_entries_for_test(std::vector<AppEntry> entries);
    void set_spawn_hook(SpawnFn fn) { spawn_hook_ = std::move(fn); }

    const std::unordered_set<std::string>& hidden() const { return hidden_; }
    void set_hidden(const std::vector<std::string>& ids);

    std::vector<AppEntry> all(bool include_hidden = false) const;
    std::vector<AppEntry> search(std::string_view query = "", size_t limit = 8,
                                 const std::unordered_set<std::string>* hidden_override = nullptr) const;

    void launch(const AppEntry& entry, GAppLaunchContext* launch_context = nullptr);

    // Expose GDesktopAppInfo map for tests/inspection
    GAppInfo* app_info_for(std::string_view app_id) const;

private:
    void clear_gio_refs();
    void load_history();
    void save_history() const;
    HistoryItem usage(const std::string& app_id) const;
    void spawn_process(std::vector<std::string> argv, const std::string& cwd, bool in_terminal) const;

    std::filesystem::path state_path_;
    std::string terminal_cmd_;
    std::unordered_set<std::string> hidden_;
    std::unordered_map<std::string, int> pin_order_;
    std::vector<std::string> favorites_;
    std::unordered_map<std::string, int> favorite_rank_;
    std::unordered_map<std::string, HistoryItem> history_;
    std::vector<AppEntry> entries_;
    std::unordered_map<std::string, GAppInfo*> infos_;
    SpawnFn spawn_hook_;
};

}  // namespace lyst
