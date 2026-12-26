#include "data.h"

#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "edge_tabs_ps1.inc"
#include "json.h"
#include "util.h"

namespace {

constexpr int64_t kChromeEpochToUnixMs = 11644473600000LL;

struct RootDef {
    const char* key;
    const char* label;
};
const RootDef kRoots[] = {
    {"bookmark_bar", "收藏夹栏"},
    {"other", "其他收藏夹"},
    {"synced", "移动设备书签"},
    {"workspaces_v2", "工作区"},
};

std::string quote_arg(const std::string& value) {
    return "\"" + value + "\"";
}

std::string percent_decode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '%' && i + 2 < text.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(text[i + 1]), lo = hex(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back((char)((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

// ------------------------------------------------------------------ bookmarks

bool is_launchable(const std::string& url) {
    std::string lower = to_lower_ascii(trim(url));
    return !lower.empty() && !starts_with(lower, "javascript:") && !starts_with(lower, "data:");
}

std::string normalize_dup_key(const std::string& url) {
    std::string t = trim(url);
    if (!t.empty() && t.back() == '/') t.pop_back();
    return t;
}

int64_t parse_date_added(const Json* raw) {
    long long micros = 0;
    bool ok = false;
    if (raw) {
        if (raw->is_string()) {
            char* end = nullptr;
            long long v = std::strtoll(raw->string.c_str(), &end, 10);
            if (end && end != raw->string.c_str()) { micros = v; ok = true; }
        } else if (raw->is_number()) {
            micros = (long long)raw->number;
            ok = true;
        }
    }
    return ok ? (micros / 1000 - kChromeEpochToUnixMs) : 0;
}

std::string title_for(const Json& node, const std::string& url) {
    std::string raw = node.get("name") ? trim(node.get("name")->as_string()) : "";
    if (!raw.empty()) return raw;
    std::string t = trim(url);
    if (istarts_with(t, "https://")) t = t.substr(8);
    if (istarts_with(t, "http://")) t = t.substr(7);
    while (!t.empty() && t.back() == '/') t.pop_back();
    return t;
}

struct WalkCtx {
    std::string profile, profile_label, root, root_label;
    std::map<std::string, size_t>* seen;
    std::vector<Bookmark>* out;
};

void walk_node(const Json& node, std::vector<std::string>& chain, WalkCtx& ctx) {
    std::string kind = node.get("type") ? node.get("type")->as_string() : "";
    if (kind == "url") {
        std::string url = node.get("url") ? node.get("url")->as_string() : "";
        if (!is_launchable(url)) return;
        std::string key = normalize_dup_key(url);
        auto it = ctx.seen->find(key);
        if (it != ctx.seen->end()) {
            (*ctx.out)[it->second].duplicates++;
            return;
        }
        Bookmark b;
        b.path = chain.empty() ? ctx.root_label : join(chain, " / ");
        b.path_parts = chain;
        const Json* guid = node.get("guid");
        if (!guid) guid = node.get("id");
        b.id = guid ? guid->as_string() : "";
        b.title = title_for(node, url);
        b.url = trim(url);
        b.root = ctx.root;
        b.root_label = ctx.root_label;
        b.profile = ctx.profile;
        b.profile_label = ctx.profile_label;
        b.date_added_ms = parse_date_added(node.get("date_added"));
        b.duplicates = 0;
        ctx.out->push_back(std::move(b));
        (*ctx.seen)[key] = ctx.out->size() - 1;
    } else if (kind == "folder") {
        std::string name = node.get("name") ? trim(node.get("name")->as_string()) : "";
        if (!name.empty()) chain.push_back(name);
        if (const Json* children = node.get("children"); children && children->is_array())
            for (const Json& child : children->array) walk_node(child, chain, ctx);
        if (!name.empty()) chain.pop_back();
    } else {
        if (const Json* children = node.get("children"); children && children->is_array())
            for (const Json& child : children->array) walk_node(child, chain, ctx);
    }
}

std::string strip_extension(const std::string& file) {
    size_t slash = file.find_last_of("\\/");
    size_t dot = file.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return file + ".bak";
    return file.substr(0, dot) + ".bak";
}

size_t parse_profile_file(const std::string& dir, const std::string& label, const std::string& file,
                          std::map<std::string, size_t>& seen, std::vector<Bookmark>& out,
                          std::vector<std::string>& warnings) {
    size_t before = out.size();
    std::string raw;
    if (!read_file_bytes(file, raw)) {
        warnings.push_back("无法读取 " + label + " 的书签");
        return 0;
    }
    Json json;
    if (!Json::parse(raw, json)) {
        std::string bak_raw = read_file_text(strip_extension(file));
        Json bak;
        if (!bak_raw.empty() && Json::parse(bak_raw, bak)) {
            warnings.push_back(label + " 的书签文件损坏，已回退到备份");
            json = std::move(bak);
        } else {
            warnings.push_back(label + " 的书签文件无法解析");
            return 0;
        }
    }
    const Json* roots = json.get("roots");
    if (!roots || !roots->is_object()) {
        warnings.push_back(label + " 的书签文件缺少 roots 节点");
        return 0;
    }
    for (const RootDef& rd : kRoots) {
        const Json* root = roots->get(rd.key);
        if (!root) continue;
        std::vector<std::string> chain{rd.label};
        const Json* children = root->get("children");
        if (!children || !children->is_array()) continue;
        WalkCtx ctx{dir, label, rd.key, rd.label, &seen, &out};
        for (const Json& child : children->array) walk_node(child, chain, ctx);
    }
    return out.size() - before;
}

struct ProfileFiles {
    std::vector<std::pair<std::string, std::string>> files; // dir, Bookmarks path
};

ProfileFiles gather_profile_files(const std::string& user_data) {
    ProfileFiles out;
    std::vector<std::string> dirs;
    for (const DirChild& child : list_dir(user_data)) {
        if (!child.is_dir) continue;
        bool is_profile = child.name == "Default" || starts_with(child.name, "Profile ");
        if (is_profile && path_is_file(path_join(path_join(user_data, child.name), "Bookmarks")))
            dirs.push_back(child.name);
    }
    auto key = [](const std::string& d) -> std::pair<int, std::string> {
        int n = 0;
        if (starts_with(d, "Profile ")) n = std::atoi(d.c_str() + 8);
        return {n, d};
    };
    std::sort(dirs.begin(), dirs.end(), [&](const std::string& a, const std::string& b) { return key(a) < key(b); });
    for (const std::string& d : dirs) out.files.emplace_back(d, path_join(path_join(user_data, d), "Bookmarks"));
    return out;
}

uint64_t fingerprint(const ProfileFiles& files) {
    uint64_t h = 1469598103934665603ULL;
    for (const auto& [dir, path] : files.files) {
        WIN32_FILE_ATTRIBUTE_DATA meta;
        if (!GetFileAttributesExW(widen(path).c_str(), GetFileExInfoStandard, &meta)) continue;
        h = hash_bytes(path, h);
        ULARGE_INTEGER size;
        size.LowPart = meta.nFileSizeLow;
        size.HighPart = meta.nFileSizeHigh;
        h = hash_bytes(std::string_view((const char*)&size.QuadPart, sizeof(size.QuadPart)), h);
        ULARGE_INTEGER mtime;
        mtime.LowPart = meta.ftLastWriteTime.dwLowDateTime;
        mtime.HighPart = meta.ftLastWriteTime.dwHighDateTime;
        h = hash_bytes(std::string_view((const char*)&mtime.QuadPart, sizeof(mtime.QuadPart)), h);
    }
    return h;
}

struct LabelMap {
    std::map<std::string, std::string> labels;
};
LabelMap profile_labels(const std::string& user_data) {
    LabelMap out;
    std::string raw = read_file_text(path_join(user_data, "Local State"));
    if (raw.empty()) return out;
    Json json;
    if (!Json::parse(raw, json)) return out;
    const Json* profile = json.get("profile");
    const Json* cache = profile ? profile->get("info_cache") : nullptr;
    if (!cache || !cache->is_object()) return out;
    for (const auto& [dir, info] : cache->object) {
        const Json* name = info.is_object() ? info.get("name") : nullptr;
        if (!name || !name->is_string()) continue;
        std::string trimmed = trim(name->string);
        if (!trimmed.empty()) out.labels[dir] = trimmed;
    }
    return out;
}

} // namespace

std::string edge_user_data_dir() {
    std::string custom = get_env("LUMEN_EDGE_USER_DATA");
    if (!custom.empty() && path_is_dir(custom)) return custom;
    std::string local = localappdata_dir();
    if (local.empty()) return "";
    std::string path = path_join(path_join(path_join(local, "Microsoft"), "Edge"), "User Data");
    return path_is_dir(path) ? path : "";
}

std::string edge_exe_path() {
    std::vector<std::string> candidates;
    std::string pf86 = get_env("ProgramFiles(x86)");
    if (!pf86.empty()) candidates.push_back(path_join(path_join(path_join(pf86, "Microsoft"), "Edge"), "Application\\msedge.exe"));
    std::string pf = get_env("ProgramFiles");
    if (!pf.empty()) candidates.push_back(path_join(path_join(path_join(pf, "Microsoft"), "Edge"), "Application\\msedge.exe"));
    std::string local = localappdata_dir();
    if (!local.empty()) candidates.push_back(path_join(path_join(path_join(local, "Microsoft"), "Edge"), "Application\\msedge.exe"));
    for (const std::string& c : candidates) if (path_is_file(c)) return c;
    return "";
}

uint64_t current_bookmarks_revision() {
    std::string user_data = edge_user_data_dir();
    if (user_data.empty()) return 0;
    return fingerprint(gather_profile_files(user_data));
}

Snapshot scan_bookmarks(bool force) {
    static std::mutex lock;
    static Snapshot cache;
    static uint64_t cached_revision = 0;
    static bool has_cache = false;

    std::string user_data = edge_user_data_dir();
    if (user_data.empty()) {
        Snapshot s;
        s.warnings.push_back("未找到 Edge 用户数据目录");
        return s;
    }
    ProfileFiles files = gather_profile_files(user_data);
    uint64_t revision = fingerprint(files);

    {
        std::lock_guard<std::mutex> guard(lock);
        if (!force && has_cache && cached_revision == revision && revision != 0) return cache;
    }

    Snapshot snapshot;
    snapshot.source = user_data;
    snapshot.revision = revision;
    if (files.files.empty()) {
        snapshot.warnings.push_back("没有找到任何含书签的 Edge 配置文件");
    } else {
        LabelMap labels = profile_labels(user_data);
        std::map<std::string, size_t> seen;
        for (const auto& [dir, file] : files.files) {
            std::string label = labels.labels.count(dir) ? labels.labels[dir] : dir;
            size_t count = parse_profile_file(dir, label, file, seen, snapshot.bookmarks, snapshot.warnings);
            snapshot.profiles.push_back({dir, label, count});
        }
        std::stable_sort(snapshot.bookmarks.begin(), snapshot.bookmarks.end(),
                         [](const Bookmark& a, const Bookmark& b) { return a.date_added_ms > b.date_added_ms; });
    }

    {
        std::lock_guard<std::mutex> guard(lock);
        cache = snapshot;
        cached_revision = revision;
        has_cache = true;
    }
    return snapshot;
}

std::string export_bookmarks_html(std::string* error) {
    Snapshot snapshot = scan_bookmarks(false);
    if (snapshot.bookmarks.empty()) {
        if (error) *error = "没有可导出的书签";
        return "";
    }
    std::string html =
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
        "<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n"
        "<TITLE>Bookmarks</TITLE>\n"
        "<H1>Bookmarks</H1>\n"
        "<DL><p>\n";
    for (const Bookmark& b : snapshot.bookmarks) {
        long long add = b.date_added_ms > 0 ? b.date_added_ms / 1000 : 0;
        html += "    <DT><A HREF=\"" + html_escape(b.url) + "\" ADD_DATE=\"" + std::to_string(add) + "\">" +
                html_escape(b.title) + "</A>\n";
        html += "    <DD>" + html_escape(b.path) + "\n";
    }
    html += "</DL><p>\n";
    std::string base = userprofile_dir();
    if (base.empty()) base = temp_dir();
    std::string downloads = path_join(base, "Downloads");
    ensure_dir(downloads);
    std::string target = path_join(downloads, "lumen-" + std::to_string(now_ms() / 1000) + ".html");
    if (!write_file_bytes(target, html)) {
        if (error) *error = "写入失败";
        return "";
    }
    return target;
}

// ------------------------------------------------------------------ git helpers

std::string branch_from_head(const std::string& project) {
    std::string dir = project;
    for (;;) {
        std::string git = path_join(dir, ".git");
        if (path_is_dir(git)) {
            std::string text = read_file_text(path_join(git, "HEAD"));
            std::string line = trim(text);
            if (starts_with(line, "ref: refs/heads/")) return trim(line.substr(16));
            return line.substr(0, std::min<size_t>(line.size(), 7));
        }
        if (path_is_file(git)) {
            std::string text = read_file_text(git);
            std::string line = trim(text);
            if (starts_with(line, "gitdir:")) {
                std::string rest = trim(line.substr(7));
                std::string resolved = rest;
                if (!(rest.size() >= 2 && rest[1] == ':') && !starts_with(rest, "\\\\")) resolved = path_join(dir, rest);
                std::string head = trim(read_file_text(path_join(resolved, "HEAD")));
                if (starts_with(head, "ref: refs/heads/")) return trim(head.substr(16));
                return head.substr(0, std::min<size_t>(head.size(), 7));
            }
            return "";
        }
        std::string parent = path_parent(dir);
        if (parent.empty() || parent == dir) return "";
        dir = parent;
    }
}

std::string git_branch_of(const std::string& path) { return branch_from_head(path); }

void fill_git_dirty(std::vector<ProjectEntry>& entries) {
    for (ProjectEntry& e : entries) {
        if (e.git_branch.empty()) continue;
        CaptureResult r = run_capture(L"git -C \"" + widen(e.path) + L"\" status --porcelain --untracked-files=normal", 20000);
        if (!r.started || r.exit_code != 0) continue;
        uint32_t count = 0;
        size_t start = 0;
        for (size_t i = 0; i <= r.out.size(); i++) {
            if (i == r.out.size() || r.out[i] == '\n') {
                if (trim(std::string_view(r.out).substr(start, i - start)).size() > 0) count++;
                start = i + 1;
            }
        }
        e.git_dirty = count;
    }
}

// ------------------------------------------------------------------ VS Code scan

static std::vector<std::string> vscode_roots() {
    std::vector<std::string> roots;
    std::string appdata = appdata_dir();
    if (appdata.empty()) return roots;
    std::string code = path_join(appdata, "Code");
    if (path_is_dir(code)) roots.push_back(code);
    std::string ins = path_join(appdata, "Code - Insiders");
    if (path_is_dir(ins)) roots.push_back(ins);
    return roots;
}

std::string code_exe() {
    std::vector<std::string> candidates;
    std::string local = localappdata_dir();
    std::string pf = get_env("ProgramFiles");
    if (!local.empty()) {
        candidates.push_back(path_join(local, "Programs\\Microsoft VS Code\\Code.exe"));
        candidates.push_back(path_join(local, "Programs\\Microsoft VS Code Insiders\\Code.exe"));
    }
    if (!pf.empty()) {
        candidates.push_back(path_join(pf, "Microsoft VS Code\\Code.exe"));
        candidates.push_back(path_join(pf, "Microsoft VS Code Insiders\\Code.exe"));
    }
    for (const std::string& c : candidates) if (path_is_file(c)) return c;
    std::string app = app_path_exe("Code.exe");
    if (!app.empty()) return app;
    std::string shim = which_exe("code.cmd");
    if (!shim.empty()) {
        std::string install = path_parent(path_parent(shim));
        std::string exe = path_join(install, "Code.exe");
        if (path_is_file(exe)) return exe;
    }
    return "";
}

std::string winc_exe() {
    std::string app = app_path_exe("winc.exe");
    if (!app.empty()) return app;
    std::string direct = which_exe("winc.exe");
    if (!direct.empty()) return direct;
    std::string shim = which_exe("winc.cmd");
    if (!shim.empty()) {
        std::string dir = path_parent(path_parent(shim));
        std::string exe = path_join(dir, "winc.exe");
        if (path_is_file(exe)) return exe;
    }
    return "";
}

namespace {
std::string local_path_from_uri(const std::string& uri) {
    std::string rest = uri;
    if (starts_with(rest, "file:///")) rest = rest.substr(8);
    else if (starts_with(rest, "file://")) rest = rest.substr(7);
    std::string decoded = percent_decode(rest);
    std::string out;
    out.reserve(decoded.size());
    for (char c : decoded) out.push_back(c == '/' ? '\\' : c);
    size_t start = 0;
    while (start < out.size() && out[start] == '\\') start++;
    out = out.substr(start);
    if (out.size() >= 2 && out[1] == ':' && out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 'a' + 'A');
    return out;
}

void describe_uri(const std::string& uri, std::string& kind, std::string& display_path, std::string& host) {
    if (starts_with(uri, "vscode-remote://")) {
        std::string decoded = percent_decode(uri.substr(16));
        std::string authority = decoded, path;
        size_t slash = decoded.find('/');
        if (slash != std::string::npos) {
            authority = decoded.substr(0, slash);
            path = decoded.substr(slash);
        }
        std::string scheme = authority;
        host.clear();
        size_t plus = authority.find('+');
        if (plus != std::string::npos) {
            scheme = authority.substr(0, plus);
            host = authority.substr(plus + 1);
        }
        kind = "remote:" + scheme;
        display_path = host.empty() ? path : host + ":" + path;
        return;
    }
    display_path = local_path_from_uri(uri);
    kind = ends_with(to_lower_ascii(display_path), ".code-workspace") ? "workspace" : "folder";
    host.clear();
}

std::string project_display_name(const std::string& kind, const std::string& path) {
    std::string normalised = path;
    while (!normalised.empty() && (normalised.back() == '/' || normalised.back() == '\\')) normalised.pop_back();
    size_t pos = normalised.find_last_of("\\/");
    std::string last = pos == std::string::npos ? normalised : normalised.substr(pos + 1);
    if (kind == "workspace") {
        const std::string suffix = ".code-workspace";
        if (ends_with(last, suffix)) last = last.substr(0, last.size() - suffix.size());
        const std::string suffix2 = ".code-workspace.json";
        if (ends_with(last, suffix2)) last = last.substr(0, last.size() - suffix2.size());
        return last;
    }
    return last.empty() ? path : last;
}

struct WorkspaceCandidate {
    std::string uri, kind, path, host, name;
    int64_t stamp = 0;
};
} // namespace

ProjectSnapshot scan_vscode() {
    ProjectSnapshot snap;
    snap.installed = !code_exe().empty();
    std::vector<std::string> roots = vscode_roots();
    if (roots.empty()) return snap;
    snap.source = roots.front();
    std::vector<WorkspaceCandidate> items;
    for (const std::string& root : roots) {
        std::string storage = path_join(path_join(root, "User"), "workspaceStorage");
        for (const DirChild& dir : list_dir(storage)) {
            if (!dir.is_dir) continue;
            std::string workspace_path = path_join(storage, dir.name);
            std::string raw = read_file_text(path_join(workspace_path, "workspace.json"));
            Json json;
            if (raw.empty() || !Json::parse(raw, json)) continue;
            const Json* uri_node = json.get("folder");
            if (!uri_node) uri_node = json.get("workspace");
            if (!uri_node || !uri_node->is_string()) continue;
            std::string state = path_join(workspace_path, "state.vscdb");
            int64_t stamp = path_is_file(state) ? file_mtime_ms(state) : file_mtime_ms(workspace_path);
            WorkspaceCandidate c;
            c.uri = uri_node->string;
            describe_uri(c.uri, c.kind, c.path, c.host);
            c.name = project_display_name(starts_with(c.kind, "remote") ? c.kind.substr(0, c.kind.find(':')) : c.kind, c.path);
            c.stamp = stamp;
            items.push_back(std::move(c));
        }
    }
    std::stable_sort(items.begin(), items.end(), [](const WorkspaceCandidate& a, const WorkspaceCandidate& b) { return a.stamp > b.stamp; });
    std::set<std::string> seen;
    std::vector<ProjectEntry> entries;
    for (const WorkspaceCandidate& c : items) {
        if (!seen.insert(c.uri).second) continue;
        ProjectEntry e;
        e.uri = c.uri;
        e.name = c.name;
        e.path = c.path;
        e.kind = c.kind;
        e.remote_host = c.host;
        e.last_used_ms = c.stamp;
        bool remote = starts_with(c.kind, "remote");
        e.exists = remote || path_exists(c.path);
        e.git_branch = (e.exists && !remote) ? branch_from_head(c.path) : "";
        e.git_dirty = 0;
        entries.push_back(std::move(e));
        if (entries.size() >= 200) break;
    }
    std::stable_sort(entries.begin(), entries.end(), [](const ProjectEntry& a, const ProjectEntry& b) {
        if (a.last_used_ms != b.last_used_ms) return a.last_used_ms > b.last_used_ms;
        return a.name < b.name;
    });
    snap.entries = std::move(entries);
    return snap;
}

// ------------------------------------------------------------------ Winc scan

namespace {
int64_t winc_to_ms(double value) {
    if (value >= 1e14) return (int64_t)(value / 1000.0);
    if (value >= 1e11) return (int64_t)value;
    if (value >= 1e9) return (int64_t)(value * 1000.0);
    return 0;
}
std::string folder_key(std::string_view path) {
    std::string out(path);
    while (!out.empty() && (out.back() == '\\' || out.back() == '/')) out.pop_back();
    return to_lower_ascii(out);
}
std::string trim_folder(std::string_view path) {
    std::string out = trim(path);
    while (!out.empty() && (out.back() == '\\' || out.back() == '/')) out.pop_back();
    return out;
}
std::string recent_path_of(const Json& item) {
    if (item.is_string()) return item.string;
    if (!item.is_object()) return "";
    for (const char* key : {"path", "folder", "dir", "root"}) {
        if (const Json* v = item.get(key); v && v->is_string()) return v->string;
    }
    return "";
}
struct WincCandidate {
    std::string path;
    int64_t stamp_ms = 0;
    int64_t sort_ms = 0;
    uint32_t order = 0xFFFFFFFFu;
};
} // namespace

ProjectSnapshot scan_winc() {
    ProjectSnapshot snap;
    snap.installed = !winc_exe().empty();
    std::string state;
    std::string exe = winc_exe();
    if (!exe.empty()) {
        std::string portable = path_join(path_parent(exe), "data\\state.json");
        if (path_is_file(portable)) state = portable;
    }
    if (state.empty()) {
        std::string local = localappdata_dir();
        if (!local.empty()) {
            std::string candidate = path_join(path_join(local, "winc"), "state.json");
            if (path_is_file(candidate)) state = candidate;
        }
    }
    if (state.empty()) return snap;
    snap.source = state;
    std::string raw = read_file_text(state);
    Json json;
    if (raw.empty() || !Json::parse(raw, json)) return snap;

    std::map<std::string, std::pair<std::string, int64_t>> stamps;
    if (const Json* map = json.get("recentFolderOpened"); map && map->is_object()) {
        for (const auto& [path, value] : map->object) {
            if (!value.is_number()) continue;
            int64_t stamp = winc_to_ms(value.number);
            if (stamp <= 0) continue;
            std::string trimmed = trim_folder(path);
            stamps[folder_key(trimmed)] = {trimmed, stamp};
        }
    }
    std::string last = json.get("last") && json.get("last")->is_string() ? folder_key(json.get("last")->string) : "";
    std::vector<std::pair<std::string, uint32_t>> ordered;
    if (const Json* recent = json.get("recent"); recent && recent->is_array()) {
        for (uint32_t i = 0; i < recent->array.size(); i++) {
            std::string p = recent_path_of(recent->array[i]);
            if (!p.empty()) ordered.emplace_back(p, i);
        }
    }
    if (const Json* sessions = json.get("sessions"); sessions && sessions->is_array()) {
        for (const Json& s : sessions->array) {
            if (!s.is_object()) continue;
            const Json* folder = s.get("folder");
            if (folder && folder->is_string()) ordered.emplace_back(folder->string, 0xFFFFFFFFu);
        }
    }
    if (const Json* last_node = json.get("last"); last_node && last_node->is_string())
        ordered.emplace_back(last_node->string, 0xFFFFFFFFu);

    std::map<std::string, WincCandidate> by_key;
    for (const auto& [raw_path, order] : ordered) {
        std::string trimmed = trim_folder(raw_path);
        if (trimmed.empty()) continue;
        std::string key = folder_key(trimmed);
        int64_t stamp = 0;
        auto it = stamps.find(key);
        if (it != stamps.end()) stamp = it->second.second;
        auto existing = by_key.find(key);
        if (existing != by_key.end()) {
            if (stamp > existing->second.stamp_ms) {
                existing->second.stamp_ms = stamp;
                existing->second.sort_ms = stamp;
            }
            if (order < existing->second.order) existing->second.order = order;
        } else {
            WincCandidate c;
            c.path = trimmed;
            c.stamp_ms = stamp;
            c.sort_ms = stamp > 0 ? stamp : (key == last ? INT64_MAX : 0);
            c.order = order;
            by_key[key] = std::move(c);
        }
    }
    for (const auto& [key, stored] : stamps) {
        if (by_key.count(key)) continue;
        WincCandidate c;
        c.path = stored.first;
        c.stamp_ms = stored.second;
        c.sort_ms = stored.second;
        by_key[key] = std::move(c);
    }
    std::vector<WincCandidate> candidates;
    for (auto& [key, c] : by_key) candidates.push_back(std::move(c));
    std::stable_sort(candidates.begin(), candidates.end(), [](const WincCandidate& a, const WincCandidate& b) {
        if (a.sort_ms != b.sort_ms) return a.sort_ms > b.sort_ms;
        if (a.order != b.order) return a.order < b.order;
        return to_lower_ascii(a.path) < to_lower_ascii(b.path);
    });
    if (candidates.size() > 200) candidates.resize(200);
    for (const WincCandidate& c : candidates) {
        ProjectEntry e;
        e.uri = c.path;
        e.path = c.path;
        e.name = project_display_name("folder", c.path);
        e.kind = "folder";
        e.last_used_ms = c.stamp_ms;
        e.exists = path_exists(c.path);
        e.git_branch = e.exists ? branch_from_head(c.path) : "";
        snap.entries.push_back(std::move(e));
    }
    return snap;
}

// ------------------------------------------------------------------ actions

static bool allowed_url_scheme(const std::string& url) {
    std::string lower = to_lower_ascii(trim(url));
    for (const char* s : {"http://", "https://", "file://", "edge://", "about:", "ftp://"})
        if (starts_with(lower, s)) return true;
    return false;
}

bool open_url(const std::string& url_in, const std::string& profile, const std::string& mode, std::string* error) {
    std::string url = trim(url_in);
    if (!allowed_url_scheme(url)) {
        if (error) *error = "不支持的链接类型：" + url;
        return false;
    }
    if (mode == "edge") {
        std::string exe = edge_exe_path();
        if (exe.empty()) {
            if (error) *error = "未找到 msedge.exe";
            return false;
        }
        std::string args;
        if (!profile.empty()) args += "--profile-directory=" + profile + " ";
        args += quote_arg(url);
        if (!spawn_detached(exe, args)) {
            if (error) *error = "启动浏览器失败";
            return false;
        }
        return true;
    }
    if (!spawn_detached("C:\\Windows\\System32\\rundll32.exe", "url.dll,FileProtocolHandler " + quote_arg(url))) {
        if (error) *error = "启动浏览器失败";
        return false;
    }
    return true;
}

bool open_folder_explorer(const std::string& path, std::string* error) {
    if (!spawn_detached("explorer.exe", quote_arg(path))) {
        if (error) *error = "启动资源管理器失败";
        return false;
    }
    return true;
}

static bool is_local_path_input(const std::string& path) {
    std::string t = path;
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') t = t.substr(1, t.size() - 2);
    t = trim(t);
    if (t.size() < 2) return false;
    if (((t[0] >= 'A' && t[0] <= 'Z') || (t[0] >= 'a' && t[0] <= 'z')) && t[1] == ':') return true;
    return starts_with(t, "\\\\") || starts_with(t, "//");
}

bool open_path(const std::string& path_in, const std::string& mode, std::string* error) {
    std::string trimmed = trim(path_in);
    if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') trimmed = trimmed.substr(1, trimmed.size() - 2);
    if (!is_local_path_input(trimmed)) {
        if (error) *error = "不是本机路径：" + trimmed;
        return false;
    }
    if (!path_exists(trimmed)) {
        if (error) *error = "路径不存在：" + trimmed;
        return false;
    }
    bool dir = path_is_dir(trimmed);
    if (mode == "vscode") {
        std::string exe = code_exe();
        if (exe.empty()) {
            if (error) *error = "未找到 VS Code 安装（Code.exe）";
            return false;
        }
        std::string args = dir ? "--new-window " + quote_arg(trimmed) : "-g " + quote_arg(trimmed);
        if (!spawn_detached(exe, args)) { if (error) *error = "启动失败"; return false; }
        return true;
    }
    if (mode == "terminal") {
        std::string directory = dir ? trimmed : path_parent(trimmed);
        if (!which_exe("wt.exe").empty()) {
            if (!spawn_detached("wt.exe", "-d " + quote_arg(directory))) { if (error) *error = "启动失败"; return false; }
            return true;
        }
        if (!spawn_detached("cmd.exe", "/c start \"\" /D " + quote_arg(directory))) { if (error) *error = "启动失败"; return false; }
        return true;
    }
    if (mode == "reveal") {
        std::string args = dir ? quote_arg(trimmed) : "/select," + quote_arg(trimmed);
        if (!spawn_detached("explorer.exe", args)) { if (error) *error = "启动失败"; return false; }
        return true;
    }
    if (!spawn_detached("explorer.exe", quote_arg(trimmed))) { if (error) *error = "启动失败"; return false; }
    return true;
}

bool open_vscode_uri(const std::string& uri, const std::string& kind, std::string* error) {
    std::string exe = code_exe();
    if (exe.empty()) {
        if (error) *error = "未找到 VS Code 安装（Code.exe）";
        return false;
    }
    std::string args = "--new-window ";
    if (starts_with(kind, "remote")) args += "--folder-uri " + quote_arg(uri);
    else args += quote_arg(local_path_from_uri(uri));
    if (!spawn_detached(exe, args)) {
        if (error) *error = "启动 VS Code 失败";
        return false;
    }
    return true;
}

bool open_winc_project(const std::string& path, std::string* error) {
    std::string exe = winc_exe();
    if (exe.empty()) {
        if (error) *error = "未找到 Winc 安装（winc.exe）";
        return false;
    }
    if (!spawn_detached(exe, quote_arg(path))) {
        if (error) *error = "启动 Winc 失败";
        return false;
    }
    return true;
}

static std::vector<SshHost> parse_ssh_config(const std::string& text) {
    std::vector<SshHost> out, pending;
    auto flush = [&]() {
        for (SshHost& e : pending) {
            if (e.hostname.empty()) e.hostname = e.alias;
            out.push_back(e);
        }
        pending.clear();
    };
    size_t start = 0;
    for (size_t i = 0; i <= text.size(); i++) {
        if (i != text.size() && text[i] != '\n') continue;
        std::string line = trim(std::string_view(text).substr(start, i - start));
        start = i + 1;
        if (line.empty() || line[0] == '#') continue;
        size_t sp = line.find_first_of(" \t");
        if (sp == std::string::npos) continue;
        std::string key = to_lower_ascii(line.substr(0, sp));
        std::string value = trim(line.substr(sp + 1));
        if (key == "host") {
            flush();
            for (const std::string& alias : split_ws(value)) {
                if (alias.find('*') != std::string::npos || alias.find('?') != std::string::npos || alias[0] == '!') continue;
                pending.push_back({alias, "", ""});
            }
        } else if (key == "hostname") {
            for (SshHost& e : pending) if (e.hostname.empty()) e.hostname = value;
        } else if (key == "user") {
            for (SshHost& e : pending) if (e.user.empty()) e.user = value;
        }
    }
    flush();
    std::sort(out.begin(), out.end(), [](const SshHost& a, const SshHost& b) { return a.alias < b.alias; });
    std::vector<SshHost> unique;
    for (const SshHost& h : out) {
        if (!unique.empty() && iequals(unique.back().alias, h.alias)) continue;
        unique.push_back(h);
    }
    return unique;
}

std::vector<SshHost> ssh_hosts() {
    std::string home = userprofile_dir();
    if (home.empty()) return {};
    std::string text = read_file_text(path_join(path_join(home, ".ssh"), "config"));
    if (text.empty()) return {};
    return parse_ssh_config(text);
}

bool ssh_open(const std::string& host_in, const std::string& mode, std::string* error) {
    std::string host = trim(host_in);
    bool valid = !host.empty();
    for (char c : host) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == '@' || c == ':')) { valid = false; break; }
    }
    if (!valid) {
        if (error) *error = "不支持的 SSH 目标：" + host;
        return false;
    }
    if (mode == "vscode") {
        std::string exe = code_exe();
        if (exe.empty()) {
            if (error) *error = "未找到 VS Code 安装（Code.exe）";
            return false;
        }
        std::string authority = replace_all(replace_all(host, "@", "%40"), ":", "%3A");
        std::string uri = "vscode-remote://ssh-remote+" + authority + "/";
        if (!spawn_detached(exe, "--new-window --folder-uri " + quote_arg(uri))) {
            if (error) *error = "启动 VS Code 失败";
            return false;
        }
        return true;
    }
    if (!which_exe("wt.exe").empty()) {
        if (!spawn_detached("wt.exe", "ssh " + host)) { if (error) *error = "启动失败"; return false; }
        return true;
    }
    if (!spawn_detached("cmd.exe", "/c start ssh " + host)) { if (error) *error = "启动失败"; return false; }
    return true;
}

// ------------------------------------------------------------------ Edge tabs

bool is_edge_running() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"msedge.exe") == 0) { found = true; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

namespace {

const char* const kTabTitleMarkers[] = {
    " - 内存使用率", " - 已丢弃", " - 睡眠", " - 已静音",
    " - 正在播放", " - 音频", " - 已固定", " - 阅读器",
};

std::string clean_text(const std::string& text) {
    std::wstring w = widen(text);
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w) {
        if (c == 0x200B || c == 0x200C || c == 0xFEFF) continue;
        out.push_back(c);
    }
    return trim(narrow(out));
}

std::string clean_tab_title(const std::string& raw) {
    std::string text = clean_text(raw);
    for (;;) {
        std::string lower = to_lower_ascii(text);
        size_t cut = std::string::npos;
        for (const char* marker : kTabTitleMarkers) {
            size_t pos = lower.rfind(marker);
            if (pos != std::string::npos) { cut = pos; break; }
        }
        if (cut == std::string::npos) break;
        text = trim(text.substr(0, cut));
    }
    return text;
}

std::string normalize_title(const std::string& title) {
    std::string cleaned = to_lower_ascii(clean_text(title));
    return join(split_ws(cleaned), " ");
}

// Copies Edge's locked history database aside and maps title -> newest URL
// through the sqlite3 API exported by the in-box winsqlite3.dll.
std::map<std::string, std::string> history_titles(const std::string& user_data) {
    std::map<std::string, std::string> out;
    std::string profile = path_join(user_data, "Default");
    std::string source = path_join(profile, "History");
    if (!path_is_file(source)) return out;
    std::string stamp = std::to_string(GetCurrentProcessId()) + "-" + std::to_string(now_ms());
    std::string copy = path_join(temp_dir(), "lumen-history-" + stamp + ".db");
    if (!copy_file_overwrite(source, copy)) return out;
    std::string wal = copy + "-wal", shm = copy + "-shm";
    if (path_is_file(path_join(profile, "History-wal"))) copy_file_overwrite(path_join(profile, "History-wal"), wal);
    if (path_is_file(path_join(profile, "History-shm"))) copy_file_overwrite(path_join(profile, "History-shm"), shm);

    HMODULE lib = LoadLibraryW(L"winsqlite3.dll");
    if (lib) {
        struct sqlite3;
        struct sqlite3_stmt;
        using OpenFn = int(__cdecl*)(const char*, sqlite3**);
        using CloseFn = int(__cdecl*)(sqlite3*);
        using PrepareFn = int(__cdecl*)(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
        using StepFn = int(__cdecl*)(sqlite3_stmt*);
        using ColumnTextFn = const unsigned char* (__cdecl*)(sqlite3_stmt*, int);
        using FinalizeFn = int(__cdecl*)(sqlite3_stmt*);
        auto open_fn = (OpenFn)GetProcAddress(lib, "sqlite3_open");
        auto close_fn = (CloseFn)GetProcAddress(lib, "sqlite3_close");
        auto prepare_fn = (PrepareFn)GetProcAddress(lib, "sqlite3_prepare_v2");
        auto step_fn = (StepFn)GetProcAddress(lib, "sqlite3_step");
        auto column_fn = (ColumnTextFn)GetProcAddress(lib, "sqlite3_column_text");
        auto finalize_fn = (FinalizeFn)GetProcAddress(lib, "sqlite3_finalize");
        sqlite3* db = nullptr;
        if (open_fn && close_fn && prepare_fn && step_fn && column_fn && finalize_fn &&
            open_fn(copy.c_str(), &db) == 0 && db) {
            sqlite3_stmt* stmt = nullptr;
            const char* sql = "SELECT title, url FROM urls WHERE title <> '' ORDER BY last_visit_time DESC LIMIT 20000";
            if (prepare_fn(db, sql, -1, &stmt, nullptr) == 0 && stmt) {
                while (step_fn(stmt) == 100) {
                    const unsigned char* title = column_fn(stmt, 0);
                    const unsigned char* url = column_fn(stmt, 1);
                    if (!title || !url) continue;
                    std::string key = normalize_title((const char*)title);
                    if (key.empty()) continue;
                    out.emplace(key, (const char*)url); // newest first wins
                }
                finalize_fn(stmt);
            }
            close_fn(db);
        }
        FreeLibrary(lib);
    }
    remove_file(copy);
    remove_file(wal);
    remove_file(shm);
    return out;
}

EdgeTabsResult read_tabs_once() {
    EdgeTabsResult result;
    std::string out_path = path_join(temp_dir(), "lumen-tabs-" + std::to_string(GetCurrentProcessId()) + ".json");
    remove_file(out_path);
    std::string encoded = encode_ps_command(kEdgeTabsPs1);
    SetEnvironmentVariableW(L"MANGOBOOK_PAGE_OUT", widen(out_path).c_str());
    CaptureResult capture = run_capture(L"powershell.exe -NoProfile -NonInteractive -EncodedCommand " + widen(encoded), 10000);
    SetEnvironmentVariableW(L"MANGOBOOK_PAGE_OUT", nullptr);
    (void)capture;

    std::string raw = read_file_text(out_path);
    remove_file(out_path);
    Json json;
    if (raw.empty() || !Json::parse(raw, json)) {
        result.reason = "helper-failed";
        return result;
    }
    if (!json.get("ok") || !json.get("ok")->as_bool()) {
        const Json* reason = json.get("reason");
        result.reason = reason ? reason->as_string("unknown") : "unknown";
        return result;
    }
    std::string user_data = edge_user_data_dir();
    std::map<std::string, std::string> history = user_data.empty() ? std::map<std::string, std::string>{} : history_titles(user_data);

    std::string foreground_window;
    const Json* windows = json.get("windows");
    if (windows && windows->is_array()) {
        for (const Json& window : windows->array) {
            if (!window.is_object()) continue;
            std::string browser = window.get("browser") ? window.get("browser")->as_string() : "";
            std::string window_title = window.get("title") ? window.get("title")->as_string() : "";
            bool foreground = window.get("foreground") && window.get("foreground")->as_bool();
            std::string active_url = normalize_url_input(window.get("activeUrl") ? window.get("activeUrl")->as_string() : "");
            if (foreground) foreground_window = window_title;
            const Json* tabs = window.get("tabs");
            if (!tabs || !tabs->is_array()) continue;
            for (const Json& t : tabs->array) {
                if (!t.is_object()) continue;
                std::string title = clean_tab_title(t.get("title") ? t.get("title")->as_string() : "");
                bool active = t.get("selected") && t.get("selected")->as_bool();
                std::string url;
                if (active && !active_url.empty()) url = active_url;
                else {
                    std::string key = normalize_title(title);
                    auto it = history.find(key);
                    if (it != history.end()) url = it->second;
                }
                result.tabs.push_back({title, url, window_title, browser, active});
            }
        }
    }
    if (result.tabs.empty()) {
        result.reason = "no-tabs";
        return result;
    }
    auto rank = [&](const TabInfo& t) {
        int value = 0;
        if (!foreground_window.empty() && t.window == foreground_window) value += 2;
        if (t.active) value += 1;
        return 2 - value;
    };
    std::stable_sort(result.tabs.begin(), result.tabs.end(), [&](const TabInfo& a, const TabInfo& b) { return rank(a) < rank(b); });
    result.ok = true;
    result.reason.clear();
    result.profile_label = json.get("profileLabel") ? json.get("profileLabel")->as_string() : "";
    return result;
}

} // namespace

EdgeTabsResult read_edge_tabs() {
    EdgeTabsResult last = read_tabs_once();
    for (int attempt = 0; attempt < 2; attempt++) {
        if (last.ok || last.reason == "no-edge-window") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(350));
        last = read_tabs_once();
    }
    return last;
}
