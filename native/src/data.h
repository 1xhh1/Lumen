#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ---- Edge bookmarks ---------------------------------------------------------
struct Bookmark {
    std::string id;
    std::string title;
    std::string url;
    std::string path;
    std::vector<std::string> path_parts;
    std::string root;
    std::string root_label;
    std::string profile;
    std::string profile_label;
    int64_t date_added_ms = 0;
    uint32_t duplicates = 0;
};

struct ProfileInfo {
    std::string dir;
    std::string label;
    size_t count = 0;
};

struct Snapshot {
    std::vector<Bookmark> bookmarks;
    std::vector<ProfileInfo> profiles;
    uint64_t revision = 0;
    std::string source;
    std::vector<std::string> warnings;
};

std::string edge_user_data_dir();
std::string edge_exe_path();
uint64_t current_bookmarks_revision();
Snapshot scan_bookmarks(bool force = false);
std::string export_bookmarks_html(std::string* error);

// ---- Editor projects (VS Code / Winc) ---------------------------------------
struct ProjectEntry {
    std::string uri;
    std::string name;
    std::string path;
    std::string kind; // folder | workspace | remote:<scheme> (Winc: always folder)
    std::string remote_host;
    int64_t last_used_ms = 0;
    bool exists = false;
    std::string git_branch;
    uint32_t git_dirty = 0;
};

struct ProjectSnapshot {
    std::vector<ProjectEntry> entries;
    bool installed = false;
    std::string source;
};

std::string code_exe();
std::string winc_exe();
ProjectSnapshot scan_vscode();
ProjectSnapshot scan_winc();
void fill_git_dirty(std::vector<ProjectEntry>& entries);
std::string git_branch_of(const std::string& path);

// ---- Actions ----------------------------------------------------------------
bool open_url(const std::string& url, const std::string& profile, const std::string& mode, std::string* error);
bool open_folder_explorer(const std::string& path, std::string* error);
bool open_path(const std::string& path, const std::string& mode, std::string* error);
bool open_vscode_uri(const std::string& uri, const std::string& kind, std::string* error);
bool open_winc_project(const std::string& path, std::string* error);
bool ssh_open(const std::string& host, const std::string& mode, std::string* error);
struct SshHost {
    std::string alias;
    std::string hostname;
    std::string user;
};
std::vector<SshHost> ssh_hosts();

// ---- Edge tabs --------------------------------------------------------------
struct TabInfo {
    std::string title;
    std::string url;
    std::string window;
    std::string browser;
    bool active = false;
};
struct EdgeTabsResult {
    bool ok = false;
    std::string reason;
    std::vector<TabInfo> tabs;
    std::string profile_label;
};
bool is_edge_running();
EdgeTabsResult read_edge_tabs();

// ---- Bookmark mutations (backup + atomic replace + verify) ------------------
struct MutateResult {
    bool ok = false;
    std::string message;
    bool verified = false;
    std::string backup;
};
MutateResult create_folder(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& name);
MutateResult add_bookmark_crud(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& url, const std::string& title);
MutateResult update_bookmark(const std::string& profile, const std::string& id, const std::string* title, const std::string* url);
MutateResult delete_bookmark(const std::string& profile, const std::string& id);
MutateResult move_bookmark(const std::string& profile, const std::string& id, const std::vector<std::string>& folder_path);
MutateResult rename_folder(const std::string& profile, const std::vector<std::string>& folder_path, const std::string& name);
MutateResult delete_folder(const std::string& profile, const std::vector<std::string>& folder_path);
