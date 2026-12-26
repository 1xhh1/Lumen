#include "util.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

std::wstring widen(std::string_view s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
    return out;
}

std::string narrow(std::wstring_view s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    auto ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; };
    while (a < b && ws((unsigned char)s[a])) a++;
    while (b > a && ws((unsigned char)s[b - 1])) b--;
    return std::string(s.substr(a, b - a));
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return out;
}

std::string to_upper_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    return to_lower_ascii(a) == to_lower_ascii(b);
}

bool istarts_with(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size()) return false;
    return iequals(s.substr(0, prefix.size()), prefix);
}

bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

std::vector<std::string> split(std::string_view s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == sep) {
            out.emplace_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

std::vector<std::string> split_ws(std::string_view s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        size_t start = i;
        while (i < s.size() && !(s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        if (i > start) out.emplace_back(s.substr(start, i - start));
    }
    return out;
}

std::string replace_all(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string join(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (size_t i = 0; i < items.size(); i++) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

// ---------------------------------------------------------------- filesystem

std::string path_join(std::string_view a, std::string_view b) {
    if (a.empty()) return std::string(b);
    if (b.empty()) return std::string(a);
    std::string out(a);
    if (out.back() != '\\' && out.back() != '/') out.push_back('\\');
    out += b;
    return out;
}

std::string path_parent(std::string_view p) {
    size_t pos = p.find_last_of("\\/");
    if (pos == std::string_view::npos) return "";
    return std::string(p.substr(0, pos));
}

std::string path_filename(std::string_view p) {
    size_t pos = p.find_last_of("\\/");
    return std::string(pos == std::string_view::npos ? p : p.substr(pos + 1));
}

std::string path_stem(std::string_view p) {
    std::string name = path_filename(p);
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return name;
    return name.substr(0, dot);
}

std::string path_ext(std::string_view p) {
    std::string name = path_filename(p);
    size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return "";
    return name.substr(dot);
}

bool path_exists(std::string_view p) {
    return GetFileAttributesW(widen(p).c_str()) != INVALID_FILE_ATTRIBUTES;
}
bool path_is_dir(std::string_view p) {
    DWORD a = GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
bool path_is_file(std::string_view p) {
    DWORD a = GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool file_meta(std::string_view p, WIN32_FILE_ATTRIBUTE_DATA& data) {
    return GetFileAttributesExW(widen(p).c_str(), GetFileExInfoStandard, &data) != 0;
}
uint64_t file_size(std::string_view p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!file_meta(p, d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}
int64_t file_mtime_ms(std::string_view p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!file_meta(p, d)) return 0;
    ULARGE_INTEGER u;
    u.LowPart = d.ftLastWriteTime.dwLowDateTime;
    u.HighPart = d.ftLastWriteTime.dwHighDateTime;
    // FILETIME: 100ns ticks since 1601; convert to Unix ms.
    return (int64_t)(u.QuadPart / 10000 - 11644473600000LL);
}

bool read_file_bytes(std::string_view p, std::string& out) {
    HANDLE h = CreateFileW(widen(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size) || size.QuadPart > (LONGLONG)512 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)size.QuadPart);
    DWORD total = 0;
    while (total < out.size()) {
        DWORD got = 0;
        if (!ReadFile(h, out.data() + total, (DWORD)std::min<size_t>(out.size() - total, 1 << 20), &got, nullptr) || got == 0) break;
        total += got;
    }
    out.resize(total);
    CloseHandle(h);
    return true;
}

std::string read_file_text(std::string_view p) {
    std::string out;
    return read_file_bytes(p, out) ? out : std::string();
}

bool write_file_bytes(std::string_view p, std::string_view data) {
    HANDLE h = CreateFileW(widen(p).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD total = 0;
    bool ok = true;
    while (total < data.size()) {
        DWORD wrote = 0;
        if (!WriteFile(h, data.data() + total, (DWORD)std::min<size_t>(data.size() - total, 1 << 20), &wrote, nullptr)) { ok = false; break; }
        total += wrote;
    }
    CloseHandle(h);
    return ok;
}

bool ensure_dir(std::string_view p) {
    std::wstring wp = widen(p);
    if (CreateDirectoryW(wp.c_str(), nullptr)) return true;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return true;
    return path_is_dir(p);
}

bool copy_file_overwrite(std::string_view from, std::string_view to) {
    return CopyFileW(widen(from).c_str(), widen(to).c_str(), FALSE) != 0;
}

bool replace_file(std::string_view from_tmp, std::string_view to) {
    return MoveFileExW(widen(from_tmp).c_str(), widen(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool remove_file(std::string_view p) {
    return DeleteFileW(widen(p).c_str()) != 0;
}

std::vector<DirChild> list_dir(std::string_view p) {
    std::vector<DirChild> out;
    WIN32_FIND_DATAW fd;
    std::string pattern = path_join(p, "*");
    HANDLE h = FindFirstFileW(widen(pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        out.push_back({narrow(fd.cFileName), (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

std::string get_env(std::string_view name) {
    std::wstring wn = widen(name);
    DWORD n = GetEnvironmentVariableW(wn.c_str(), nullptr, 0);
    if (n == 0) return "";
    std::wstring buf(n, L'\0');
    GetEnvironmentVariableW(wn.c_str(), buf.data(), n);
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return narrow(buf);
}
std::string temp_dir() { return get_env("TEMP"); }
std::string appdata_dir() { return get_env("APPDATA"); }
std::string localappdata_dir() { return get_env("LOCALAPPDATA"); }
std::string userprofile_dir() { return get_env("USERPROFILE"); }

// ---------------------------------------------------------------- time / ids

int64_t now_ms() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000 - 11644473600000LL);
}

int64_t now_ns() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)(u.QuadPart * 100 - 116444736000000000LL);
}

std::string relative_time(int64_t ms, int64_t now) {
    if (ms <= 0) return "";
    int64_t diff = now > ms ? now - ms : 0;
    int64_t minutes = diff / 60000;
    char buf[64];
    if (minutes < 1) return "刚刚";
    if (minutes < 60) {
        std::snprintf(buf, sizeof buf, "%lld 分钟前", (long long)minutes);
        return buf;
    }
    int64_t hours = minutes / 60;
    if (hours < 24) {
        std::snprintf(buf, sizeof buf, "%lld 小时前", (long long)hours);
        return buf;
    }
    int64_t days = hours / 24;
    if (days == 1) return "昨天";
    if (days < 30) {
        std::snprintf(buf, sizeof buf, "%lld 天前", (long long)days);
        return buf;
    }
    ULARGE_INTEGER u;
    u.QuadPart = ((uint64_t)ms + 11644473600000ULL) * 10000ULL;
    FILETIME ft{};
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    FILETIME local{};
    FileTimeToLocalFileTime(&ft, &local);
    SYSTEMTIME st{};
    FileTimeToSystemTime(&local, &st);
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
}

std::string chrome_time_now() {
    return std::to_string((uint64_t)(now_ms() + 11644473600000LL) * 1000ULL);
}

std::string new_guid() {
    static std::mutex lock;
    static uint64_t state = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (state == 0)
            state = ((uint64_t)now_ns() ^ (((uint64_t)GetCurrentProcessId()) << 32)) | 1;
        auto next = [&]() {
            state ^= state >> 12;
            state ^= state << 25;
            state ^= state >> 27;
            return state * 0x2545F4914F6CDD1DULL;
        };
        uint64_t a = next(), b = next();
        char hex[64];
        std::snprintf(hex, sizeof hex, "%016llx%016llx", (unsigned long long)a, (unsigned long long)b);
        char out[40];
        std::snprintf(out, sizeof out, "%.8s-%.4s-4%.3s-a%.3s-%.12s", hex, hex + 8, hex + 13, hex + 17, hex + 20);
        return out;
    }
}

uint64_t hash_bytes(std::string_view data, uint64_t seed) {
    uint64_t h = seed;
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

std::string html_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

std::string base64_encode(std::string_view bytes) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(bytes.size() * 4 / 3 + 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned b0 = (unsigned char)bytes[i];
        unsigned b1 = i + 1 < bytes.size() ? (unsigned char)bytes[i + 1] : 0;
        unsigned b2 = i + 2 < bytes.size() ? (unsigned char)bytes[i + 2] : 0;
        unsigned triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(table[(triple >> 18) & 63]);
        out.push_back(table[(triple >> 12) & 63]);
        out.push_back(i + 1 < bytes.size() ? table[(triple >> 6) & 63] : '=');
        out.push_back(i + 2 < bytes.size() ? table[triple & 63] : '=');
    }
    return out;
}

std::string encode_ps_command(std::string_view script) {
    std::wstring w = widen(script);
    return base64_encode(std::string_view((const char*)w.data(), w.size() * sizeof(wchar_t)));
}

std::string url_host(std::string_view url) {
    size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) return "";
    std::string_view rest = url.substr(scheme + 3);
    size_t end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, end);
    size_t at = authority.rfind('@');
    if (at != std::string_view::npos) authority = authority.substr(at + 1);
    std::string host;
    if (!authority.empty() && authority[0] == '[') {
        size_t close = authority.find(']');
        host = std::string(authority.substr(0, close == std::string_view::npos ? authority.size() : close + 1));
    } else {
        size_t colon = authority.find(':');
        host = std::string(authority.substr(0, colon));
    }
    host = to_lower_ascii(host);
    if (istarts_with(host, "www.")) host = host.substr(4);
    return host;
}

std::string url_rest(std::string_view url) {
    size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) return std::string(url);
    size_t slash = url.find('/', scheme + 3);
    if (slash == std::string_view::npos) return "";
    return std::string(url.substr(slash));
}

static std::string clean_zero_width(std::string_view s) {
    std::wstring w = widen(s);
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w) {
        if (c == 0x200B || c == 0x200C || c == 0xFEFF) continue;
        out.push_back(c);
    }
    return trim(narrow(out));
}

std::string normalize_url_input(std::string_view raw) {
    std::string url = clean_zero_width(raw);
    if (url.empty()) return url;
    std::string lower = to_lower_ascii(url);
    for (const char* prefix : {"http://", "https://", "file://", "edge://", "about:", "ftp://"}) {
        if (starts_with(lower, prefix)) return url;
    }
    std::string host_port = url.substr(0, url.find('/'));
    std::string host = host_port.substr(0, host_port.find(':'));
    bool looks_like_ip = !host.empty() && host.find('.') != std::string::npos &&
                         std::all_of(host.begin(), host.end(), [](char c) { return (c >= '0' && c <= '9') || c == '.'; });
    bool is_local = looks_like_ip || iequals(host, "localhost") || host.find('.') == std::string::npos;
    return (is_local ? "http://" : "https://") + url;
}

int badge_hue(std::string_view seed) {
    int hash = 0;
    size_t i = 0;
    while (i < seed.size()) {
        unsigned char c = (unsigned char)seed[i];
        uint32_t cp = c;
        size_t extra = 0;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        i++;
        for (size_t k = 0; k < extra && i < seed.size(); k++, i++) cp = (cp << 6) | ((unsigned char)seed[i] & 0x3F);
        hash = (int)(((long long)hash * 31 + (long long)cp) % 360);
    }
    return hash;
}

std::string first_char_upper(std::string_view utf8) {
    if (utf8.empty()) return "?";
    std::wstring w = widen(utf8);
    if (w.empty()) return "?";
    wchar_t c = w[0];
    if (c >= L'a' && c <= L'z') c = (wchar_t)(c - L'a' + L'A');
    std::wstring one(1, c);
    return narrow(one);
}

// ---------------------------------------------------------------- processes

CaptureResult run_capture(const std::wstring& cmdline, uint32_t timeout_ms) {
    CaptureResult result;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE out_read = nullptr, out_write = nullptr;
    if (!CreatePipe(&out_read, &out_write, &sa, 0)) return result;
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out_write;
    si.hStdError = out_write;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(out_write);
    if (!ok) {
        CloseHandle(out_read);
        return result;
    }
    result.started = true;
    CloseHandle(pi.hThread);
    uint64_t start = (uint64_t)GetTickCount64();
    for (;;) {
        DWORD available = 0;
        if (PeekNamedPipe(out_read, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            char buf[8192];
            DWORD got = 0;
            if (ReadFile(out_read, buf, available < sizeof buf ? available : (DWORD)sizeof buf, &got, nullptr) && got > 0) {
                result.out.append(buf, got);
                continue;
            }
        }
        DWORD wait = WaitForSingleObject(pi.hProcess, 20);
        if (wait == WAIT_OBJECT_0) {
            // Drain remaining bytes.
            for (;;) {
                DWORD avail2 = 0;
                if (!PeekNamedPipe(out_read, nullptr, 0, nullptr, &avail2, nullptr) || avail2 == 0) break;
                char buf[8192];
                DWORD got = 0;
                if (!ReadFile(out_read, buf, avail2 < sizeof buf ? avail2 : (DWORD)sizeof buf, &got, nullptr) || got == 0) break;
                result.out.append(buf, got);
            }
            break;
        }
        if ((uint64_t)GetTickCount64() - start > timeout_ms) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 500);
            break;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exit_code = (int)code;
    CloseHandle(pi.hProcess);
    CloseHandle(out_read);
    return result;
}

bool spawn_detached(const std::string& exe_in, const std::string& args_in) {
    std::wstring exe = widen(exe_in);
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args_in.empty()) {
        cmd += L" ";
        cmd += widen(args_in);
    }
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmd;
    BOOL ok = CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

std::string which_exe(std::string_view exe_name) {
    std::string name(exe_name);
    std::string path = get_env("PATH");
    for (const std::string& dir : split(path, ';')) {
        if (dir.empty()) continue;
        std::string candidate = path_join(dir, name);
        if (path_is_file(candidate)) return candidate;
        if (path_ext(name).empty()) {
            candidate = path_join(dir, name + ".exe");
            if (path_is_file(candidate)) return candidate;
        }
    }
    return "";
}

std::string app_path_exe(std::string_view exe_name) {
    std::wstring sub = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + widen(exe_name);
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) continue;
        wchar_t buf[1024];
        DWORD size = sizeof buf;
        DWORD type = 0;
        LSTATUS st = RegQueryValueExW(key, nullptr, nullptr, &type, (LPBYTE)buf, &size);
        RegCloseKey(key);
        if (st != ERROR_SUCCESS) continue;
        std::wstring value(buf, size / sizeof(wchar_t));
        while (!value.empty() && (value.back() == L'\0' || value.back() == L' ')) value.pop_back();
        if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') value = value.substr(1, value.size() - 2);
        std::string path = narrow(value);
        if (path_is_file(path)) return path;
    }
    return "";
}

bool registry_dword(void* root_key, const wchar_t* subkey, const wchar_t* value, uint32_t& out) {
    DWORD data = 0, size = sizeof data;
    if (RegGetValueW((HKEY)root_key, subkey, value, RRF_RT_REG_DWORD, nullptr, &data, &size) != ERROR_SUCCESS) return false;
    out = data;
    return true;
}

bool system_prefers_dark() {
    uint32_t light = 1;
    if (registry_dword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", light))
        return light == 0;
    return false;
}

namespace {
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"Lumen";
} // namespace

bool autostart_enabled() {
    wchar_t buf[32768];
    DWORD size = sizeof(buf);
    LONG r = RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, buf, &size);
    return r == ERROR_SUCCESS && size > sizeof(wchar_t);
}

bool set_autostart(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    bool ok = false;
    if (enabled) {
        wchar_t exe[32768];
        DWORD n = GetModuleFileNameW(nullptr, exe, 32768);
        if (n > 0 && n < 32768) {
            std::wstring quoted = L"\"" + std::wstring(exe, n) + L"\"";
            ok = RegSetValueExW(key, kRunValue, 0, REG_SZ, (const BYTE*)quoted.c_str(),
                                (DWORD)((quoted.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
        }
    } else {
        LONG r = RegDeleteValueW(key, kRunValue);
        ok = (r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(key);
    return ok;
}