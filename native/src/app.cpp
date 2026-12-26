#include "app.h"

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <thread>

#include "json.h"
#include "util.h"

namespace {

std::wstring to_wstring(const std::string& s) { return widen(s); }
std::string from_wstring(const std::wstring& s) { return narrow(s); }

std::wstring lower_w(std::wstring s) {
    for (wchar_t& c : s) c = (wchar_t)towlower(c);
    return s;
}

bool set_clipboard_text(const std::string& text) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    std::wstring w = widen(text);
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) {
        CloseClipboard();
        return false;
    }
    void* dst = GlobalLock(mem);
    std::memcpy(dst, w.c_str(), bytes);
    GlobalUnlock(mem);
    SetClipboardData(CF_UNICODETEXT, mem);
    CloseClipboard();
    return true;
}

LRESULT CALLBACK edit_subclass(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    App* app = (App*)GetWindowLongPtrW(GetParent(hwnd), GWLP_USERDATA);
    auto prev = [&]() -> LRESULT {
        WNDPROC proc = nullptr;
        if (app) proc = app->edit_prev_proc_get();
        return CallWindowProcW(proc, hwnd, msg, wparam, lparam);
    };
    if (!app) return DefWindowProcW(hwnd, msg, wparam, lparam);
    // Keys consumed by an active IME (candidate navigation, commit, cancel)
    // arrive as VK_PROCESSKEY and must reach the edit control untouched.
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && wparam != VK_PROCESSKEY) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (app->on_edit_key_handle(hwnd, (int)wparam, ctrl, shift, alt)) return 0;
    }
    if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        InvalidateRect(GetParent(hwnd), nullptr, FALSE);
    }
    return prev();
}

void post_worker(HWND hwnd, UINT msg, void* payload) {
    if (!PostMessageW(hwnd, msg, 0, (LPARAM)payload)) {
        // Window vanished while the worker ran; the payload is simply dropped.
    }
}

// ------------------------------------------------------------------ search

const std::wstring kSeparators = L" \t/\\-_.:|?&=#@+()[]{}<>，。、·";

bool is_boundary(const std::wstring& text, size_t index) {
    if (index == 0) return true;
    return kSeparators.find(text[index - 1]) != std::wstring::npos;
}

struct MatchResult {
    double score = 0;
    std::vector<int> indices;
    bool found = false;
};

MatchResult match_subsequence(const std::wstring& text, const std::wstring& needle) {
    MatchResult out;
    if (needle.empty()) { out.found = true; return out; }
    std::wstring lower_text = lower_w(text);
    double score = 0;
    size_t cursor = 0;
    long long previous = -2;
    for (wchar_t raw : needle) {
        wchar_t target = (wchar_t)towlower(raw);
        size_t found = std::wstring::npos;
        for (size_t i = cursor; i < lower_text.size(); i++) {
            if (lower_text[i] == target) { found = i; break; }
        }
        if (found == std::wstring::npos) return MatchResult{};
        double step = 1.0;
        if ((long long)found == previous + 1) step += 3.0;
        if (is_boundary(text, found)) step += 2.0;
        if (text[found] == raw) step += 0.5;
        if (previous >= 0) step -= std::min<long long>((long long)found - previous - 1, 6) * 0.2;
        score += step;
        out.indices.push_back((int)found);
        previous = (long long)found;
        cursor = found + 1;
    }
    if (lower_text.find(lower_w(needle)) != std::wstring::npos) score += 6.0;
    out.score = score;
    out.found = true;
    return out;
}

std::wstring normalise_url_w(const std::wstring& url) {
    size_t pos = url.find(L"://");
    if (pos != std::wstring::npos) {
        bool alpha = pos > 0;
        for (size_t i = 0; i < pos; i++) if (!iswalpha(url[i])) alpha = false;
        if (alpha) return url.substr(pos + 3);
    }
    return url;
}

struct SearchHit {
    int bookmark_index = -1;
    double score = 0;
    std::vector<int> title_matches, path_matches;
};

int compare_zh(const std::wstring& a, const std::wstring& b, bool numeric = false) {
    DWORD flags = NORM_IGNORECASE | (numeric ? SORT_DIGITSASNUMBERS : 0);
    int r = CompareStringEx(L"zh-CN", flags, a.c_str(), (int)a.size(), b.c_str(), (int)b.size(), nullptr, nullptr, 0);
    if (r == 0) r = CompareStringW(LOCALE_USER_DEFAULT, flags, a.c_str(), (int)a.size(), b.c_str(), (int)b.size());
    return r - 2; // CSTR_LESS_THAN=1 -> -1, EQUAL=2 -> 0, GREATER=3 -> 1
}

// ------------------------------------------------------------ smart detect

bool starts_url_scheme(const std::wstring& lower) {
    if (!(lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)) return false;
    for (size_t i = lower.find(L"://") + 3; i < lower.size(); i++)
        if (iswspace(lower[i])) return false;
    return lower.size() > lower.find(L"://") + 3;
}

bool is_jira_key(const std::wstring& t) {
    if (t.empty() || !iswalpha(t[0])) return false;
    size_t i = 1;
    while (i < t.size() && (iswalnum(t[i]) || false) && i < 11) i++;
    if (i > 10) return false;
    if (i >= t.size() || t[i] != L'-') return false;
    size_t digits = 0;
    for (size_t k = i + 1; k < t.size(); k++, digits++) if (!iswdigit(t[k])) return false;
    if (digits < 1 || digits > 6) return false;
    // Any remaining character would have been rejected by the loop above.
    return true;
}

bool is_ip_host(const std::wstring& t) {
    // ^\d{1,3}(\.\d{1,3}){3}(:\d+)?(/\S*)?$
    size_t i = 0;
    for (int part = 0; part < 4; part++) {
        size_t start = i;
        while (i < t.size() && iswdigit(t[i]) && i - start < 4) i++;
        size_t len = i - start;
        if (len < 1 || len > 3) return false;
        if (part < 3) {
            if (i >= t.size() || t[i] != L'.') return false;
            i++;
        }
    }
    if (i < t.size()) {
        if (t[i] == L':') {
            i++;
            size_t d = i;
            while (i < t.size() && iswdigit(t[i])) i++;
            if (i == d) return false;
        }
        if (i < t.size()) {
            if (t[i] != L'/') return false;
            for (; i < t.size(); i++) if (iswspace(t[i])) return false;
        }
    }
    return true;
}

bool is_host_name(const std::wstring& t) {
    // ^(?:[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?\.)+[A-Za-z]{2,}(:\d+)?(/\S*)?$
    size_t i = 0;
    int labels = 0;
    while (true) {
        if (i >= t.size() || !iswalnum(t[i])) return false;
        i++;
        while (i < t.size() && (iswalnum(t[i]) || t[i] == L'-')) i++;
        if (t[i - 1] == L'-') return false; // label must not end with '-'
        labels++;
        if (i < t.size() && t[i] == L'.') {
            i++;
            // Decide whether the segment after this dot is the final TLD:
            // letters only (2+), then end of input, a port or a path.
            size_t probe = i;
            while (probe < t.size() && iswalpha(t[probe])) probe++;
            if (probe - i >= 2 && (probe == t.size() || t[probe] == L':' || t[probe] == L'/')) {
                i = probe;
                if (i < t.size()) {
                    if (t[i] == L':') {
                        i++;
                        size_t d = i;
                        while (i < t.size() && iswdigit(t[i])) i++;
                        if (i == d) return false;
                    }
                    if (i < t.size()) {
                        if (t[i] != L'/') return false;
                        for (; i < t.size(); i++) if (iswspace(t[i])) return false;
                    }
                }
                return labels >= 1;
            }
            continue;
        }
        break;
    }
    return false;
}

bool is_local_path_w(const std::wstring& t) {
    if (t.size() < 3) return false;
    if (iswalpha(t[0]) && t[1] == L':' && (t[2] == L'\\' || t[2] == L'/')) return true;
    return t.rfind(L"\\\\", 0) == 0 || t.rfind(L"//", 0) == 0;
}

std::wstring strip_quotes_w(const std::wstring& in) {
    std::wstring t = in;
    while (!t.empty() && iswspace(t.front())) t.erase(t.begin());
    while (!t.empty() && iswspace(t.back())) t.pop_back();
    if (t.size() > 1 && ((t.front() == L'"' && t.back() == L'"') || (t.front() == L'\'' && t.back() == L'\''))) {
        std::wstring inner = t.substr(1, t.size() - 2);
        size_t a = 0, b = inner.size();
        while (a < b && iswspace(inner[a])) a++;
        while (b > a && iswspace(inner[b - 1])) b--;
        return inner.substr(a, b - a);
    }
    return t;
}

std::wstring local_name_w(const std::wstring& path) {
    std::wstring p = path;
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    size_t pos = p.find_last_of(L"\\/");
    std::string name = from_wstring(pos == std::wstring::npos ? p : p.substr(pos + 1));
    return widen(name);
}

std::wstring with_url_scheme(const std::wstring& text) {
    size_t slash = text.find(L'/');
    std::wstring host_part = slash == std::wstring::npos ? text : text.substr(0, slash);
    size_t colon = host_part.find(L':');
    std::wstring host = colon == std::wstring::npos ? host_part : host_part.substr(0, colon);
    bool looks_ip = is_ip_host(host_part);
    if (!looks_ip) {
        // bare a.b.c.d host check
        int dots = 0;
        bool ok = !host.empty();
        for (wchar_t c : host) {
            if (c == L'.') dots++;
            else if (!iswdigit(c)) { ok = false; break; }
        }
        looks_ip = ok && dots == 3;
    }
    std::wstring lower_host = lower_w(host);
    bool is_local = looks_ip || lower_host == L"localhost" || host.find(L'.') == std::wstring::npos;
    return (is_local ? L"http://" : L"https://") + text;
}

} // namespace

// ---------------------------------------------------------------- accessors for subclass

bool App::on_edit_key_handle(HWND edit, int vk, bool ctrl, bool shift, bool alt) {
    before_subclass_key();
    // Ctrl+C keeps copying selected text inside the field; with no selection in
    // the search / tabs filter it copies the highlighted list item instead.
    if (ctrl && !alt && vk == 'C' && edit) {
        DWORD sel_start = 0, sel_end = 0;
        SendMessageW(edit, EM_GETSEL, (WPARAM)&sel_start, (LPARAM)&sel_end);
        if (sel_end > sel_start) return false;
        if (edit != edit_search_ && edit != edit_tabs_filter_) return false;
    }
    if (help_popup_) {
        if (vk == VK_ESCAPE || (ctrl && vk == VK_OEM_2)) {
            help_popup_ = false;
            focus_search(false);
            invalidate();
        }
        return true;
    }
    bool handled = false;
    if (theme_popup_ && edit == edit_theme_jira_) {
        if (vk == VK_RETURN) {
            jira_base_raw_ = trim(jira_field_);
            save_settings();
            show_toast("Jira 地址已保存");
            handled = true;
        } else if (vk == VK_ESCAPE) {
            theme_popup_ = false;
            handled = true;
        }
    } else if (dlg_.kind != DialogKind::None) {
        if (vk == VK_RETURN) {
            if (!dlg_.busy) submit_dialog();
            handled = true;
        } else if (vk == VK_ESCAPE) {
            if (!dlg_.busy) close_dialog();
            handled = true;
        }
    } else if (folder_popup_) {
        if (vk == VK_ESCAPE) {
            folder_popup_ = false;
            handled = true;
            invalidate();
        } else if (vk == VK_DOWN || vk == VK_UP) {
            handled = true;
        }
    } else if (edit == edit_tabs_filter_ && vk == VK_ESCAPE && !tabs_query_.empty()) {
        tabs_query_.clear();
        sync_edit_text(edit_tabs_filter_, "");
        selected_ = 0;
        rebuild_rows();
        handled = true;
    } else {
        handled = handle_global_key(vk, ctrl, shift, alt, edit == edit_search_);
    }
    if (handled) invalidate();
    return handled;
}

WNDPROC App::edit_prev_proc_get() const { return edit_prev_proc_; }

void App::on_edit_key(HWND edit, int vk, bool ctrl, bool shift, bool alt) {
    // Kept for direct dispatch from main.cpp when needed.
    on_edit_key_handle(edit, vk, ctrl, shift, alt);
}

// ---------------------------------------------------------------- construction

App::App() {}

void App::invalidate() { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }

void App::before_subclass_key() {}

void App::load_settings() {
    std::string raw = read_file_text(path_join(path_join(appdata_dir(), "Lumen"), "settings.json"));
    Json json;
    if (raw.empty() || !Json::parse(raw, json)) return;
    if (const Json* v = json.get("accent"); v && v->is_string()) {
        accent_ = v->string;
        bool known = false;
        for (const char* id : kAccentIds) if (accent_ == id) known = true;
        if (!known) accent_ = "blue";
    }
    if (const Json* v = json.get("mode"); v && v->is_string()) mode_ = v->string;
    if (const Json* v = json.get("autoHide"); v && v->type == Json::Type::Bool) auto_hide_ = v->boolean;
    if (const Json* v = json.get("jiraBase"); v && v->is_string()) jira_base_raw_ = v->string;
    if (const Json* v = json.get("openMode"); v && v->is_string()) open_mode_ = v->string;
    if (const Json* v = json.get("favorites"); v && v->is_array())
        for (const Json& item : v->array) if (item.is_string()) favorites_.insert(item.string);
    if (const Json* v = json.get("recent"); v && v->is_array())
        for (const Json& item : v->array) {
            if (!item.is_object()) continue;
            const Json* url = item.get("url");
            if (!url || !url->is_string()) continue;
            RecentEntry e;
            e.url = url->string;
            e.ts = item.get("ts") ? (int64_t)item.get("ts")->as_number() : 0;
            recent_.push_back(std::move(e));
        }
    if (const Json* v = json.get("expanded"); v && v->is_array())
        for (const Json& item : v->array) if (item.is_string()) expanded_.insert(item.string);
    if (const Json* v = json.get("expandedReady"); v && v->type == Json::Type::Bool) expanded_ready_ = v->boolean;
}

void App::save_settings() {
    Json json = Json::make_object();
    json.set("accent", Json::make_string(accent_));
    json.set("mode", Json::make_string(mode_));
    json.set("autoHide", Json::make_bool(auto_hide_));
    json.set("jiraBase", Json::make_string(jira_base_raw_));
    json.set("openMode", Json::make_string(open_mode_));
    Json favs = Json::make_array();
    for (const std::string& f : favorites_) favs.push(Json::make_string(f));
    json.set("favorites", std::move(favs));
    Json recent = Json::make_array();
    for (const RecentEntry& r : recent_) {
        Json item = Json::make_object();
        item.set("url", Json::make_string(r.url));
        item.set("ts", Json::make_number((double)r.ts));
        recent.push(std::move(item));
    }
    json.set("recent", std::move(recent));
    Json expanded = Json::make_array();
    for (const std::string& k : expanded_) expanded.push(Json::make_string(k));
    json.set("expanded", std::move(expanded));
    json.set("expandedReady", Json::make_bool(expanded_ready_));
    std::string dir = path_join(appdata_dir(), "Lumen");
    ensure_dir(dir);
    write_file_bytes(path_join(dir, "settings.json"), json.dump());
}

void App::refresh_theme() {
    bool dark = mode_ == "dark" || (mode_ == "system" && system_prefers_dark());
    theme_ = make_theme(dark, accent_);
    ui_.set_theme(&theme_);
    if (hwnd_) {
        BOOL use_dark = dark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &use_dark, sizeof use_dark);
        // Pulse lets DWM pick a neutral frame border (DWMWA_COLOR_NONE).
        DWORD none = 0xFFFFFFFEu;
        DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &none, sizeof none);
    }
    edit_brush_color_ = 0xFFFFFFFF;
    invalidate();
}

bool App::is_dark() const { return theme_.dark; }

COLORREF App::edit_bg_color() const {
    D2D1_COLOR_F c = theme_.fill_input_focus;
    return RGB((BYTE)(c.r * 255), (BYTE)(c.g * 255), (BYTE)(c.b * 255));
}

COLORREF App::edit_text_color() const {
    D2D1_COLOR_F c = theme_.text;
    return RGB((BYTE)(c.r * 255), (BYTE)(c.g * 255), (BYTE)(c.b * 255));
}

HBRUSH App::edit_brush() {
    COLORREF want = edit_bg_color();
    if (!edit_brush_ || edit_brush_color_ != want) {
        if (edit_brush_) DeleteObject(edit_brush_);
        edit_brush_ = CreateSolidBrush(want);
        edit_brush_color_ = want;
    }
    return edit_brush_;
}

void App::create_edits() {
    auto make = [&]() -> HWND {
        HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_LEFT | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd_, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(0, 0));
        SendMessageW(e, EM_LIMITTEXT, 4096, 0);
        SetWindowLongPtrW(e, GWLP_USERDATA, 1);
        edit_prev_proc_ = (WNDPROC)SetWindowLongPtrW(e, GWLP_WNDPROC, (LONG_PTR)edit_subclass);
        if (edit_prev_proc_ == nullptr) {
            // First call returns the previous proc; all edits share it.
        }
        return e;
    };
    edit_search_ = make();
    edit_tabs_filter_ = make();
    edit_theme_jira_ = make();
    edit_dlg1_ = make();
    edit_dlg2_ = make();
    edit_dlg_new_ = make();
    edit_tabs_new_ = make();
    apply_edit_font();
}

void App::apply_edit_font() {
    if (edit_font_) DeleteObject(edit_font_);
    float dpi = ui_.dpi();
    int height = -(int)std::lround(13.0f * dpi / 96.0f);
    edit_font_ = CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI Variable Text");
    for (HWND e : {edit_search_, edit_tabs_filter_, edit_theme_jira_, edit_dlg1_, edit_dlg2_, edit_dlg_new_, edit_tabs_new_}) {
        if (e) SendMessageW(e, WM_SETFONT, (WPARAM)edit_font_, TRUE);
    }
}

void App::sync_edit_text(HWND edit, const std::string& text) {
    if (!edit) return;
    wchar_t buf[8192];
    int len = GetWindowTextW(edit, buf, 8192);
    std::wstring current(buf, len);
    std::wstring want = widen(text);
    if (current == want) return;
    suppress_edit_ = true;
    SetWindowTextW(edit, want.c_str());
    suppress_edit_ = false;
}

void App::place_edit(HWND edit, const Rect& rc, bool visible, const std::wstring& placeholder, const std::string& text) {
    if (!edit) return;
    Placement& p = placements_[edit];
    int px = (int)std::lround(rc.l * ui_.dpi() / 96.0f);
    int py = (int)std::lround(rc.t * ui_.dpi() / 96.0f);
    int pw = (int)std::lround(rc.w() * ui_.dpi() / 96.0f);
    int ph = (int)std::lround(rc.h() * ui_.dpi() / 96.0f);
    if (pw < 1) pw = 1;
    if (ph < 1) ph = 1;
    bool changed = !p.valid || (int)std::lround(p.rc.l) != px || (int)std::lround(p.rc.t) != py ||
                   (int)std::lround(p.rc.w()) != pw || (int)std::lround(p.rc.h()) != ph || p.visible != visible;
    if (changed) {
        p.rc = Rect::xywh((float)px, (float)py, (float)pw, (float)ph);
        p.visible = visible;
        p.valid = true;
        if (visible) {
            SetWindowPos(edit, HWND_TOP, px, py, pw, ph, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else {
            ShowWindow(edit, SW_HIDE);
        }
    }
    if (visible) {
        auto it = cues_.find(edit);
        if (it == cues_.end() || it->second != placeholder) {
            cues_[edit] = placeholder;
            SendMessageW(edit, EM_SETCUEBANNER, TRUE, (LPARAM)placeholder.c_str());
        }
        sync_edit_text(edit, text);
    }
}

void App::focus_search(bool select_all) {
    // The tabs view has no top search box; its in-card filter takes the focus.
    HWND target = (nav_ == Nav::Tabs && edit_tabs_filter_) ? edit_tabs_filter_ : edit_search_;
    if (target) {
        SetFocus(target);
        if (select_all) SendMessageW(target, EM_SETSEL, 0, -1);
    }
    invalidate();
}

std::string App::default_profile() const {
    return snapshot_.profiles.empty() ? "Default" : snapshot_.profiles[0].dir;
}

std::string App::preferred_folder() const {
    for (const FolderOption& o : folder_options_)
        if (o.label == "收藏夹栏") return o.label;
    return folder_options_.empty() ? "收藏夹栏" : folder_options_[0].label;
}

void App::attach(HWND hwnd) {
    hwnd_ = hwnd;
    ui_.init(hwnd);
    load_settings();
    refresh_theme();
    snapshot_ = scan_bookmarks(false);
    ssh_hosts_ = ssh_hosts();
    create_edits();
    rebuild_all();
    ensure_expansion_ready();
    rebuild_rows();
    SetTimer(hwnd_, 1, 20000, nullptr);
    start_projects_worker();
    focus_search(false);
}

void App::shutdown() {
    if (edit_font_) DeleteObject(edit_font_);
    if (edit_brush_) DeleteObject(edit_brush_);
    ui_.shutdown();
}

void App::on_size(int width_px, int height_px, float dpi) {
    ui_.resize((UINT)width_px, (UINT)height_px, dpi);
    win_w_ = ui_.width();
    win_h_ = ui_.height();
    invalidate();
}

void App::on_dpi_changed(float dpi) {
    ui_.resize((UINT)(win_w_ * dpi / 96.0f), (UINT)(win_h_ * dpi / 96.0f), dpi);
    apply_edit_font();
    invalidate();
}

// ---------------------------------------------------------------- tree & rows

std::vector<int> App::compute_pool() const {
    std::vector<int> out;
    const auto& all = snapshot_.bookmarks;
    switch (nav_) {
        case Nav::All:
            for (size_t i = 0; i < all.size(); i++) out.push_back((int)i);
            break;
        case Nav::Starred:
            for (size_t i = 0; i < all.size(); i++) if (favorites_.count(all[i].url)) out.push_back((int)i);
            break;
        case Nav::Recent: {
            std::map<std::string, int> by_url;
            for (size_t i = 0; i < all.size(); i++) by_url.emplace(all[i].url, (int)i);
            std::set<std::string> seen;
            for (const RecentEntry& r : recent_) {
                if (!seen.insert(r.url).second) continue;
                auto it = by_url.find(r.url);
                if (it != by_url.end()) out.push_back(it->second);
            }
            break;
        }
        case Nav::Duplicates: {
            std::vector<int> idx;
            for (size_t i = 0; i < all.size(); i++) if (all[i].duplicates > 0) idx.push_back((int)i);
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return all[a].duplicates > all[b].duplicates; });
            out = idx;
            break;
        }
        case Nav::BookmarkBar:
        case Nav::Other:
        case Nav::Synced:
        case Nav::WorkspacesV2: {
            const char* key = nav_ == Nav::BookmarkBar ? "bookmark_bar" : nav_ == Nav::Other ? "other"
                            : nav_ == Nav::Synced ? "synced" : "workspaces_v2";
            for (size_t i = 0; i < all.size(); i++) if (all[i].root == key) out.push_back((int)i);
            break;
        }
        default:
            break;
    }
    return out;
}

static bool bookmark_less(const Bookmark& a, const Bookmark& b, const std::set<std::string>& favorites) {
    bool star_a = favorites.count(a.url) > 0, star_b = favorites.count(b.url) > 0;
    if (star_a != star_b) return star_a && !star_b;
    return compare_zh(widen(a.title), widen(b.title)) < 0;
}

void App::build_tree(const std::vector<int>& indices, bool strip_root, std::vector<FolderNode>& out) const {
    out.clear();
    struct Build {
        FolderNode node;
        std::vector<std::string> children;
        bool used = false;
    };
    std::map<std::string, Build> builds;
    std::vector<std::string> roots;
    const auto& all = snapshot_.bookmarks;
    auto ensure = [&](const std::string& key, const std::string& name, int depth,
                      const std::vector<std::string>& parts) -> Build& {
        auto it = builds.find(key);
        if (it != builds.end()) return it->second;
        Build b;
        b.node.key = key;
        b.node.name = name;
        b.node.depth = depth;
        b.node.parts = parts;
        auto inserted = builds.emplace(key, std::move(b));
        return inserted.first->second;
    };
    for (int bi : indices) {
        const Bookmark& b = all[bi];
        std::vector<std::string> view_parts;
        size_t start = strip_root ? 1 : 0;
        if (b.path_parts.size() > start)
            view_parts.assign(b.path_parts.begin() + (std::ptrdiff_t)start, b.path_parts.end());
        if (view_parts.empty()) {
            Build& loose = ensure(" / ", "根目录", 0, {});
            if (!loose.used) { loose.used = true; roots.push_back(" / "); }
            loose.node.bookmarks.push_back(bi);
            continue;
        }
        std::string key, parent_key;
        for (size_t i = 0; i < view_parts.size(); i++) {
            key = (i == 0) ? view_parts[0] : key + " / " + view_parts[i];
            std::vector<std::string> parts;
            parts.push_back(b.root_label);
            for (size_t k = 0; k <= i; k++) parts.push_back(view_parts[k]);
            if (!strip_root) parts.erase(parts.begin() + 1);
            Build& cur = ensure(key, view_parts[i], (int)i, parts);
            if (!cur.used) {
                cur.used = true;
                if (i == 0) roots.push_back(key);
                else builds[parent_key].children.push_back(key);
            }
            parent_key = key;
        }
        builds[key].node.bookmarks.push_back(bi);
    }
    std::function<FolderNode(const std::string&)> convert = [&](const std::string& key) -> FolderNode {
        Build& b = builds[key];
        FolderNode node = std::move(b.node);
        for (const std::string& child_key : b.children) node.folders.push_back(convert(child_key));
        std::sort(node.folders.begin(), node.folders.end(), [](const FolderNode& x, const FolderNode& y) {
            return compare_zh(widen(x.name), widen(y.name), true) < 0;
        });
        std::sort(node.bookmarks.begin(), node.bookmarks.end(), [&](int x, int y) {
            return bookmark_less(all[x], all[y], favorites_);
        });
        node.total = (int)node.bookmarks.size();
        for (const FolderNode& child : node.folders) node.total += child.total;
        return node;
    };
    for (const std::string& root_key : roots) out.push_back(convert(root_key));
    std::sort(out.begin(), out.end(), [](const FolderNode& x, const FolderNode& y) {
        return compare_zh(widen(x.name), widen(y.name), true) < 0;
    });
}
void App::flatten_tree(const std::vector<FolderNode>& nodes, std::vector<Row>& out) const {
    std::function<void(const std::vector<FolderNode>&)> walk = [&](const std::vector<FolderNode>& list) {
        for (const FolderNode& node : list) {
            Row f;
            f.kind = Row::Kind::Folder;
            f.key = node.key;
            f.name = node.name;
            f.depth = node.depth;
            f.total = node.total;
            f.expanded = folder_expanded(node.key);
            f.parts = node.parts;
            f.height = 32;
            out.push_back(std::move(f));
            if (!folder_expanded(node.key)) continue;
            walk(node.folders);
            for (int bi : node.bookmarks) {
                Row b;
                b.kind = Row::Kind::Bookmark;
                b.bookmarkIndex = bi;
                b.depth = node.depth + 1;
                b.height = 50;
                out.push_back(std::move(b));
            }
        }
    };
    walk(nodes);
}

void App::collect_folder_options(const std::vector<FolderNode>& nodes, std::vector<FolderOption>& out) const {
    for (const FolderNode& n : nodes) {
        if (n.key != " / ") out.push_back({join(n.parts, " / "), n.parts});
        collect_folder_options(n.folders, out);
    }
}

int App::folder_count() const {
    int count = 0;
    std::function<void(const std::vector<FolderNode>&)> walk = [&](const std::vector<FolderNode>& list) {
        for (const FolderNode& n : list) { count++; walk(n.folders); }
    };
    walk(tree_roots_);
    return count;
}

bool App::all_expanded() const {
    std::vector<std::string> keys;
    std::function<void(const std::vector<FolderNode>&)> walk = [&](const std::vector<FolderNode>& list) {
        for (const FolderNode& n : list) { keys.push_back(n.key); walk(n.folders); }
    };
    walk(tree_roots_);
    if (keys.empty()) return false;
    for (const std::string& k : keys) if (!expanded_.count(k)) return false;
    return true;
}

void App::toggle_folder(const std::string& key) {
    if (expanded_.count(key)) expanded_.erase(key);
    else expanded_.insert(key);
    save_settings();
    rebuild_rows();
    invalidate();
}

void App::expand_all() {
    std::function<void(const std::vector<FolderNode>&)> walk = [&](const std::vector<FolderNode>& list) {
        for (const FolderNode& n : list) { expanded_.insert(n.key); walk(n.folders); }
    };
    walk(tree_roots_);
    save_settings();
    rebuild_rows();
    invalidate();
}

void App::collapse_all() {
    expanded_.clear();
    save_settings();
    rebuild_rows();
    invalidate();
}

void App::reset_expansion() {
    expanded_.clear();
    for (const FolderNode& n : tree_roots_) expanded_.insert(n.key);
    expanded_ready_ = true;
    save_settings();
}

void App::ensure_expansion_ready() {
    if (!expanded_ready_) { reset_expansion(); return; }
    std::vector<std::string> keys;
    std::function<void(const std::vector<FolderNode>&)> walk = [&](const std::vector<FolderNode>& list) {
        for (const FolderNode& n : list) { keys.push_back(n.key); walk(n.folders); }
    };
    walk(all_tree_);
    bool any = false;
    for (const std::string& k : expanded_) if (std::find(keys.begin(), keys.end(), k) != keys.end()) { any = true; break; }
    if (!expanded_.empty() && !any) reset_expansion();
}

void App::jump_to_folder(const std::string& key) {
    if (key.empty()) return;
    for (size_t i = 0; i < rows_.size(); i++) {
        if (rows_[i].kind == Row::Kind::Folder && rows_[i].key == key) {
            selected_ = (int)i;
            ensure_selected_visible();
            invalidate();
            return;
        }
    }
}

std::string App::folder_key_of(const Bookmark& b) const {
    std::vector<std::string> parts = b.path_parts;
    if (nav_ != Nav::All && !parts.empty()) parts.erase(parts.begin());
    return join(parts, " / ");
}

void App::expand_or_down() {
    if (selected_ >= 0 && selected_ < (int)rows_.size()) {
        const Row& row = rows_[selected_];
        if (row.kind == Row::Kind::Folder && !row.expanded) {
            toggle_folder(row.key);
            return;
        }
    }
    move_selection(1);
}

void App::collapse_or_up() {
    if (selected_ < 0 || selected_ >= (int)rows_.size()) return;
    const Row& row = rows_[selected_];
    if (row.kind == Row::Kind::Folder) {
        if (row.expanded) {
            toggle_folder(row.key);
            return;
        }
        size_t pos = row.key.rfind(" / ");
        if (pos != std::string::npos) jump_to_folder(row.key.substr(0, pos));
        return;
    }
    if (row.kind != Row::Kind::Bookmark) return;
    jump_to_folder(folder_key_of(snapshot_.bookmarks[row.bookmarkIndex]));
}

// ---------------------------------------------------------------- detect

void App::recompute_detected() {
    detected_.reset();
    if (nav_ == Nav::Tabs) return;
    std::wstring text = strip_quotes_w(widen(query_));
    if (text.empty()) return;
    bool has_space = false;
    for (wchar_t c : text) if (iswspace(c)) { has_space = true; break; }
    bool ssh_prefixed = false;
    {
        std::wstring lower = lower_w(text);
        if (lower.rfind(L"ssh", 0) == 0 && lower.size() > 3 && iswspace(lower[3])) {
            size_t i = 3;
            while (i < lower.size() && iswspace(lower[i])) i++;
            bool rest_word = i < lower.size();
            for (size_t k = i; k < lower.size(); k++) if (iswspace(lower[k])) rest_word = false;
            ssh_prefixed = rest_word;
        }
    }
    if (text.size() < 3 || (has_space && !ssh_prefixed)) return;

    Detected d;
    if (is_jira_key(text)) {
        std::wstring upper = text;
        for (wchar_t& c : upper) c = (wchar_t)towupper(c);
        std::string url = jira_base() + from_wstring(upper);
        d.kind = "jira";
        d.badge = "J";
        d.title = "打开 Jira 工单 " + from_wstring(upper);
        d.subtitle = url;
        d.target = url;
        d.raw = from_wstring(text);
        d.actions.push_back({"jira", "在浏览器打开", "Enter"});
        detected_ = std::move(d);
        return;
    }
    std::wstring lower = lower_w(text);
    if (starts_url_scheme(lower) || (is_local_path_w(text))) {
        if (starts_url_scheme(lower)) {
            std::string url = from_wstring(text);
            d.kind = "url";
            d.badge = "U";
            d.title = "打开链接";
            d.subtitle = url;
            d.target = url;
            d.raw = url;
            d.actions.push_back({"url", "在浏览器打开", "Enter"});
            d.actions.push_back({"url-default", "用默认浏览器打开", "Alt+2"});
            detected_ = std::move(d);
            return;
        }
        std::string path = from_wstring(text);
        d.kind = "path";
        d.badge = "P";
        d.title = from_wstring(local_name_w(text));
        if (d.title.empty()) d.title = path;
        d.subtitle = path;
        d.target = path;
        d.raw = path;
        d.actions.push_back({"path-explorer", "在资源管理器打开", "Enter"});
        d.actions.push_back({"path-vscode", "在 VS Code 打开", "Alt+2"});
        d.actions.push_back({"path-terminal", "在终端打开", "Alt+3"});
        detected_ = std::move(d);
        return;
    }
    std::wstring ssh_target = text;
    if (ssh_prefixed) {
        size_t i = 3;
        while (i < ssh_target.size() && iswspace(ssh_target[i])) i++;
        ssh_target = ssh_target.substr(i);
    } else if (ssh_target.rfind(L"ssh-remote+", 0) == 0) {
        ssh_target = ssh_target.substr(11);
    }
    const SshHost* host = nullptr;
    std::wstring ssh_lower = lower_w(ssh_target);
    for (const SshHost& h : ssh_hosts_) {
        if (lower_w(widen(h.alias)) == ssh_lower || lower_w(widen(h.hostname)) == ssh_lower) { host = &h; break; }
    }
    if (host) {
        d.kind = "ssh";
        d.badge = "S";
        d.title = "连接 " + host->alias;
        d.subtitle = host->user.empty() ? host->hostname : host->user + "@" + host->hostname;
        d.raw = from_wstring(ssh_target);
        d.target = host->alias;
        d.actions.push_back({"ssh", "打开 SSH 终端", "Enter"});
        d.actions.push_back({"ssh-vscode", "以 VS Code 远程打开", "Alt+2"});
        detected_ = std::move(d);
        return;
    }
    if (is_ip_host(text) || is_host_name(text)) {
        std::string url = from_wstring(with_url_scheme(text));
        d.kind = "url";
        d.badge = "U";
        d.title = "打开网址";
        d.subtitle = url;
        d.target = url;
        d.raw = from_wstring(text);
        d.actions.push_back({"host", "在浏览器打开", "Enter"});
        d.actions.push_back({"host-ssh", "以 SSH 连接", "Alt+2"});
        detected_ = std::move(d);
        return;
    }
}

std::string App::jira_base() const {
    std::string base = trim(jira_base_raw_);
    if (base.empty()) base = "http://192.170.41.200:8003/browse/";
    if (base.back() != '/') base.push_back('/');
    return base;
}

// ---------------------------------------------------------------- rows

void App::build_tree_all() {
    all_tree_.clear();
    std::vector<int> all(snapshot_.bookmarks.size());
    for (size_t i = 0; i < all.size(); i++) all[i] = (int)i;
    build_tree(all, false, all_tree_);
    folder_options_.clear();
    collect_folder_options(all_tree_, folder_options_);
}

void App::rebuild_all() {
    build_tree_all();
    pool_ = compute_pool();
    bool bookmark_view = nav_ != Nav::Tabs && nav_ != Nav::Vscode && nav_ != Nav::VscodeRemote &&
                         nav_ != Nav::VscodeWorkspace && nav_ != Nav::Winc;
    if (bookmark_view) build_tree(pool_, nav_ != Nav::All, tree_roots_);
    else tree_roots_.clear();
    rebuild_rows();
}

void App::rebuild_rows() {
    rows_.clear();
    recompute_detected();
    const std::string term = to_lower_ascii(trim(query_));
    auto add_bookmark_row = [&](int bi, int depth, std::vector<int> title_m, std::vector<int> path_m) {
        Row r;
        r.kind = Row::Kind::Bookmark;
        r.bookmarkIndex = bi;
        r.depth = depth;
        r.titleMatches = std::move(title_m);
        r.pathMatches = std::move(path_m);
        r.height = 50;
        rows_.push_back(std::move(r));
    };
    if (nav_ == Nav::Tabs) {
        std::string tterm = to_lower_ascii(trim(tabs_query_));
        for (size_t i = 0; i < tabs_.tabs.size(); i++) {
            const TabInfo& t = tabs_.tabs[i];
            if (!tterm.empty()) {
                std::string host = to_lower_ascii(url_host(t.url));
                if (to_lower_ascii(t.title).find(tterm) == std::string::npos &&
                    to_lower_ascii(t.url).find(tterm) == std::string::npos &&
                    host.find(tterm) == std::string::npos)
                    continue;
            }
            Row r;
            r.kind = Row::Kind::Tab;
            r.tabIndex = (int)i;
            r.height = 54;
            rows_.push_back(std::move(r));
        }
    } else if (nav_ == Nav::Vscode || nav_ == Nav::VscodeRemote || nav_ == Nav::VscodeWorkspace || nav_ == Nav::Winc) {
        bool winc = nav_ == Nav::Winc;
        const auto& entries = winc ? winc_entries_ : vscode_entries_;
        for (size_t i = 0; i < entries.size(); i++) {
            const ProjectEntry& e = entries[i];
            if (!winc) {
                if (nav_ == Nav::VscodeRemote && !starts_with(e.kind, "remote")) continue;
                if (nav_ == Nav::VscodeWorkspace && e.kind != "workspace") continue;
            }
            if (!term.empty()) {
                if (to_lower_ascii(e.name).find(term) == std::string::npos &&
                    to_lower_ascii(e.path).find(term) == std::string::npos &&
                    to_lower_ascii(e.remote_host).find(term) == std::string::npos)
                    continue;
            }
            Row r;
            r.kind = Row::Kind::Project;
            r.projectIndex = (int)i;
            r.projectWinc = winc;
            r.height = 52;
            rows_.push_back(std::move(r));
        }
    } else {
        if (detected_) {
            Row r;
            r.kind = Row::Kind::Action;
            r.detected = *detected_;
            r.height = 64;
            rows_.push_back(std::move(r));
        }
        if (!trim(query_).empty()) {
            // Subsequence search over the current pool.
            std::wstring q = lower_w(widen(trim(query_)));
            std::vector<std::wstring> tokens;
            for (const std::string& t : split_ws(narrow(q))) tokens.push_back(widen(t));
            std::vector<SearchHit> hits;
            for (int bi : pool_) {
                const Bookmark& b = snapshot_.bookmarks[bi];
                std::wstring title = widen(b.title), path = widen(b.path), url = normalise_url_w(widen(b.url));
                double total = 0;
                std::vector<int> title_m, path_m;
                bool matched = true;
                for (const std::wstring& token : tokens) {
                    MatchResult tr = match_subsequence(title, token);
                    MatchResult pr = match_subsequence(path, token);
                    MatchResult ur = match_subsequence(url, token);
                    if (!tr.found && !pr.found && !ur.found) { matched = false; break; }
                    double best = std::max({tr.found ? tr.score : 0.0, pr.found ? pr.score * 0.6 : 0.0, ur.found ? ur.score * 0.4 : 0.0});
                    total += best;
                    if (tr.found && title_m.empty()) title_m = tr.indices;
                    if (pr.found && path_m.empty()) path_m = pr.indices;
                }
                if (!matched) continue;
                std::wstring title_lower = lower_w(title);
                if (title_lower == q) total += 12.0;
                if (title_lower.rfind(q, 0) == 0) total += 5.0;
                hits.push_back({bi, total, std::move(title_m), std::move(path_m)});
            }
            std::stable_sort(hits.begin(), hits.end(), [&](const SearchHit& a, const SearchHit& b) {
                if (std::fabs(a.score - b.score) > 1e-9) return a.score > b.score;
                return compare_zh(widen(snapshot_.bookmarks[a.bookmark_index].title),
                                  widen(snapshot_.bookmarks[b.bookmark_index].title)) < 0;
            });
            for (SearchHit& h : hits) add_bookmark_row(h.bookmark_index, 0, std::move(h.title_matches), std::move(h.path_matches));
        } else if (nav_ == Nav::Recent || nav_ == Nav::Starred || nav_ == Nav::Duplicates) {
            for (int bi : pool_) add_bookmark_row(bi, 0, {}, {});
        } else {
            flatten_tree(tree_roots_, rows_);
        }
    }
    // Row offsets & content height.
    row_offsets_.clear();
    float y = 2.0f;
    for (const Row& r : rows_) {
        row_offsets_.push_back(y);
        y += r.height + 2.0f;
    }
    content_height_ = y + 6.0f;
    if (selected_ >= (int)rows_.size()) selected_ = (int)rows_.size() - 1;
    if (selected_ < 0) selected_ = 0;
    ensure_selected_visible();
}

void App::ensure_selected_visible() {
    if (scroll_view_h_ <= 0 || selected_ < 0 || selected_ >= (int)rows_.size() || row_offsets_.size() != rows_.size()) return;
    float top = row_offsets_[selected_];
    float bottom = top + rows_[selected_].height + 2.0f;
    if (top < scroll_y_) scroll_y_ = top;
    if (bottom > scroll_y_ + scroll_view_h_) scroll_y_ = bottom - scroll_view_h_;
    scroll_y_ = std::clamp(scroll_y_, 0.0f, scroll_max_ > 0 ? scroll_max_ : 0.0f);
}

void App::move_selection(int delta) {
    if (rows_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, (int)rows_.size() - 1);
    ensure_selected_visible();
    invalidate();
}

void App::select_nav(Nav nav) {
    nav_ = nav;
    query_.clear();
    sync_edit_text(edit_search_, "");
    selected_ = 0;
    scroll_y_ = 0;
    theme_popup_ = false;
    folder_popup_ = false;
    rebuild_all();
    if (nav == Nav::Tabs) {
        ensure_tabs_loaded();
    } else if (nav == Nav::Vscode || nav == Nav::VscodeRemote || nav == Nav::VscodeWorkspace) {
        if (!vscode_loaded_ && !vscode_fetching_) {
            vscode_fetching_ = true;
            start_projects_worker();
        }
    } else if (nav == Nav::Winc) {
        if (!winc_loaded_ && !winc_fetching_) {
            winc_fetching_ = true;
            start_projects_worker();
        }
    } else {
        reset_expansion();
        rebuild_rows();
    }
    rebuild_rows();
    focus_search(false);
}

// ---------------------------------------------------------------- openness / actions

void App::hide_window() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_HIDE);
    // Release resident pages while the launcher is parked in the background.
    SetProcessWorkingSetSizeEx(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1, 0);
}
void App::maybe_hide() { if (auto_hide_) hide_window(); }

void App::show_toast(const std::string& message) {
    toast_ = message;
    toast_until_ = now_ms() + 3200;
    if (hwnd_) SetTimer(hwnd_, 2, 3200, nullptr);
    invalidate();
}

bool App::autostart_state() const { return autostart_enabled(); }

void App::toggle_autostart() {
    bool next = !autostart_enabled();
    if (set_autostart(next)) show_toast(next ? "已开启开机自动启动" : "已关闭开机自动启动");
    else show_toast("无法修改开机自启动设置");
    invalidate();
}

void App::open_bookmarks_folder() {
    std::string dir = edge_user_data_dir();
    std::string error;
    if (dir.empty() || !open_folder_explorer(dir, &error))
        show_toast(error.empty() ? "未找到 Edge 用户数据目录" : error);
}

bool App::copy_selected() {
    if (selected_ < 0 || selected_ >= (int)rows_.size()) return false;
    const Row& row = rows_[selected_];
    std::string text;
    const char* label = nullptr;
    if (row.kind == Row::Kind::Bookmark) {
        text = snapshot_.bookmarks[row.bookmarkIndex].url;
        label = "链接已复制";
    } else if (row.kind == Row::Kind::Project) {
        text = (row.projectWinc ? winc_entries_ : vscode_entries_)[row.projectIndex].path;
        label = "路径已复制";
    } else if (row.kind == Row::Kind::Tab) {
        if (row.tabIndex >= 0 && row.tabIndex < (int)tabs_.tabs.size()) text = tabs_.tabs[row.tabIndex].url;
        label = "链接已复制";
    } else if (row.kind == Row::Kind::Action) {
        text = row.detected.target.empty() ? row.detected.subtitle : row.detected.target;
        label = "链接已复制";
    }
    if (text.empty()) return false;
    show_toast(set_clipboard_text(text) ? label : "复制失败");
    return true;
}

void App::push_recent(const std::string& url) {
    recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const RecentEntry& e) { return e.url == url; }), recent_.end());
    recent_.insert(recent_.begin(), RecentEntry{url, now_ms()});
    if (recent_.size() > 80) recent_.resize(80);
    save_settings();
}

void App::toggle_star(const Bookmark* b) {
    if (!b) return;
    if (favorites_.count(b->url)) {
        favorites_.erase(b->url);
        show_toast("已取消收藏：" + b->title);
    } else {
        favorites_.insert(b->url);
        show_toast("已收藏：" + b->title);
    }
    save_settings();
    rebuild_all();
    invalidate();
}

void App::run_detected_by_id(const std::string& id) {
    if (!detected_) return;
    std::string error;
    bool ok = true;
    const std::string& raw = detected_->raw;
    const std::string& target = detected_->target;
    if (id == "jira" || id == "url" || id == "host") {
        ok = open_url(target, default_profile(), open_mode_, &error);
    } else if (id == "url-default") {
        ok = open_url(target, default_profile(), "default", &error);
    } else if (id == "path-explorer") {
        ok = open_path(target, "explorer", &error);
    } else if (id == "path-vscode") {
        ok = open_path(target, "vscode", &error);
    } else if (id == "path-terminal") {
        ok = open_path(target, "terminal", &error);
    } else if (id == "ssh") {
        ok = ssh_open(raw, "terminal", &error);
    } else if (id == "ssh-vscode") {
        ok = ssh_open(raw, "vscode", &error);
    } else if (id == "host-ssh") {
        ok = ssh_open(raw, "terminal", &error);
    }
    if (!ok) {
        show_toast(error);
        return;
    }
    maybe_hide();
}

void App::run_action(int index) {
    if (!detected_ || index < 0 || index >= (int)detected_->actions.size()) return;
    std::string id = detected_->actions[index].id;
    run_detected_by_id(id);
}

void App::on_project_action(const ProjectEntry& entry, const std::string& action) {
    if (action == "copy") {
        show_toast(set_clipboard_text(entry.path) ? "路径已复制" : "复制失败");
        return;
    }
    std::string error;
    if (!open_path(entry.path, action, &error)) {
        show_toast(error);
        return;
    }
    maybe_hide();
}

void App::open_row(const Row& row, bool force_default, bool double_click) {
    (void)double_click;
    if (row.kind == Row::Kind::Folder) {
        toggle_folder(row.key);
        return;
    }
    if (row.kind == Row::Kind::Action) {
        run_action(0);
        return;
    }
    if (row.kind == Row::Kind::Bookmark) {
        const Bookmark& b = snapshot_.bookmarks[row.bookmarkIndex];
        std::string error;
        if (!open_url(b.url, b.profile, force_default ? "default" : open_mode_, &error)) {
            show_toast(error);
            return;
        }
        push_recent(b.url);
        rebuild_all();
        maybe_hide();
        invalidate();
        return;
    }
    if (row.kind == Row::Kind::Project) {
        const ProjectEntry& e = (row.projectWinc ? winc_entries_ : vscode_entries_)[row.projectIndex];
        std::string error;
        bool ok = row.projectWinc ? open_winc_project(e.path, &error) : open_vscode_uri(e.uri, e.kind, &error);
        if (!ok) {
            show_toast(error);
            return;
        }
        show_toast("正在打开 " + e.name);
        maybe_hide();
        return;
    }
    if (row.kind == Row::Kind::Tab) {
        if (row.tabIndex < 0 || row.tabIndex >= (int)tabs_.tabs.size()) return;
        const TabInfo& t = tabs_.tabs[row.tabIndex];
        if (t.url.empty()) {
            show_toast("这个标签页没匹配到地址，请打开它一次后刷新");
            return;
        }
        std::string error;
        if (!open_url(t.url, default_profile(), "edge", &error)) {
            show_toast(error);
            return;
        }
        hide_window();
    }
}

void App::on_escape() {
    if (help_popup_) { help_popup_ = false; focus_search(false); return; }
    if (theme_popup_) { theme_popup_ = false; invalidate(); return; }
    if (folder_popup_) { folder_popup_ = false; invalidate(); return; }
    if (!query_.empty()) {
        query_.clear();
        sync_edit_text(edit_search_, "");
        selected_ = 0;
        rebuild_all();
        focus_search(false);
        return;
    }
    if (nav_ != Nav::All) {
        select_nav(Nav::All);
        return;
    }
    hide_window();
}

// ---------------------------------------------------------------- key handling

bool App::handle_global_key(int vk, bool ctrl, bool shift, bool alt, bool from_search) {
    if (dlg_.kind != DialogKind::None) {
        if (vk == VK_ESCAPE) { if (!dlg_.busy) close_dialog(); return true; }
        if (vk == VK_RETURN) { if (!dlg_.busy) submit_dialog(); return true; }
        return false;
    }
    if (help_popup_) {
        if (vk == VK_ESCAPE || (ctrl && vk == VK_OEM_2)) {
            help_popup_ = false;
            focus_search(false);
            invalidate();
        }
        return true;
    }
    if (ctrl && vk == VK_OEM_2) {
        help_popup_ = true;
        theme_popup_ = false;
        folder_popup_ = false;
        if (hwnd_) SetFocus(hwnd_);
        invalidate();
        return true;
    }
    if (theme_popup_ && vk == VK_ESCAPE) { theme_popup_ = false; return true; }
    if (folder_popup_ && vk == VK_ESCAPE) { folder_popup_ = false; return true; }
    if (ctrl && vk == 'K') { focus_search(true); return true; }
    if (alt && !ctrl && vk >= '1' && vk <= '9') {
        // Smart-input cards keep Alt+1..3 for their actions; elsewhere digits
        // open the matching row directly.
        if (vk <= '3' && detected_) { run_action(vk - '1'); return true; }
        int idx = vk - '1';
        if (idx >= 0 && idx < (int)rows_.size()) {
            selected_ = idx;
            ensure_selected_visible();
            Row row = rows_[idx];
            if (row.kind == Row::Kind::Action) run_action(0);
            else open_row(row, shift, false);
            invalidate();
        }
        return true;
    }
    if (ctrl && !alt && vk == 'C') {
        if (copy_selected()) return true;
    }
    if (vk == VK_OEM_2 && !from_search) { focus_search(false); return true; }
    if (ctrl && vk == 'N') { open_add_dialog(""); return true; }
    if (vk == VK_DOWN) { move_selection(1); return true; }
    if (vk == VK_UP) { move_selection(-1); return true; }
    if (vk == VK_RIGHT) { expand_or_down(); return true; }
    if (vk == VK_LEFT) { collapse_or_up(); return true; }
    if (vk == VK_NEXT) { move_selection(8); return true; }
    if (vk == VK_PRIOR) { move_selection(-8); return true; }
    if (vk == VK_RETURN) {
        if (selected_ >= 0 && selected_ < (int)rows_.size()) open_row(rows_[selected_], shift, false);
        return true;
    }
    if (vk == VK_ESCAPE) { on_escape(); return true; }
    if (ctrl && vk == 'D') {
        if (selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Bookmark)
            toggle_star(&snapshot_.bookmarks[rows_[selected_].bookmarkIndex]);
        return true;
    }
    if (ctrl && vk == 'E') {
        if (nav_ == Nav::Tabs || nav_ == Nav::Vscode || nav_ == Nav::VscodeRemote || nav_ == Nav::VscodeWorkspace || nav_ == Nav::Winc)
            return false;
        if (all_expanded()) collapse_all(); else expand_all();
        return true;
    }
    if (ctrl && vk == 'R') { refresh_current(); return true; }
    return false;
}

void App::on_key(int vk, bool ctrl, bool shift, bool alt) {
    handle_global_key(vk, ctrl, shift, alt, false);
    invalidate();
}

void App::on_edit_change(HWND edit) {
    if (suppress_edit_) return;
    wchar_t buf[8192];
    int len = GetWindowTextW(edit, buf, 8192);
    std::string text = narrow(std::wstring(buf, len));
    if (edit == edit_search_) {
        query_ = text;
        selected_ = 0;
        scroll_y_ = 0;
        rebuild_all();
    } else if (edit == edit_tabs_filter_) {
        tabs_query_ = text;
        selected_ = 0;
        scroll_y_ = 0;
        rebuild_rows();
    } else if (edit == edit_theme_jira_) {
        jira_field_ = text;
    } else if (edit == edit_dlg1_) {
        if (dlg_.kind == DialogKind::Add || dlg_.kind == DialogKind::Edit) dlg_.title = text;
        else dlg_.name = text;
    } else if (edit == edit_dlg2_) {
        dlg_.url = text;
    } else if (edit == edit_dlg_new_) {
        dlg_.newFolder = text;
    } else if (edit == edit_tabs_new_) {
        tabs_new_folder_ = text;
    }
    invalidate();
}

void App::on_edit_focus(HWND edit) {
    (void)edit;
    invalidate();
}

// ---------------------------------------------------------------- settings / timer / jobs

void App::on_settings_changed() {
    refresh_theme();
    invalidate();
}

void App::on_hotkey_summon() {
    query_.clear();
    sync_edit_text(edit_search_, "");
    selected_ = 0;
    scroll_y_ = 0;
    theme_popup_ = false;
    folder_popup_ = false;
    rebuild_all();
    focus_search(false);
    invalidate();
}

void App::on_activate() {
    if (nav_ == Nav::Tabs && tabs_loaded_ && now_ms() - tabs_last_scan_ > 20000) tabs_refresh(false);
    if (!vscode_loaded_ && !vscode_fetching_) { vscode_fetching_ = true; start_projects_worker(); }
    invalidate();
}

void App::on_visibility(bool visible) {
    (void)visible;
    invalidate();
}

void App::on_timer(UINT_PTR id) {
    if (id == 1) {
        if (!IsWindowVisible(hwnd_)) return;
        uint64_t rev = current_bookmarks_revision();
        if (rev != snapshot_.revision) {
            snapshot_ = scan_bookmarks(false);
            rebuild_all();
            invalidate();
        }
    } else if (id == 2) {
        KillTimer(hwnd_, 2);
        toast_.clear();
        invalidate();
    } else if (id == 3) {
        KillTimer(hwnd_, 3);
        if (nav_ == Nav::Tabs && !tabs_loading_ && tabs_loaded_ && !tabs_.ok && tabs_.reason != "no-edge-window")
            tabs_refresh(true);
    }
}

void App::start_projects_worker(bool force) {
    (void)force;
    HWND hwnd = hwnd_;
    vscode_fetching_ = true;
    winc_fetching_ = true;
    std::thread([hwnd]() {
        ProjectsMsg* msg = new ProjectsMsg();
        msg->vscode = scan_vscode();
        msg->winc = scan_winc();
        post_worker(hwnd, WM_APP_PROJECTS_READY, msg);
    }).detach();
}

void App::start_tabs_worker(bool force) {
    (void)force;
    HWND hwnd = hwnd_;
    tabs_loading_ = true;
    std::thread([hwnd]() {
        TabsMsg* msg = new TabsMsg();
        msg->edge_up = is_edge_running();
        if (msg->edge_up) msg->result = read_edge_tabs();
        else {
            msg->result.ok = false;
            msg->result.reason = "no-edge-window";
        }
        post_worker(hwnd, WM_APP_TABS_READY, msg);
    }).detach();
}

void App::ensure_tabs_loaded() {
    if (tabs_loading_) return;
    if (!tabs_loaded_ || now_ms() - tabs_last_scan_ > 20000) tabs_refresh(true);
}

void App::tabs_refresh(bool force) {
    if (tabs_loading_) return;
    if (!force && now_ms() - tabs_last_scan_ < 20000) return;
    tabs_last_scan_ = now_ms();
    start_tabs_worker(force);
}

void App::refresh_current() {
    snapshot_ = scan_bookmarks(true);
    if (nav_ == Nav::Vscode || nav_ == Nav::VscodeRemote || nav_ == Nav::VscodeWorkspace || nav_ == Nav::Winc)
        start_projects_worker();
    if (nav_ == Nav::Tabs) tabs_refresh(true);
    rebuild_all();
    invalidate();
}

void App::on_projects_ready(ProjectSnapshot* vscode, ProjectSnapshot* winc) {
    vscode_fetching_ = false;
    winc_fetching_ = false;
    if (vscode) {
        vscode_entries_ = std::move(vscode->entries);
        vscode_installed_ = vscode->installed;
        vscode_loaded_ = true;
    }
    if (winc) {
        winc_entries_ = std::move(winc->entries);
        winc_installed_ = winc->installed;
        winc_loaded_ = true;
    }
    rebuild_rows();
    invalidate();
    // Second phase: dirty counts via `git status` per project.
    HWND hwnd = hwnd_;
    auto vcopy = std::make_shared<std::vector<ProjectEntry>>(vscode_entries_);
    auto wcopy = std::make_shared<std::vector<ProjectEntry>>(winc_entries_);
    std::thread([hwnd, vcopy, wcopy]() {
        fill_git_dirty(*vcopy);
        fill_git_dirty(*wcopy);
        DirtyMsg* msg = new DirtyMsg();
        msg->vscode = *vcopy;
        msg->winc = *wcopy;
        post_worker(hwnd, WM_APP_DIRTY_READY, msg);
    }).detach();
}

void App::on_dirty_ready(std::vector<ProjectEntry>* vscode, std::vector<ProjectEntry>* winc) {
    if (vscode) {
        std::map<std::string, uint32_t> dirty;
        for (const ProjectEntry& e : *vscode) dirty[e.uri] = e.git_dirty;
        for (ProjectEntry& e : vscode_entries_) if (dirty.count(e.uri)) e.git_dirty = dirty[e.uri];
    }
    if (winc) {
        std::map<std::string, uint32_t> dirty;
        for (const ProjectEntry& e : *winc) dirty[e.uri] = e.git_dirty;
        for (ProjectEntry& e : winc_entries_) if (dirty.count(e.uri)) e.git_dirty = dirty[e.uri];
    }
    if (nav_ == Nav::Vscode || nav_ == Nav::VscodeRemote || nav_ == Nav::VscodeWorkspace || nav_ == Nav::Winc)
        rebuild_rows();
    invalidate();
}

void App::on_tabs_ready(EdgeTabsResult* result, bool edge_up) {
    tabs_ = *result;
    edge_up_ = edge_up;
    tabs_loading_ = false;
    tabs_loaded_ = true;
    if (edge_up_ && !tabs_.ok && tabs_.reason != "no-edge-window")
        SetTimer(hwnd_, 3, 1200, nullptr);
    if (nav_ == Nav::Tabs) rebuild_rows();
    invalidate();
}

void App::on_tabs_saved(SaveMsg* msg) {
    tabs_adding_ = false;
    if (msg) {
        show_toast(msg->message);
        if (msg->reset_create) {
            tabs_new_folder_.clear();
            sync_edit_text(edit_tabs_new_, "");
            tabs_create_mode_ = false;
        }
        if (msg->verified) {
            snapshot_ = scan_bookmarks(true);
            rebuild_all();
        }
        delete msg;
    }
    invalidate();
}

// ---------------------------------------------------------------- dialogs

std::vector<std::string> App::parts_of(const std::string& label) const {
    for (const FolderOption& o : folder_options_) if (o.label == label) return o.parts;
    return {"收藏夹栏"};
}

void App::open_add_dialog(const std::string& folder_label) {
    dlg_ = DialogState{};
    dlg_.kind = DialogKind::Add;
    std::string label = folder_label.empty() ? preferred_folder() : folder_label;
    bool found = false;
    for (const FolderOption& o : folder_options_) if (o.label == label) found = true;
    dlg_.folder = found ? label : preferred_folder();
    sync_edit_text(edit_dlg1_, dlg_.title);
    sync_edit_text(edit_dlg2_, dlg_.url);
    sync_edit_text(edit_dlg_new_, dlg_.newFolder);
    theme_popup_ = false;
    folder_popup_ = false;
    SetFocus(edit_dlg1_);
    invalidate();
}

void App::open_edit_dialog(const Bookmark& b) {
    dlg_ = DialogState{};
    dlg_.kind = DialogKind::Edit;
    dlg_.bookmarkId = b.id;
    dlg_.bookmarkProfile = b.profile;
    dlg_.title = b.title;
    dlg_.url = b.url;
    dlg_.folder = b.path;
    sync_edit_text(edit_dlg1_, dlg_.title);
    sync_edit_text(edit_dlg2_, dlg_.url);
    folder_popup_ = false;
    SetFocus(edit_dlg1_);
    invalidate();
}

void App::open_move_dialog(const Bookmark& b) {
    dlg_ = DialogState{};
    dlg_.kind = DialogKind::Move;
    dlg_.bookmarkId = b.id;
    dlg_.bookmarkProfile = b.profile;
    dlg_.title = b.title;
    dlg_.url = b.url;
    dlg_.folder = b.path.empty() ? preferred_folder() : b.path;
    sync_edit_text(edit_dlg2_, b.url);
    folder_popup_ = false;
    invalidate();
}

void App::open_delete_dialog(const Bookmark& b) {
    dlg_ = DialogState{};
    dlg_.kind = DialogKind::Delete;
    dlg_.bookmarkId = b.id;
    dlg_.bookmarkProfile = b.profile;
    dlg_.title = b.title;
    dlg_.url = b.url;
    folder_popup_ = false;
    invalidate();
}

void App::open_folder_dialog(const std::string& key, const std::vector<std::string>& parts, DialogKind kind, const std::string& name) {
    (void)parts;
    dlg_ = DialogState{};
    dlg_.kind = kind;
    dlg_.folderKey = key;
    dlg_.folder = key;
    dlg_.title = name;
    sync_edit_text(edit_dlg1_, "");
    sync_edit_text(edit_theme_jira_, "");
    folder_popup_ = false;
    SetFocus(edit_dlg1_);
    invalidate();
}

void App::close_dialog() {
    if (dlg_.busy) return;
    dlg_ = DialogState{};
    folder_popup_ = false;
    focus_search(false);
    invalidate();
}

void App::apply_mutation(const MutateResult& result) {
    if (!result.ok) {
        dlg_.error = result.message;
        dlg_.busy = false;
        invalidate();
        return;
    }
    dlg_.busy = false;
    show_toast(result.message);
    dlg_ = DialogState{};
    snapshot_ = scan_bookmarks(true);
    rebuild_all();
    focus_search(false);
    invalidate();
}

void App::select_folder_option(const std::string& label) {
    if (dlg_.kind == DialogKind::Add || dlg_.kind == DialogKind::Move) dlg_.folder = label;
    else tabs_target_ = label;
    folder_popup_ = false;
    invalidate();
}

void App::submit_dialog() {
    if (dlg_.busy) return;
    dlg_.error.clear();
    std::string profile = default_profile();
    auto str_fail = [&](const std::string& msg) { dlg_.error = msg; dlg_.busy = false; invalidate(); };
    switch (dlg_.kind) {
        case DialogKind::Add: {
            std::string title = trim(dlg_.title);
            std::string url = trim(dlg_.url);
            if (title.empty()) { str_fail("标题不能为空"); return; }
            if (!istarts_with(url, "http://") && !istarts_with(url, "https://")) { str_fail("只支持 http / https 链接"); return; }
            std::vector<std::string> parts = parts_of(dlg_.folder);
            std::string new_folder = trim(dlg_.newFolder);
            if (!new_folder.empty()) {
                MutateResult created = create_folder(profile, parts, new_folder);
                if (!created.ok) { str_fail(created.message); return; }
                parts.push_back(new_folder);
            }
            MutateResult added = add_bookmark_crud(profile, parts, url, title);
            apply_mutation(added);
            return;
        }
        case DialogKind::Edit: {
            std::string title = trim(dlg_.title);
            std::string url = trim(dlg_.url);
            if (title.empty()) { str_fail("标题不能为空"); return; }
            if (!istarts_with(url, "http://") && !istarts_with(url, "https://")) { str_fail("只支持 http / https 链接"); return; }
            const Bookmark* b = nullptr;
            for (const Bookmark& cand : snapshot_.bookmarks) if (cand.id == dlg_.bookmarkId && cand.profile == dlg_.bookmarkProfile) { b = &cand; break; }
            const std::string* title_arg = (!b || b->title != title) ? &title : nullptr;
            const std::string* url_arg = (!b || b->url != url) ? &url : nullptr;
            MutateResult updated = update_bookmark(dlg_.bookmarkProfile, dlg_.bookmarkId, title_arg, url_arg);
            apply_mutation(updated);
            return;
        }
        case DialogKind::Move: {
            std::vector<std::string> parts = parts_of(dlg_.folder);
            MutateResult moved = move_bookmark(dlg_.bookmarkProfile, dlg_.bookmarkId, parts);
            apply_mutation(moved);
            return;
        }
        case DialogKind::Delete: {
            bool was_favorite = favorites_.count(dlg_.url) > 0;
            MutateResult removed = delete_bookmark(dlg_.bookmarkProfile, dlg_.bookmarkId);
            if (removed.ok && was_favorite) {
                favorites_.erase(dlg_.url);
                save_settings();
            }
            apply_mutation(removed);
            return;
        }
        case DialogKind::FolderCreate: {
            std::string name = trim(dlg_.name);
            if (name.empty()) { str_fail("文件夹名称不能为空"); return; }
            if (name.find('/') != std::string::npos) { str_fail("文件夹名称不能包含 /"); return; }
            std::vector<std::string> parts = parts_of(dlg_.folderKey);
            MutateResult created = create_folder(profile, parts, name);
            apply_mutation(created);
            return;
        }
        case DialogKind::FolderRename: {
            std::string name = trim(dlg_.name);
            if (name.empty()) { str_fail("文件夹名称不能为空"); return; }
            if (name.find('/') != std::string::npos) { str_fail("文件夹名称不能包含 /"); return; }
            MutateResult renamed = rename_folder(profile, parts_of(dlg_.folderKey), name);
            apply_mutation(renamed);
            return;
        }
        case DialogKind::FolderDelete: {
            if (trim(dlg_.name) != dlg_.title) { str_fail("请输入文件夹名称「" + dlg_.title + "」以确认删除"); return; }
            MutateResult removed = delete_folder(profile, parts_of(dlg_.folderKey));
            apply_mutation(removed);
            return;
        }
        default:
            return;
    }
}

// ---------------------------------------------------------------- tabs actions

void App::tabs_open_selected() {
    if (selected_ < 0 || selected_ >= (int)rows_.size() || rows_[selected_].kind != Row::Kind::Tab) return;
    open_row(rows_[selected_], false, false);
}

void App::tabs_copy_selected() {
    if (selected_ < 0 || selected_ >= (int)rows_.size() || rows_[selected_].kind != Row::Kind::Tab) return;
    const TabInfo& t = tabs_.tabs[rows_[selected_].tabIndex];
    if (t.url.empty()) { show_toast("这个标签页没匹配到地址，请打开它一次后刷新"); return; }
    show_toast(set_clipboard_text(t.url) ? "链接已复制" : "复制失败");
}

void App::tabs_toggle_create_mode() {
    tabs_create_mode_ = !tabs_create_mode_;
    if (!tabs_create_mode_) {
        tabs_new_folder_.clear();
        sync_edit_text(edit_tabs_new_, "");
    }
    invalidate();
}

void App::tabs_save_selected() {
    if (tabs_adding_) return;
    if (selected_ < 0 || selected_ >= (int)rows_.size() || rows_[selected_].kind != Row::Kind::Tab) return;
    const std::string url = tabs_.tabs[rows_[selected_].tabIndex].url;
    const std::string title = tabs_.tabs[rows_[selected_].tabIndex].title;
    if (url.empty()) return;
    std::vector<std::string> parts = parts_of(tabs_target_);
    bool create_mode = tabs_create_mode_;
    std::string new_folder = trim(tabs_new_folder_);
    std::string profile = default_profile();
    if (create_mode && new_folder.empty()) {
        show_toast("请填写新文件夹名称");
        return;
    }
    tabs_adding_ = true;
    invalidate();
    HWND hwnd = hwnd_;
    std::thread([hwnd, parts, profile, url, title, create_mode, new_folder]() mutable {
        SaveMsg* msg = new SaveMsg();
        bool reset_create = false;
        if (create_mode) {
            MutateResult folder = create_folder(profile, parts, new_folder);
            if (!folder.ok) {
                msg->message = folder.message;
                post_worker(hwnd, WM_APP_TABS_SAVED, msg);
                return;
            }
            parts.push_back(new_folder);
            reset_create = true;
        }
        std::string display_title = trim(title).empty() ? url : trim(title);
        MutateResult result = add_bookmark_crud(profile, parts, url, display_title);
        msg->message = result.message;
        msg->verified = result.verified;
        msg->reset_create = reset_create;
        post_worker(hwnd, WM_APP_TABS_SAVED, msg);
    }).detach();
}

// ---------------------------------------------------------------- input

const Hit* App::hit_at(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (it->rc.contains(x, y)) return &*it;
    }
    return nullptr;
}

void App::on_mouse_move(float x, float y) {
    mouse_x_ = x;
    mouse_y_ = y;
    mouse_inside_ = true;
    if (dragging_scroll_ && scroll_thumb_valid_ && content_height_ > 0) {
        float view_h = list_bottom_ - list_top_;
        float track_h = view_h;
        float thumb_h = scroll_thumb_.h();
        float range = std::max(1.0f, track_h - thumb_h);
        float top = std::clamp(y - drag_offset_, list_top_, list_top_ + range);
        float ratio = (top - list_top_) / range;
        scroll_y_ = ratio * scroll_max_;
        invalidate();
    }
    invalidate();
}

void App::on_leave() {
    mouse_inside_ = false;
    mouse_x_ = mouse_y_ = -1;
    invalidate();
}

void App::on_mouse_up() {
    if (dragging_scroll_) {
        dragging_scroll_ = false;
        invalidate();
    }
}

void App::on_wheel(int delta) {
    if (folder_popup_) {
        folder_popup_scroll_ = std::clamp(folder_popup_scroll_ - delta / 120.0f * 36.0f, 0.0f, folder_popup_max_scroll_);
        invalidate();
        return;
    }
    scroll_y_ = std::clamp(scroll_y_ - delta / 120.0f * 54.0f, 0.0f, scroll_max_);
    invalidate();
}

void App::on_click(float x, float y, bool doubleClick) {
    mouse_x_ = x;
    mouse_y_ = y;
    const Hit* hit = hit_at(x, y);
    if (!hit) {
        if (theme_popup_) { theme_popup_ = false; invalidate(); return; }
        if (folder_popup_) { folder_popup_ = false; invalidate(); return; }
        return;
    }
    Hit copy = *hit;
    handle_hit(copy, doubleClick);
}

void App::handle_hit(const Hit& hit, bool double_click) {
    switch (hit.kind) {
        case Hit::Kind::Nav:
            select_nav((Nav)hit.index);
            return;
        case Hit::Kind::OpenFolder:
            open_bookmarks_folder();
            return;
        case Hit::Kind::HelpBtn:
            help_popup_ = !help_popup_;
            theme_popup_ = false;
            folder_popup_ = false;
            if (help_popup_) { if (hwnd_) SetFocus(hwnd_); }
            else focus_search(false);
            invalidate();
            return;
        case Hit::Kind::HelpBackdrop:
            help_popup_ = false;
            focus_search(false);
            invalidate();
            return;
        case Hit::Kind::AutoStartBtn:
            toggle_autostart();
            invalidate();
            return;
        case Hit::Kind::SearchClear:
            query_.clear();
            sync_edit_text(edit_search_, "");
            selected_ = 0;
            rebuild_all();
            focus_search(false);
            return;
        case Hit::Kind::ModeEdge:
        case Hit::Kind::ModeDefault:
            open_mode_ = hit.kind == Hit::Kind::ModeEdge ? "edge" : "default";
            save_settings();
            focus_search(false);
            return;
        case Hit::Kind::ExpandAllBtn:
            if (all_expanded()) collapse_all(); else expand_all();
            return;
        case Hit::Kind::NewBookmarkBtn:
            open_add_dialog("");
            return;
        case Hit::Kind::ExportBtn: {
            std::string error;
            std::string path = export_bookmarks_html(&error);
            show_toast(path.empty() ? error : "已导出书签：" + path);
            return;
        }
        case Hit::Kind::RefreshBtn:
            refresh_current();
            return;
        case Hit::Kind::Row: {
            if (hit.index < 0 || hit.index >= (int)rows_.size()) return;
            const Row& row = rows_[hit.index];
            selected_ = hit.index;
            ensure_selected_visible();
            if (row.kind == Row::Kind::Tab || row.kind == Row::Kind::Action) {
                if (double_click && row.kind == Row::Kind::Tab) open_row(row, false, true);
            } else {
                open_row(row, false, false);
            }
            invalidate();
            return;
        }
        case Hit::Kind::StarBtn:
        case Hit::Kind::EditBtn:
        case Hit::Kind::MoveBtn:
        case Hit::Kind::DeleteBtn: {
            if (hit.index < 0 || hit.index >= (int)rows_.size()) return;
            const Row& row = rows_[hit.index];
            if (row.kind != Row::Kind::Bookmark) return;
            const Bookmark& b = snapshot_.bookmarks[row.bookmarkIndex];
            selected_ = hit.index;
            if (hit.kind == Hit::Kind::StarBtn) toggle_star(&b);
            else if (hit.kind == Hit::Kind::EditBtn) open_edit_dialog(b);
            else if (hit.kind == Hit::Kind::MoveBtn) open_move_dialog(b);
            else open_delete_dialog(b);
            return;
        }
        case Hit::Kind::FolderAddBookmark:
        case Hit::Kind::NewSubfolderBtn:
        case Hit::Kind::RenameFolderBtn:
        case Hit::Kind::DeleteFolderBtn: {
            if (hit.index < 0 || hit.index >= (int)rows_.size()) return;
            const Row& row = rows_[hit.index];
            if (row.kind != Row::Kind::Folder) return;
            selected_ = hit.index;
            std::string label = join(row.parts, " / ");
            if (hit.kind == Hit::Kind::FolderAddBookmark) open_add_dialog(label);
            else if (hit.kind == Hit::Kind::NewSubfolderBtn) open_folder_dialog(label, row.parts, DialogKind::FolderCreate, row.name);
            else if (hit.kind == Hit::Kind::RenameFolderBtn) open_folder_dialog(label, row.parts, DialogKind::FolderRename, row.name);
            else open_folder_dialog(label, row.parts, DialogKind::FolderDelete, row.name);
            return;
        }
        case Hit::Kind::RowAction: {
            if (hit.index < 0 || hit.index >= (int)rows_.size()) return;
            const Row& row = rows_[hit.index];
            if (row.kind != Row::Kind::Project) return;
            const ProjectEntry& e = (row.projectWinc ? winc_entries_ : vscode_entries_)[row.projectIndex];
            on_project_action(e, hit.sub == 0 ? "terminal" : hit.sub == 1 ? "explorer" : "copy");
            return;
        }
        case Hit::Kind::ActionPrimary:
            run_action(0);
            return;
        case Hit::Kind::ActionAlt:
            run_action(hit.index);
            return;
        case Hit::Kind::TitleDrag:
            if (double_click) {
                ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
            } else {
                ReleaseCapture();
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return;
        case Hit::Kind::WinMin: ShowWindow(hwnd_, SW_MINIMIZE); return;
        case Hit::Kind::WinMax: ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE); return;
        case Hit::Kind::WinClose: PostMessageW(hwnd_, WM_CLOSE, 0, 0); return;
        case Hit::Kind::ThemeBtn:
            theme_popup_ = !theme_popup_;
            folder_popup_ = false;
            help_popup_ = false;
            if (theme_popup_) {
                jira_field_ = jira_base_raw_.empty() ? "http://192.170.41.200:8003/browse/" : jira_base_raw_;
                sync_edit_text(edit_theme_jira_, jira_field_);
            }
            invalidate();
            return;
        case Hit::Kind::ThemeBackdrop:
            theme_popup_ = false;
            invalidate();
            return;
        case Hit::Kind::PaletteBtn:
            if (hit.index >= 0 && hit.index < kAccentCount) accent_ = kAccentIds[hit.index];
            save_settings();
            refresh_theme();
            return;
        case Hit::Kind::ModeBtn:
            mode_ = hit.index == 0 ? "light" : hit.index == 1 ? "dark" : "system";
            save_settings();
            refresh_theme();
            return;
        case Hit::Kind::AutoHideBtn:
            auto_hide_ = !auto_hide_;
            save_settings();
            invalidate();
            return;
        case Hit::Kind::TabsRefresh:
            tabs_refresh(true);
            invalidate();
            return;
        case Hit::Kind::TabsFilterClear:
            tabs_query_.clear();
            sync_edit_text(edit_tabs_filter_, "");
            selected_ = 0;
            rebuild_rows();
            invalidate();
            return;
        case Hit::Kind::TabAction: {
            if (hit.index < 0 || hit.index >= (int)rows_.size()) return;
            selected_ = hit.index;
            if (hit.sub == 0) tabs_open_selected();
            else if (hit.sub == 1) tabs_copy_selected();
            else tabs_save_selected();
            invalidate();
            return;
        }
        case Hit::Kind::TabFolderSelect:
            folder_popup_ = true;
            folder_popup_scroll_ = 0;
            tabs_create_mode_ = tabs_create_mode_;
            invalidate();
            return;
        case Hit::Kind::TabCreateFolderToggle:
            tabs_toggle_create_mode();
            return;
        case Hit::Kind::TabSaveBtn:
            tabs_save_selected();
            return;
        case Hit::Kind::TabOpenBtn:
            tabs_open_selected();
            return;
        case Hit::Kind::PopupBackdrop:
            folder_popup_ = false;
            invalidate();
            return;
        case Hit::Kind::PopupOption:
            if (hit.index >= 0 && hit.index < (int)folder_options_.size())
                select_folder_option(folder_options_[hit.index].label);
            return;
        case Hit::Kind::DialogBackdrop:
            if (!dlg_.busy) close_dialog();
            return;
        case Hit::Kind::DialogFolderSelect:
            folder_popup_ = !folder_popup_;
            folder_popup_scroll_ = 0;
            invalidate();
            return;
        case Hit::Kind::DialogCancel:
            if (!dlg_.busy) close_dialog();
            return;
        case Hit::Kind::DialogPrimary:
            submit_dialog();
            return;
        case Hit::Kind::DialogFocusField:
            if (hit.sub == 1 && edit_dlg1_) SetFocus(edit_dlg1_);
            else if (hit.sub == 2 && edit_dlg2_) SetFocus(edit_dlg2_);
            else if (hit.sub == 3 && edit_dlg_new_) SetFocus(edit_dlg_new_);
            invalidate();
            return;
        case Hit::Kind::DialogFolderOption:
            return;
        case Hit::Kind::ScrollThumb:
            dragging_scroll_ = true;
            drag_offset_ = mouse_y_ - scroll_thumb_.t;
            return;
        case Hit::Kind::ScrollTrack: {
            float view_h = list_bottom_ - list_top_;
            if (mouse_y_ < scroll_thumb_.t) scroll_y_ = std::max(0.0f, scroll_y_ - view_h);
            else scroll_y_ = std::min(scroll_max_, scroll_y_ + view_h);
            invalidate();
            return;
        }
        default:
            return;
    }
}
