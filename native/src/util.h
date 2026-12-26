#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// --- text (UTF-8 in std::string, UTF-16 in std::wstring) ---
std::wstring widen(std::string_view s);
std::string narrow(std::wstring_view s);

std::string trim(std::string_view s);
std::string to_lower_ascii(std::string_view s);
std::string to_upper_ascii(std::string_view s);
bool iequals(std::string_view a, std::string_view b);
bool istarts_with(std::string_view s, std::string_view prefix);
bool starts_with(std::string_view s, std::string_view prefix);
bool ends_with(std::string_view s, std::string_view suffix);
std::vector<std::string> split(std::string_view s, char sep);
std::vector<std::string> split_ws(std::string_view s);
std::string replace_all(std::string s, std::string_view from, std::string_view to);
std::string join(const std::vector<std::string>& items, std::string_view sep);

// --- filesystem (UTF-8 paths with Windows separators) ---
std::string path_join(std::string_view a, std::string_view b);
std::string path_parent(std::string_view p);
std::string path_filename(std::string_view p);
std::string path_stem(std::string_view p);
std::string path_ext(std::string_view p);
bool path_exists(std::string_view p);
bool path_is_dir(std::string_view p);
bool path_is_file(std::string_view p);
uint64_t file_size(std::string_view p);
int64_t file_mtime_ms(std::string_view p);
bool read_file_bytes(std::string_view p, std::string& out);
std::string read_file_text(std::string_view p);
bool write_file_bytes(std::string_view p, std::string_view data);
bool ensure_dir(std::string_view p);
bool copy_file_overwrite(std::string_view from, std::string_view to);
bool replace_file(std::string_view from_tmp, std::string_view to);
bool remove_file(std::string_view p);
struct DirChild {
    std::string name;
    bool is_dir = false;
};
std::vector<DirChild> list_dir(std::string_view p);

std::string get_env(std::string_view name);
std::string temp_dir();
std::string appdata_dir();
std::string localappdata_dir();
std::string userprofile_dir();

// --- time / ids ---
int64_t now_ms();
int64_t now_ns();
std::string relative_time(int64_t ms, int64_t now);
std::string chrome_time_now();
std::string new_guid();
uint64_t hash_bytes(std::string_view data, uint64_t seed = 1469598103934665603ull);

// --- misc ---
std::string html_escape(std::string_view s);
std::string base64_encode(std::string_view bytes);
std::string encode_ps_command(std::string_view script);
std::string url_host(std::string_view url);
std::string url_rest(std::string_view url);
std::string normalize_url_input(std::string_view raw);
int badge_hue(std::string_view seed);
std::string first_char_upper(std::string_view utf8);

// --- processes / registry ---
struct CaptureResult {
    bool started = false;
    int exit_code = -1;
    std::string out;
};
CaptureResult run_capture(const std::wstring& cmdline, uint32_t timeout_ms);
bool spawn_detached(const std::string& exe, const std::string& args);
std::string which_exe(std::string_view exe_name);
std::string app_path_exe(std::string_view exe_name);
bool registry_dword(void* root_key, const wchar_t* subkey, const wchar_t* value, uint32_t& out);
bool system_prefers_dark();
// HKCU\...\CurrentVersion\Run entry for "Lumen" (per-user logon launch).
bool autostart_enabled();
bool set_autostart(bool enabled);
