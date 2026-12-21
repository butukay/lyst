#include "catalog.hpp"
#include "common/ipc.hpp"
#include "common/json.hpp"
#include "common/shlex.hpp"
#include "common/utf8.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace lyst {

namespace {

struct BuiltinAlias {
    std::string_view key;
    std::string_view words;
};

constexpr BuiltinAlias kBuiltinAliases[] = {
    {"chrome", "браузер хром интернет browser"},
    {"firefox", "браузер фаерфокс интернет browser"},
    {"thunar", "файлы файловый менеджер files folders папки"},
    {"nautilus", "файлы файловый менеджер files folders папки"},
    {"kitty", "терминал terminal консоль shell"},
    {"alacritty", "терминал terminal консоль shell"},
    {"foot", "терминал terminal консоль shell"},
    {"discord", "дискорд чат chat"},
    {"telegram", "телеграм телега чат chat"},
    {"steam", "стим игры games"},
    {"spotify", "спотифай музыка music"},
    {"codex", "кодекс код code"},
    {"chatgpt", "чатгпт ии assistant"},
    {"nvim", "неовим редактор editor код code"},
    {"code", "редактор editor код вскод vscode"},
    {"pavucontrol", "звук громкость volume sound"},
    {"htop", "процессы монитор system processes"},
};

bool has_dot_segment(std::string_view id, std::string_view key) {
    size_t start = 0;
    while (start <= id.size()) {
        size_t dot = id.find('.', start);
        std::string_view part = (dot == std::string_view::npos) ? id.substr(start) : id.substr(start, dot - start);
        if (part == key) return true;
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return false;
}

bool ends_with_dash_key(std::string_view id, std::string_view key) {
    if (id.size() <= key.size()) return false;
    return id[id.size() - key.size() - 1] == '-' && id.substr(id.size() - key.size()) == key;
}

std::string strip_desktop_suffix(std::string_view id) {
    constexpr std::string_view suffix = ".desktop";
    if (id.size() >= suffix.size() && id.substr(id.size() - suffix.size()) == suffix) {
        return std::string(id.substr(0, id.size() - suffix.size()));
    }
    return std::string(id);
}

std::vector<std::vector<char32_t>> split_tokens(const std::vector<char32_t>& cps) {
    std::vector<std::vector<char32_t>> tokens;
    std::vector<char32_t> cur;
    for (char32_t cp : cps) {
        if (utf8::is_space(cp)) {
            if (!cur.empty()) {
                tokens.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(cp);
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));
    return tokens;
}

void atomic_write_json(const std::filesystem::path& path, const json::Value& value) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    chmod(path.parent_path().c_str(), 0700);

    std::string content = json::stringify(value);
    std::string tmpl = (path.parent_path() / ".apps-XXXXXX").string();
    std::vector<char> buf(tmpl.begin(), tmpl.end());
    buf.push_back('\0');
    int fd = mkstemp(buf.data());
    if (fd < 0) return;
    std::string temp_path(buf.data());

    size_t written = 0;
    while (written < content.size()) {
        ssize_t n = write(fd, content.data() + written, content.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            unlink(temp_path.c_str());
            return;
        }
        written += static_cast<size_t>(n);
    }
    if (fsync(fd) != 0) {
        close(fd);
        unlink(temp_path.c_str());
        return;
    }
    close(fd);
    if (rename(temp_path.c_str(), path.c_str()) != 0) {
        unlink(temp_path.c_str());
    }
}

}  // namespace

std::optional<double> token_score(const std::vector<char32_t>& needle, const std::vector<char32_t>& text) {
    if (needle.empty()) return 0.0;
    if (needle.size() <= text.size()) {
        auto it = std::search(text.begin(), text.end(), needle.begin(), needle.end());
        if (it != text.end()) {
            size_t pos = static_cast<size_t>(it - text.begin());
            bool boundary = (pos == 0) || !utf8::is_alnum(text[pos - 1]);
            bool exact = (needle.size() == text.size());
            return 90.0 + (boundary ? 30.0 : 0.0) + (exact ? 30.0 : 0.0) - static_cast<double>(pos) * 0.15;
        }
    }

    if (needle.size() < 2) return std::nullopt;
    size_t cursor = 0;
    size_t first_pos = 0;
    size_t last_pos = 0;
    for (size_t idx = 0; idx < needle.size(); ++idx) {
        char32_t ch = needle[idx];
        size_t found = std::string::npos;
        for (size_t j = cursor; j < text.size(); ++j) {
            if (text[j] == ch) {
                found = j;
                break;
            }
        }
        if (found == std::string::npos) return std::nullopt;
        if (idx == 0) first_pos = found;
        last_pos = found;
        cursor = found + 1;
    }

    size_t spread = last_pos - first_pos + 1;
    size_t max_spread = std::max<size_t>(12, needle.size() * 3);
    if (spread > max_spread) return std::nullopt;
    return 40.0 - static_cast<double>(spread - needle.size()) * 2.0 - static_cast<double>(first_pos) * 0.1;
}

void prepare_search_fields(AppEntry& entry) {
    entry.name_cf = utf8::casefold(entry.name);
    entry.search_fields.clear();

    std::string id_norm = utf8::normalize_search(strip_desktop_suffix(entry.id));
    std::string exec_base = std::filesystem::path(entry.executable).filename().string();
    std::string exec_norm = utf8::normalize_search(exec_base);

    std::string aliases_str;
    std::string primary_aliases_str;
    for (const auto& ba : kBuiltinAliases) {
        if (id_norm.find(ba.key) != std::string::npos || exec_norm == ba.key) {
            if (!aliases_str.empty()) aliases_str.push_back(' ');
            aliases_str += ba.words;
        }
        if (has_dot_segment(id_norm, ba.key) || ends_with_dash_key(id_norm, ba.key)) {
            if (!primary_aliases_str.empty()) primary_aliases_str.push_back(' ');
            primary_aliases_str += ba.words;
        }
    }

    auto add_field = [&](std::string_view text, double weight) {
        auto cps = utf8::normalize_search_cps(text);
        if (!cps.empty()) entry.search_fields.emplace_back(std::move(cps), weight);
    };

    add_field(entry.name, 1.2);
    add_field(entry.original_name, 1.1);
    add_field(id_norm, 1.0);
    add_field(exec_norm, 1.0);
    add_field(primary_aliases_str, 0.95);
    add_field(entry.keywords + " " + aliases_str, 0.75);
    add_field(entry.description + " " + entry.categories + " " + entry.subtitle, 0.5);
    for (const auto& alias : entry.aliases) {
        add_field(alias, 1.4);
    }
}

std::optional<double> match_score(const AppEntry& entry, std::string_view query) {
    std::string_view trimmed = utf8::trim_view(query);
    auto orig = utf8::normalize_search_cps(trimmed);

    std::vector<std::vector<char32_t>> variants;
    variants.push_back(orig);
    auto en_to_ru = utf8::translate_en_to_ru(orig);
    if (en_to_ru != orig) variants.push_back(std::move(en_to_ru));
    auto ru_to_en = utf8::translate_ru_to_en(orig);
    if (ru_to_en != orig && (variants.size() < 2 || ru_to_en != variants[1])) {
        variants.push_back(std::move(ru_to_en));
    }

    // Fallback if caller didn't call prepare_search_fields
    std::optional<AppEntry> tmp;
    const AppEntry* target = &entry;
    if (entry.search_fields.empty() && (!entry.name.empty() || !entry.id.empty())) {
        tmp = entry;
        prepare_search_fields(*tmp);
        target = &(*tmp);
    }

    std::optional<double> best;
    for (const auto& variant : variants) {
        auto tokens = split_tokens(variant);
        double total = 0.0;
        bool matched_all = true;
        for (const auto& tok : tokens) {
            std::optional<double> best_tok;
            for (const auto& [field_cps, weight] : target->search_fields) {
                auto sc = token_score(tok, field_cps);
                if (sc) {
                    double weighted = (*sc) * weight;
                    if (!best_tok || weighted > *best_tok) best_tok = weighted;
                }
            }
            if (!best_tok) {
                matched_all = false;
                break;
            }
            total += *best_tok;
        }
        if (matched_all) {
            if (!best || total > *best) best = total;
        }
    }
    return best;
}

std::vector<std::string> expand_desktop_exec(std::string_view exec_line, std::string_view app_name,
                                             std::string_view desktop_filename, std::string_view icon_name) {
    auto argv = shlex::split(exec_line);
    if (!argv) return {};
    std::vector<std::string> expanded;
    for (const auto& raw_arg : *argv) {
        if (raw_arg == "%i") {
            if (!icon_name.empty()) {
                expanded.emplace_back("--icon");
                expanded.emplace_back(icon_name);
            }
            continue;
        }
        std::string arg;
        arg.reserve(raw_arg.size());
        for (size_t i = 0; i < raw_arg.size(); ++i) {
            if (raw_arg[i] == '%' && i + 1 < raw_arg.size()) {
                char code = raw_arg[i + 1];
                if (code == '%') {
                    arg.push_back('%');
                    ++i;
                    continue;
                }
                if (code == 'c') {
                    arg += app_name;
                    ++i;
                    continue;
                }
                if (code == 'k') {
                    arg += desktop_filename;
                    ++i;
                    continue;
                }
                if (code == 'f' || code == 'F' || code == 'u' || code == 'U' || code == 'd' || code == 'D' ||
                    code == 'n' || code == 'N' || code == 'v' || code == 'm') {
                    ++i;
                    continue;
                }
            }
            arg.push_back(raw_arg[i]);
        }
        if (!arg.empty()) expanded.push_back(std::move(arg));
    }
    return expanded;
}

Catalog::Catalog(const Config& config, std::optional<std::filesystem::path> state_path, bool load_system_apps)
    : state_path_(state_path ? std::move(*state_path) : ipc::state_dir() / "apps.json") {
    load_history();
    if (load_system_apps) {
        reload(config);
    } else {
        terminal_cmd_ = config.terminal();
        pin_order_.clear();
        auto pins = config.pinned_apps();
        for (size_t i = 0; i < pins.size(); ++i) {
            pin_order_[pins[i]] = static_cast<int>(i);
        }
        favorites_ = config.favorites();
        favorite_rank_.clear();
        for (size_t i = 0; i < favorites_.size(); ++i) {
            favorite_rank_[favorites_[i]] = static_cast<int>(favorites_.size() - i);
        }
        auto h = config.hidden_apps();
        hidden_.insert(h.begin(), h.end());
    }
}

Catalog::~Catalog() {
    clear_gio_refs();
}

void Catalog::clear_gio_refs() {
    for (auto& e : entries_) {
        if (e.icon) {
            g_object_unref(e.icon);
            e.icon = nullptr;
        }
    }
    for (auto& [_, info] : infos_) {
        if (info) g_object_unref(info);
    }
    infos_.clear();
    entries_.clear();
}

void Catalog::load_history() {
    history_.clear();
    std::ifstream file(state_path_, std::ios::binary);
    if (!file.is_open()) return;
    std::ostringstream ss;
    ss << file.rdbuf();
    auto parsed = json::parse(ss.str());
    if (!parsed || !parsed->is_object()) return;
    for (const auto& [k, v] : parsed->as_object()) {
        if (!v.is_object()) continue;
        HistoryItem item;
        if (const auto* c = v.find("count"); c && c->is_number()) item.count = static_cast<int>(c->as_number());
        if (const auto* l = v.find("last"); l && l->is_number()) item.last = l->as_number();
        history_[k] = item;
    }
}

void Catalog::save_history() const {
    json::Object root;
    for (const auto& [k, v] : history_) {
        json::Object obj;
        obj.emplace_back("count", v.count);
        obj.emplace_back("last", v.last);
        root.emplace_back(k, json::Value(std::move(obj)));
    }
    atomic_write_json(state_path_, json::Value(std::move(root)));
}

void Catalog::reload(const Config& config) {
    clear_gio_refs();

    terminal_cmd_ = config.terminal();
    pin_order_.clear();
    auto pins = config.pinned_apps();
    for (size_t i = 0; i < pins.size(); ++i) {
        pin_order_[pins[i]] = static_cast<int>(i);
    }
    favorites_ = config.favorites();
    favorite_rank_.clear();
    for (size_t i = 0; i < favorites_.size(); ++i) {
        favorite_rank_[favorites_[i]] = static_cast<int>(favorites_.size() - i);
    }

    hidden_.clear();
    for (const auto& h : config.hidden_apps()) hidden_.insert(h);

    GList* list = g_app_info_get_all();
    std::unordered_set<std::string> seen;

    for (GList* l = list; l != nullptr; l = l->next) {
        auto* info = G_APP_INFO(l->data);
        if (!g_app_info_should_show(info)) continue;
        const char* raw_id = g_app_info_get_id(info);
        if (!raw_id || raw_id[0] == '\0') continue;
        std::string app_id(raw_id);
        if (!seen.insert(app_id).second) continue;

        AppOverride profile = config.app_settings(app_id);
        if (profile.has_hidden) {
            if (profile.hidden) hidden_.insert(app_id);
            else hidden_.erase(app_id);
        }

        const char* disp = g_app_info_get_display_name(info);
        const char* nm = g_app_info_get_name(info);
        std::string original_name = (disp && disp[0]) ? disp : ((nm && nm[0]) ? nm : app_id);

        std::string keywords_joined;
        std::string categories_str;
        if (G_IS_DESKTOP_APP_INFO(info)) {
            auto* dinfo = G_DESKTOP_APP_INFO(info);
            const char* const* kws = g_desktop_app_info_get_keywords(dinfo);
            if (kws) {
                for (size_t i = 0; kws[i] != nullptr; ++i) {
                    if (i > 0) keywords_joined.push_back(' ');
                    keywords_joined += kws[i];
                }
            }
            const char* cats = g_desktop_app_info_get_categories(dinfo);
            if (cats) categories_str = cats;
        }

        std::string icon_override = utf8::trim(profile.icon);
        GIcon* icon = nullptr;
        if (!icon_override.empty()) {
            if (icon_override.find('/') != std::string::npos || icon_override[0] == '~') {
                std::string expanded = shlex::expand_user(icon_override);
                std::filesystem::path p(expanded);
                if (p.is_relative()) p = std::filesystem::path(shlex::expand_user("~")) / p;
                GFile* file = g_file_new_for_path(p.c_str());
                icon = g_file_icon_new(file);
                g_object_unref(file);
            } else {
                icon = g_themed_icon_new(icon_override.c_str());
            }
        } else {
            GIcon* orig_icon = g_app_info_get_icon(info);
            if (orig_icon) icon = G_ICON(g_object_ref(orig_icon));
        }

        AppEntry entry;
        entry.id = app_id;
        std::string custom_name = utf8::trim(profile.name);
        entry.name = custom_name.empty() ? original_name : custom_name;
        const char* desc = g_app_info_get_description(info);
        if (desc) entry.description = desc;
        const char* exec = g_app_info_get_executable(info);
        if (exec) entry.executable = exec;
        entry.keywords = std::move(keywords_joined);
        entry.categories = std::move(categories_str);
        entry.original_name = std::move(original_name);
        entry.aliases = std::move(profile.aliases);
        entry.subtitle = std::move(profile.subtitle);
        entry.pinned = profile.pinned;
        entry.command = std::move(profile.command);
        entry.cwd = std::move(profile.cwd);
        entry.terminal = profile.terminal;
        entry.icon_override = std::move(icon_override);
        entry.icon = icon;
        prepare_search_fields(entry);

        entries_.push_back(std::move(entry));
        infos_[app_id] = G_APP_INFO(g_object_ref(info));
    }

    g_list_free_full(list, g_object_unref);

    std::sort(entries_.begin(), entries_.end(),
              [](const AppEntry& a, const AppEntry& b) { return a.name_cf < b.name_cf; });
}

void Catalog::set_entries_for_test(std::vector<AppEntry> entries) {
    clear_gio_refs();
    for (auto& e : entries) {
        if (e.icon) g_object_ref(e.icon);
        prepare_search_fields(e);
    }
    entries_ = std::move(entries);
    std::sort(entries_.begin(), entries_.end(),
              [](const AppEntry& a, const AppEntry& b) { return a.name_cf < b.name_cf; });
}

void Catalog::set_hidden(const std::vector<std::string>& ids) {
    hidden_.clear();
    hidden_.insert(ids.begin(), ids.end());
}

std::vector<AppEntry> Catalog::all(bool include_hidden) const {
    std::vector<AppEntry> out;
    out.reserve(entries_.size());
    for (const auto& e : entries_) {
        if (include_hidden || !hidden_.contains(e.id)) out.push_back(e);
    }
    return out;
}

HistoryItem Catalog::usage(const std::string& app_id) const {
    auto it = history_.find(app_id);
    if (it == history_.end()) return {};
    return it->second;
}

std::vector<AppEntry> Catalog::search(std::string_view query, size_t limit,
                                      const std::unordered_set<std::string>* hidden_override) const {
    const auto& hidden_set = hidden_override ? *hidden_override : hidden_;
    if (limit == 0) return {};

    std::vector<const AppEntry*> candidates;
    candidates.reserve(entries_.size());
    for (const auto& e : entries_) {
        if (!hidden_set.contains(e.id)) candidates.push_back(&e);
    }

    if (utf8::trim_view(query).empty()) {
        std::sort(candidates.begin(), candidates.end(), [&](const AppEntry* a, const AppEntry* b) {
            if (a->pinned != b->pinned) return a->pinned > b->pinned;
            if (a->pinned && b->pinned) {
                int pa = pin_order_.contains(a->id) ? pin_order_.at(a->id) : 1000000;
                int pb = pin_order_.contains(b->id) ? pin_order_.at(b->id) : 1000000;
                if (pa != pb) return pa < pb;
            }
            double la = usage(a->id).last;
            double lb = usage(b->id).last;
            if (la != lb) return la > lb;
            int fa = favorite_rank_.contains(a->id) ? favorite_rank_.at(a->id) : 0;
            int fb = favorite_rank_.contains(b->id) ? favorite_rank_.at(b->id) : 0;
            if (fa != fb) return fa > fb;
            return a->name_cf < b->name_cf;
        });
        std::vector<AppEntry> result;
        size_t count = std::min(limit, candidates.size());
        result.reserve(count);
        for (size_t i = 0; i < count; ++i) result.push_back(*candidates[i]);
        return result;
    }

    struct Scored {
        double score;
        const AppEntry* entry;
    };
    std::vector<Scored> matches;
    matches.reserve(candidates.size());
    for (const AppEntry* e : candidates) {
        auto sc = match_score(*e, query);
        if (sc) {
            int cnt = std::max(0, usage(e->id).count);
            double total = *sc + std::log1p(static_cast<double>(cnt)) * 2.0;
            matches.push_back({total, e});
        }
    }

    std::sort(matches.begin(), matches.end(), [](const Scored& a, const Scored& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.entry->pinned != b.entry->pinned) return a.entry->pinned > b.entry->pinned;
        return a.entry->name_cf < b.entry->name_cf;
    });

    std::vector<AppEntry> result;
    size_t count = std::min(limit, matches.size());
    result.reserve(count);
    for (size_t i = 0; i < count; ++i) result.push_back(*matches[i].entry);
    return result;
}

GAppInfo* Catalog::app_info_for(std::string_view app_id) const {
    auto it = infos_.find(std::string(app_id));
    return (it == infos_.end()) ? nullptr : it->second;
}

void Catalog::spawn_process(std::vector<std::string> argv, const std::string& cwd, bool in_terminal) const {
    if (argv.empty()) {
        throw std::runtime_error("Launch command is not configured");
    }
    argv[0] = shlex::expand_user(argv[0]);

    if (in_terminal) {
        auto term_args = shlex::split(terminal_cmd_);
        if (!term_args || term_args->empty()) {
            throw std::runtime_error("Terminal command is not configured");
        }
        std::vector<std::string> wrapped = std::move(*term_args);
        wrapped.emplace_back("-e");
        wrapped.insert(wrapped.end(), argv.begin(), argv.end());
        argv = std::move(wrapped);
    }

    if (spawn_hook_) {
        spawn_hook_(argv, cwd);
        return;
    }

    // Use g_spawn_async without G_SPAWN_DO_NOT_REAP_CHILD so GLib double-forks
    // and reaps the intermediate child automatically — zero zombies, zero threads!
    std::vector<char*> c_argv;
    c_argv.reserve(argv.size() + 1);
    for (auto& a : argv) c_argv.push_back(a.data());
    c_argv.push_back(nullptr);

    auto child_setup = +[](gpointer) { setsid(); };
    GError* err = nullptr;
    gboolean ok = g_spawn_async(
        cwd.empty() ? nullptr : cwd.c_str(),
        c_argv.data(),
        nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDIN_FROM_DEV_NULL |
                                 G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
        child_setup,
        nullptr,
        nullptr,
        &err);
    if (!ok) {
        std::string msg = err ? err->message : "spawn failed";
        if (err) g_error_free(err);
        throw std::runtime_error(msg);
    }
}

void Catalog::launch(const AppEntry& entry, GAppLaunchContext* launch_context) {
    GAppInfo* info = app_info_for(entry.id);
    bool native_terminal = false;
    std::string desktop_exec;
    std::string desktop_path;
    std::string desktop_filename;
    std::string desktop_icon;
    std::string desktop_name = entry.original_name.empty() ? entry.name : entry.original_name;

    if (info && G_IS_DESKTOP_APP_INFO(info)) {
        auto* dinfo = G_DESKTOP_APP_INFO(info);
        native_terminal = g_desktop_app_info_get_boolean(dinfo, "Terminal") != FALSE;
        if (char* ex = g_desktop_app_info_get_string(dinfo, "Exec")) {
            desktop_exec = ex;
            g_free(ex);
        }
        if (char* p = g_desktop_app_info_get_string(dinfo, "Path")) {
            desktop_path = p;
            g_free(p);
        }
        if (char* ic = g_desktop_app_info_get_string(dinfo, "Icon")) {
            desktop_icon = ic;
            g_free(ic);
        }
        if (const char* fn = g_desktop_app_info_get_filename(dinfo)) {
            desktop_filename = fn;
        }
        if (const char* nm = g_app_info_get_name(info)) {
            desktop_name = nm;
        }
    }

    if (!info && !spawn_hook_) {
        throw std::runtime_error("Application is no longer installed");
    }

    bool custom_override = !entry.command.empty() || !entry.cwd.empty() || entry.terminal.has_value();
    if (custom_override) {
        std::vector<std::string> argv;
        if (!utf8::trim_view(entry.command).empty()) {
            auto split = shlex::split(entry.command);
            if (split) argv = std::move(*split);
        } else {
            std::string exec_src = !desktop_exec.empty() ? desktop_exec : entry.executable;
            argv = expand_desktop_exec(exec_src, desktop_name, desktop_filename, desktop_icon);
        }
        bool use_terminal = entry.terminal.has_value() ? *entry.terminal : native_terminal;
        std::string cwd = !entry.cwd.empty()
                              ? shlex::expand_user(entry.cwd)
                              : (!desktop_path.empty() ? desktop_path : shlex::expand_user("~"));
        spawn_process(std::move(argv), cwd, use_terminal);
    } else if (native_terminal) {
        std::string exec_src = !desktop_exec.empty() ? desktop_exec : entry.executable;
        auto argv = expand_desktop_exec(exec_src, desktop_name, desktop_filename, desktop_icon);
        if (argv.empty()) throw std::runtime_error("Terminal command is not configured");
        std::string cwd = !desktop_path.empty() ? desktop_path : shlex::expand_user("~");
        spawn_process(std::move(argv), cwd, true);
    } else if (info) {
        GError* err = nullptr;
        if (!g_app_info_launch(info, nullptr, launch_context, &err)) {
            std::string msg = err ? err->message : ("Failed to launch " + entry.name);
            if (err) g_error_free(err);
            throw std::runtime_error(msg);
        }
    } else {
        throw std::runtime_error("Application is no longer installed");
    }

    auto now = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    HistoryItem item = usage(entry.id);
    item.count += 1;
    item.last = now;
    history_[entry.id] = item;
    save_history();
}

}  // namespace lyst
