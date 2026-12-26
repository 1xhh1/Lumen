// All painting for the native UI: layout, rows, dialogs, popups, native edit
// placement. Hit regions are appended in draw order; the last one under the
// cursor wins, so later controls naturally sit on top of backgrounds.
//
// Visual language follows Pulse (jimmgreen/pulse): a title strip over a shared
// sheet, a sidebar directly on the sheet, rounded pane cards with a header and
// hairline divider, accent-gradient list selection with a left indicator bar,
// and a compact toolbar / status bar.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cwctype>

#include "app.h"
#include "util.h"

namespace {

constexpr float kTitleH = 48.0f;
constexpr float kSidebarW = 224.0f;
constexpr float kStatusH = 24.0f;

const char* kVscodePath =
    "M23.15 2.587 18.21.21a1.494 1.494 0 0 0-1.705.29l-9.46 8.63-4.12-3.128a.999.999 0 0 0-1.276.057L.327 "
    "7.261a1 1 0 0 0 .007 1.474L3.86 12 .334 15.26a1 1 0 0 0-.007 1.475l1.323 1.204a.999.999 0 0 0 "
    "1.277.056l4.12-3.13 9.46 8.63c.4.365 1.004.457 1.5.297l5.037-2.407A1.5 1.5 0 0 0 23.5 20.168V3.83a1.5 "
    "1.5 0 0 0-.35-.945zM18 17.972 11.32 12 18 6.028v11.944z";

const char* kWincW =
    "M 178 448 C 174 425, 193 405, 219 400 C 253 391, 288 402, 301 429 C 316 464, 339 533, 357 579 L 424 447 "
    "C 440 413, 468 398, 504 397 C 547 395, 579 412, 595 445 C 612 481, 636 541, 655 586 L 710 467 C 722 440, "
    "739 430, 759 433 C 790 435, 817 450, 825 474 C 830 487, 823 503, 817 517 L 754 658 C 737 700, 706 729, "
    "664 730 C 618 733, 584 711, 565 671 C 546 628, 529 567, 513 523 L 455 654 C 435 703, 405 729, 364 730 C "
    "318 733, 286 714, 267 679 C 246 640, 209 536, 182 464 C 179 457, 178 452, 178 448 Z";
const char* kWincMid =
    "M 357 579 L 424 447 C 429 437, 435 430, 442 427 C 461 423, 479 442, 491 467 C 500 486, 507 506, 513 523 L "
    "450 663 C 437 669, 422 667, 409 662 C 386 653, 371 618, 357 579 Z";
const char* kWincRight =
    "M 655 586 L 710 467 C 722 440, 739 430, 759 433 C 790 435, 817 450, 825 474 C 830 487, 823 503, 817 517 L "
    "754 658 C 751 664, 744 667, 736 668 C 714 672, 696 661, 682 645 C 671 632, 662 608, 655 586 Z";

std::wstring ws(const std::string& s) { return widen(s); }

bool is_vscode_nav(Nav nav) {
    return nav == Nav::Vscode || nav == Nav::VscodeRemote || nav == Nav::VscodeWorkspace;
}
bool is_project_nav(Nav nav) { return is_vscode_nav(nav) || nav == Nav::Winc; }
bool is_bookmark_nav(Nav nav) { return !is_project_nav(nav) && nav != Nav::Tabs; }
bool is_tree_nav(Nav nav) {
    return nav == Nav::All || nav == Nav::BookmarkBar || nav == Nav::Other || nav == Nav::Synced ||
           nav == Nav::WorkspacesV2;
}

std::wstring pane_title(Nav nav, bool searching) {
    if (searching) return L"搜索结果";
    switch (nav) {
        case Nav::All: return L"全部书签";
        case Nav::BookmarkBar: return L"收藏夹栏";
        case Nav::Other: return L"其他收藏夹";
        case Nav::Synced: return L"移动设备书签";
        case Nav::WorkspacesV2: return L"工作区";
        case Nav::Starred: return L"我的收藏";
        case Nav::Recent: return L"最近打开";
        case Nav::Duplicates: return L"重复链接";
        case Nav::Tabs: return L"打开的页面";
        case Nav::Vscode: return L"全部项目";
        case Nav::VscodeRemote: return L"远程会话";
        case Nav::VscodeWorkspace: return L"工作区文件";
        case Nav::Winc: return L"最近项目";
    }
    return L"全部书签";
}

void soft_shadow(Ui& ui, const Rect& r, float radius, bool dark, float strength = 1.0f) {
    ui.fill_rect(Rect{r.l - 4, r.t + 6, r.r + 4, r.b + 12}, D2D1::ColorF(0, 0, 0, (dark ? 0.22f : 0.08f) * strength), radius + 4);
    ui.fill_rect(Rect{r.l - 1, r.t + 2, r.r + 1, r.b + 5}, D2D1::ColorF(0, 0, 0, (dark ? 0.18f : 0.05f) * strength), radius + 1);
}

} // namespace

void App::p_vscode_logo(const Rect& box) {
    ui_.draw_path_geometry(kVscodePath, 24.0f, box, D2D1::ColorF(0x00 / 255.0f, 0x7A / 255.0f, 0xCC / 255.0f, 1.0f), D2D1::ColorF(0, 0), 0);
}
void App::p_winc_logo(const Rect& box) {
    ui_.fill_rect(box, D2D1::ColorF(0x1a / 255.0f, 0x1b / 255.0f, 0x20 / 255.0f, 1.0f), box.w() * 222.0f / 1024.0f);
    ui_.draw_path_geometry(kWincW, 1024.0f, box, D2D1::ColorF(0.96f, 0.96f, 0.97f, 1), D2D1::ColorF(0, 0), 0);
    ui_.draw_path_geometry(kWincMid, 1024.0f, box, D2D1::ColorF(0.78f, 0.79f, 0.82f, 1), D2D1::ColorF(0, 0), 0);
    ui_.draw_path_geometry(kWincRight, 1024.0f, box, D2D1::ColorF(0x3a / 255.0f, 0x66 / 255.0f, 0xf5 / 255.0f, 1), D2D1::ColorF(0, 0), 0);
}

void App::paint() { p_paint(); }

// ---------------------------------------------------------------- title bar

void App::p_titlebar() {
    const Theme& t = theme_;
    float W = win_w_;
    bool interactive = dlg_.kind == DialogKind::None;
    ui_.fill_rect({0, 0, W, kTitleH}, t.surface_title);

    // Caption buttons (46 x 48, Pulse's Fluent token).
    float right = W;
    win_close_rect_ = Rect::xywh(right - 46, 0, 46, kTitleH);
    right -= 46;
    win_max_rect_ = Rect::xywh(right - 46, 0, 46, kTitleH);
    right -= 46;
    win_min_rect_ = Rect::xywh(right - 46, 0, 46, kTitleH);
    right -= 46;
    theme_btn_rect_ = Rect::xywh(right - 38, (kTitleH - 32) / 2, 32, 32);
    help_btn_rect_ = Rect::xywh(theme_btn_rect_.l - 34, (kTitleH - 32) / 2, 32, 32);

    // Brand mark: glossy accent tile with the luminous L and a small sparkle.
    Rect mark = Rect::xywh(12, (kTitleH - 24) / 2, 24, 24);
    ui_.fill_rect_hgradient(mark, mix_color(t.accent, D2D1::ColorF(1, 1, 1, 1), 0.22), t.accent_pressed, 7);
    ui_.stroke_rect(Rect{mark.l + 0.5f, mark.t + 0.5f, mark.r - 0.5f, mark.b - 0.5f}, D2D1::ColorF(1, 1, 1, 0.22f), 1.0f, 6.5f);
    ui_.draw_line(mark.l + 8.5f, mark.t + 6.5f, mark.l + 8.5f, mark.b - 7.5f, D2D1::ColorF(1, 1, 1, 1), 3.0f);
    ui_.draw_line(mark.l + 8.5f, mark.b - 7.5f, mark.r - 7.0f, mark.b - 7.5f, D2D1::ColorF(1, 1, 1, 1), 3.0f);
    ui_.fill_circle(mark.r - 6.2f, mark.t + 6.2f, 1.7f, D2D1::ColorF(1.0f, 0.82f, 0.38f, 1.0f));
    ui_.draw_text(Rect{44, 0, 120, kTitleH}, L"Lumen", 14, t.text, FontWeight::SemiBold, TextAlign::Left, false);
    float name_w = ui_.measure_text(L"Lumen", 14, FontWeight::SemiBold);
    ui_.draw_text(Rect{44 + name_w + 8, 1, 200, kTitleH}, L"流明启动器", 10.5f, t.text_secondary, FontWeight::Regular,
                  TextAlign::Left, false);

    // Drag region behind everything except the buttons.
    title_drag_rect_ = Rect{0, 0, help_btn_rect_.l - 6, kTitleH};
    if (interactive && dlg_.kind == DialogKind::None) hits_.push_back({Hit::Kind::TitleDrag, -1, 0, title_drag_rect_});

    // Shortcut help button.
    bool help_hover = dlg_.kind == DialogKind::None && help_btn_rect_.contains(mouse_x_, mouse_y_);
    if (help_popup_) {
        ui_.fill_rect(help_btn_rect_, t.fill_selected, 4);
        ui_.stroke_rect(help_btn_rect_, with_alpha(t.accent, 0.55), 1.0f, 4);
    } else if (help_hover) {
        ui_.fill_rect(help_btn_rect_, t.fill_hover, 4);
    }
    ui_.draw_icon("circle-help", Rect{help_btn_rect_.l + 8, help_btn_rect_.t + 8, help_btn_rect_.l + 24, help_btn_rect_.t + 24},
                  help_popup_ ? t.accent_ink : t.text_secondary, 0.95f);
    if (dlg_.kind == DialogKind::None) hits_.push_back({Hit::Kind::HelpBtn, -1, 0, help_btn_rect_});

    // Appearance button.
    bool theme_hover = interactive && theme_btn_rect_.contains(mouse_x_, mouse_y_);
    if (theme_popup_) {
        ui_.fill_rect(theme_btn_rect_, t.fill_selected, 4);
        ui_.stroke_rect(theme_btn_rect_, with_alpha(t.accent, 0.55), 1.0f, 4);
    } else if (theme_hover) {
        ui_.fill_rect(theme_btn_rect_, t.fill_hover, 4);
    }
    ui_.draw_icon("palette", Rect{theme_btn_rect_.l + 8, theme_btn_rect_.t + 8, theme_btn_rect_.l + 24, theme_btn_rect_.t + 24},
                  theme_popup_ ? t.accent_ink : t.text_secondary, 0.95f);
    if (interactive) hits_.push_back({Hit::Kind::ThemeBtn, -1, 0, theme_btn_rect_});

    // Caption glyphs.
    auto caption = [&](const Rect& rc, const char* glyph, bool close) {
        bool hot = interactive && rc.contains(mouse_x_, mouse_y_);
        D2D1_COLOR_F fg = t.text;
        if (hot) {
            if (close) {
                ui_.fill_rect(rc, t.danger, 0);
                fg = D2D1::ColorF(1, 1, 1, 1);
            } else {
                ui_.fill_rect(rc, t.fill_hover, 0);
            }
        }
        float cx = rc.l + rc.w() / 2, cy = rc.t + rc.h() / 2;
        if (glyph[0] == 'i') ui_.draw_line(cx - 5, cy, cx + 5, cy, fg, 1.05f);
        else if (glyph[0] == 'n') {
            ui_.stroke_rect(Rect{cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f}, fg, 1.05f, 1.0f);
        } else if (glyph[0] == 'r') {
            ui_.stroke_rect(Rect{cx - 4.5f, cy - 2.5f, cx + 2.5f, cy + 4.5f}, fg, 1.0f, 1.0f);
            ui_.draw_line(cx - 2, cy - 4.5f, cx + 4.5f, cy - 4.5f, fg, 1.0f);
            ui_.draw_line(cx + 4.5f, cy - 4.5f, cx + 4.5f, cy + 2, fg, 1.0f);
        } else {
            ui_.draw_line(cx - 4.5f, cy - 4.5f, cx + 4.5f, cy + 4.5f, fg, 1.05f);
            ui_.draw_line(cx + 4.5f, cy - 4.5f, cx - 4.5f, cy + 4.5f, fg, 1.05f);
        }
    };
    caption(win_min_rect_, "i", false);
    caption(win_max_rect_, IsZoomed(hwnd_) ? "r" : "n", false);
    caption(win_close_rect_, "x", true);
    if (interactive) {
        hits_.push_back({Hit::Kind::WinMin, -1, 0, win_min_rect_});
        hits_.push_back({Hit::Kind::WinMax, -1, 0, win_max_rect_});
        hits_.push_back({Hit::Kind::WinClose, -1, 0, win_close_rect_});
    }
}

// ---------------------------------------------------------------- sidebar

void App::p_sidebar() {
    const Theme& t = theme_;
    float H = win_h_;
    bool interactive = dlg_.kind == DialogKind::None && !theme_popup_ && !folder_popup_ && !help_popup_;

    float footer_h = 52.0f;
    Rect footer = Rect::xywh(8, H - kStatusH - 8 - footer_h, kSidebarW - 16, footer_h);
    float y = kTitleH + 10;
    ui_.push_clip(Rect{0, kTitleH, kSidebarW, H - kStatusH - footer_h - 14});

    // Counts.
    size_t by_root_bar = 0, by_root_other = 0, by_root_synced = 0, by_root_ws = 0;
    for (const Bookmark& b : snapshot_.bookmarks) {
        if (b.root == "bookmark_bar") by_root_bar++;
        else if (b.root == "other") by_root_other++;
        else if (b.root == "synced") by_root_synced++;
        else if (b.root == "workspaces_v2") by_root_ws++;
    }
    size_t starred = 0;
    for (const Bookmark& b : snapshot_.bookmarks) if (favorites_.count(b.url)) starred++;
    std::set<std::string> urls;
    for (const Bookmark& b : snapshot_.bookmarks) urls.insert(b.url);
    size_t recent_count = 0;
    for (const RecentEntry& r : recent_) if (urls.count(r.url)) recent_count++;
    size_t dup_count = 0;
    for (const Bookmark& b : snapshot_.bookmarks) if (b.duplicates > 0) dup_count++;
    size_t remote_count = 0, ws_count = 0;
    for (const ProjectEntry& e : vscode_entries_) {
        if (starts_with(e.kind, "remote")) remote_count++;
        if (e.kind == "workspace") ws_count++;
    }

    struct Item {
        Nav nav;
        std::string label;
        size_t count;
        const char* icon;
        bool show_count; // project groups keep their zero counts
        int logo;        // 0 none, 1 vscode, 2 winc
    };
    auto draw_group = [&](const std::string& label, int logo, const char* icon, const std::vector<Item>& items) {
        float tx = 14;
        if (logo == 1) { p_vscode_logo(Rect{14, y + 3, 28, y + 17}); tx = 34; }
        else if (logo == 2) { p_winc_logo(Rect{14, y + 3, 28, y + 17}); tx = 34; }
        else if (icon) {
            ui_.draw_icon(icon, Rect{14, y + 3, 28, y + 17}, t.text_secondary, 0.9f);
            tx = 34;
        }
        ui_.draw_text(Rect{tx, y, kSidebarW - 20, y + 20}, ws(label), 11.5f, t.text_secondary,
                      FontWeight::SemiBold, TextAlign::Left, false);
        y += 24;
        for (const Item& item : items) {
            Rect r = Rect::xywh(8, y, kSidebarW - 16, 30);
            bool active = nav_ == item.nav;
            bool hover = interactive && r.contains(mouse_x_, mouse_y_);
            if (active) {
                ui_.fill_rect(r, t.fill_selected, 6);
                ui_.fill_rect(Rect{r.l + 3, r.t + 7, r.l + 6, r.b - 7}, t.accent_ink, 1.5f);
            } else if (hover) {
                ui_.fill_rect(r, t.fill_hover, 6);
            }
            D2D1_COLOR_F fg = t.text;
            D2D1_COLOR_F icon_color = active ? t.accent_ink : t.text_secondary;
            if (item.logo == 1) p_vscode_logo(Rect{14, y + 7, 30, y + 23});
            else if (item.logo == 2) p_winc_logo(Rect{14, y + 7, 30, y + 23});
            else ui_.draw_icon(item.icon, Rect{14, y + 7, 30, y + 23}, icon_color, 0.95f);
            ui_.draw_text(Rect{38, y, kSidebarW - 56, y + 30}, ws(item.label), 13, fg, FontWeight::Regular,
                          TextAlign::Left, true, true, false);
            if (item.show_count || item.count > 0) {
                ui_.draw_text(Rect{kSidebarW - 58, y, kSidebarW - 18, y + 30}, std::to_wstring(item.count), 11.5f,
                              t.text_secondary, FontWeight::Regular, TextAlign::Right, false);
            }
            hits_.push_back({Hit::Kind::Nav, (int)item.nav, 0, r});
            y += 31;
        }
        y += 8;
    };

    std::vector<Item> bookmark_items = {
        {Nav::All, "全部书签", snapshot_.bookmarks.size(), "layout-grid", false, 0},
        {Nav::BookmarkBar, "收藏夹栏", by_root_bar, "bookmark", false, 0},
        {Nav::Other, "其他收藏夹", by_root_other, "folder", false, 0},
    };
    if (by_root_synced > 0) bookmark_items.push_back({Nav::Synced, "移动设备书签", by_root_synced, "smartphone", false, 0});
    if (by_root_ws > 0) bookmark_items.push_back({Nav::WorkspacesV2, "工作区", by_root_ws, "panels-top-left", false, 0});
    bookmark_items.push_back({Nav::Starred, "我的收藏", starred, "star", false, 0});
    bookmark_items.push_back({Nav::Recent, "最近打开", recent_count, "clock", false, 0});
    bookmark_items.push_back({Nav::Duplicates, "重复链接", dup_count, "layers", false, 0});
    bookmark_items.push_back({Nav::Tabs, "打开的页面", tabs_.tabs.size(), "panel-top", false, 0});
    draw_group("书签", 0, "bookmark", bookmark_items);

    std::vector<Item> vscode_items = {
        {Nav::Vscode, "全部项目", vscode_entries_.size(), "code-xml", true, 0},
        {Nav::VscodeRemote, "远程会话", remote_count, "globe", true, 0},
        {Nav::VscodeWorkspace, "工作区文件", ws_count, "layers", true, 0},
    };
    draw_group("VSCode", 1, nullptr, vscode_items);
    draw_group("Winc", 2, nullptr, {{Nav::Winc, "最近项目", winc_entries_.size(), "code-xml", true, 0}});
    ui_.pop_clip();

    // Footer card (Pulse's staging card slot): Edge profile summary + shortcut link.
    bool hover = interactive && footer.contains(mouse_x_, mouse_y_);
    ui_.fill_rect(footer, hover ? t.fill_hover : t.surface_card, 8);
    ui_.stroke_rect(footer, hover ? t.stroke_divider : t.stroke_card, 1.0f, 8);
    ui_.draw_icon("folder-open", Rect{footer.l + 10, footer.t + 8, footer.l + 26, footer.t + 24}, t.accent_ink, 0.95f);
    ui_.draw_text(Rect{footer.l + 32, footer.t + 7, footer.r - 10, footer.t + 24},
                  ws("Edge · " + std::to_string(snapshot_.profiles.size()) + " 个配置文件"), 11.5f, t.text,
                  FontWeight::SemiBold, TextAlign::Left, true);
    ui_.draw_text(Rect{footer.l + 10, footer.t + 26, footer.r - 30, footer.t + 44}, L"打开书签目录", 11.5f, t.accent_ink,
                  FontWeight::Regular, TextAlign::Left, false);
    ui_.draw_icon("external-link", Rect{footer.r - 24, footer.t + 28, footer.r - 10, footer.t + 42}, t.accent_ink, 0.9f);
    sidebar_open_folder_rect_ = footer;
    hits_.push_back({Hit::Kind::OpenFolder, -1, 0, footer});
}

// ---------------------------------------------------------------- header / toolbar

void App::p_header(float& meta_bottom) {
    const Theme& t = theme_;
    float W = win_w_;
    bool interactive = dlg_.kind == DialogKind::None && !theme_popup_ && !folder_popup_ && !help_popup_;
    bool vscode = is_vscode_nav(nav_);
    bool tabs_view = nav_ == Nav::Tabs;
    bool bookmark_view = is_bookmark_nav(nav_);
    float left = kSidebarW + 12;
    float top = kTitleH + 10;
    const std::string term = trim(query_);
    bool searching = !term.empty() && !tabs_view;

    // The tabs view has its own filter inside the pane card, so the top search
    // row is omitted there and the card gets the whole content height.
    if (tabs_view) {
        search_box_rect_ = Rect{};
        meta_new_rect_ = Rect{};
        meta_export_rect_ = Rect{};
        meta_refresh_rect_ = Rect{};
        meta_expand_rect_ = Rect{};
        meta_bottom = kTitleH + 10;
        return;
    }

    // Search field (Pulse hero style: rounded input with a Ctrl+K key chip).
    bool show_seg = bookmark_view;
    const float seg_w = 204.0f;
    float available = W - left - 12 - (show_seg ? seg_w + 12 : 0);
    float search_w = std::min(560.0f, std::max(200.0f, available));
    search_box_rect_ = Rect::xywh(left, top, search_w, 32);
    bool search_focused = GetFocus() == edit_search_;
    ui_.fill_rect(search_box_rect_, t.fill_input_focus, 6);
    ui_.stroke_rect(search_box_rect_, search_focused ? t.accent : t.stroke_card, search_focused ? 2.0f : 1.0f, 6);
    ui_.draw_icon("search", Rect{search_box_rect_.l + 9, top + 8, search_box_rect_.l + 25, top + 24},
                  t.text_secondary, 0.9f);
    if (!query_.empty()) {
        Rect clr = Rect::xywh(search_box_rect_.r - 28, top + 4, 24, 24);
        bool hot = interactive && clr.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(clr, t.fill_hover, 4);
        ui_.draw_icon("x", Rect{clr.l + 4, clr.t + 4, clr.r - 4, clr.b - 4}, t.text_secondary, 0.9f);
        hits_.push_back({Hit::Kind::SearchClear, -1, 0, clr});
    } else {
        std::wstring key = L"Ctrl+K";
        float kw = ui_.measure_text(key, 10.0f, FontWeight::Regular);
        Rect chip = Rect::xywh(search_box_rect_.r - kw - 24, top + 6, kw + 16, 20);
        ui_.fill_rect(chip, t.fill_hover, 4);
        ui_.stroke_rect(chip, t.stroke_divider, 1.0f, 4);
        ui_.draw_text(chip, key, 10.0f, t.text_secondary, FontWeight::Regular, TextAlign::Center, false);
    }
    // The cue banner lives inside the EDIT control; draw it manually while the
    // child is hidden behind a flyout so the field never looks blank.
    if (!interactive && query_.empty()) {
        ui_.draw_text(Rect{search_box_rect_.l + 34, top + 6, search_box_rect_.r - 60, top + 26},
                      L"搜索书签、文件夹或网址…", 12.5f, t.text_disabled, FontWeight::Regular, TextAlign::Left, true);
    }

    // Open-mode segmented control on the right of the search row.
    if (show_seg) {
        float sx = W - 12 - seg_w;
        Rect seg = Rect::xywh(sx, top, seg_w, 32);
        ui_.fill_rect(seg, t.fill_input, 6);
        ui_.stroke_rect(seg, t.stroke_card, 1.0f, 6);
        float half = seg_w / 2;
        for (int i = 0; i < 2; i++) {
            Rect br = Rect::xywh(seg.l + half * i + 2, seg.t + 2, half - 4, 28);
            bool active = (i == 0 && open_mode_ == "edge") || (i == 1 && open_mode_ == "default");
            bool hot = interactive && br.contains(mouse_x_, mouse_y_);
            if (active) {
                ui_.fill_rect(br, t.dark ? t.surface_card : t.fill_input_hover, 4);
                ui_.stroke_rect(br, t.stroke_divider, 1.0f, 4);
            } else if (hot) {
                ui_.fill_rect(br, t.fill_hover, 4);
            }
            ui_.draw_text(br, i == 0 ? L"Edge 原配置" : L"默认浏览器", 12.0f, active ? t.text : t.text_secondary,
                          active ? FontWeight::SemiBold : FontWeight::Regular, TextAlign::Center, false);
            hits_.push_back({i == 0 ? Hit::Kind::ModeEdge : Hit::Kind::ModeDefault, -1, 0, br});
        }
        seg_edge_rect_ = Rect::xywh(seg.l, seg.t, half, 32);
        seg_default_rect_ = Rect::xywh(seg.l + half, seg.t, half, 32);
    }

    meta_new_rect_ = Rect{};
    meta_export_rect_ = Rect{};
    meta_refresh_rect_ = Rect{};
    meta_expand_rect_ = Rect{};

    // Toolbar row: primary action, ghost actions and a right-aligned summary.
    float ty = top + 32 + 8;
    float bx = left;
    auto ghost_btn = [&](const std::wstring& label, const char* icon, Hit::Kind kind) -> Rect {
        float tw = ui_.measure_text(label, 12.0f, FontWeight::Regular);
        float w = tw + (icon ? 34.0f : 18.0f);
        Rect r = Rect::xywh(bx, ty, w, 32);
        bool hot = interactive && r.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(r, t.fill_hover, 6);
        D2D1_COLOR_F fg = hot ? t.text : (t.dark ? t.text : t.text);
        float tx = bx + 9;
        if (icon) {
            ui_.draw_icon(icon, Rect{bx + 9, ty + 8, bx + 25, ty + 24}, fg, 0.85f);
            tx = bx + 30;
        }
        ui_.draw_text(Rect{tx, ty, r.r - 8, ty + 32}, label, 12.0f, fg, FontWeight::Regular, TextAlign::Left, false);
        hits_.push_back({kind, -1, 0, r});
        bx = r.r + 6;
        return r;
    };

    if (bookmark_view) {
        float tw = ui_.measure_text(L"新建书签", 12.5f, FontWeight::SemiBold);
        Rect pr = Rect::xywh(bx, ty, tw + 42, 32);
        bool hot = interactive && pr.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(pr, hot ? t.accent_hover : t.accent, 6);
        ui_.draw_icon("plus", Rect{pr.l + 10, pr.t + 8, pr.l + 26, pr.t + 24}, t.accent_text, 0.95f);
        ui_.draw_text(Rect{pr.l + 30, pr.t, pr.r - 10, pr.b}, L"新建书签", 12.5f, t.accent_text, FontWeight::SemiBold,
                      TextAlign::Left, false);
        meta_new_rect_ = pr;
        hits_.push_back({Hit::Kind::NewBookmarkBtn, -1, 0, pr});
        bx = pr.r + 6;
        meta_export_rect_ = ghost_btn(L"导出书签", "download", Hit::Kind::ExportBtn);
    }
    meta_refresh_rect_ = ghost_btn(L"重新扫描", "refresh-cw", Hit::Kind::RefreshBtn);

    // Right-aligned summary.
    std::string meta;
    if (searching) {
        meta = "搜索结果 " + std::to_string(rows_.size()) + " 条 · 「" + term + "」";
    } else if (nav_ == Nav::Recent) meta = "按打开时间排序 · " + std::to_string(rows_.size()) + " 条";
    else if (nav_ == Nav::Starred) meta = "我的收藏 · " + std::to_string(rows_.size()) + " 条";
    else if (nav_ == Nav::Duplicates) meta = "重复收藏 · " + std::to_string(rows_.size()) + " 条";
    else if (vscode) {
        const char* label = nav_ == Nav::VscodeRemote ? "远程 SSH 会话" : nav_ == Nav::VscodeWorkspace ? "工作区文件" : "VS Code 项目";
        meta = std::string(label) + " · " + std::to_string(rows_.size()) + " 个" + (vscode_installed_ ? "" : " · 未检测到安装");
    } else if (nav_ == Nav::Winc) {
        meta = "Winc 项目 · " + std::to_string(rows_.size()) + " 个" + (winc_installed_ ? "" : " · 未检测到安装");
    } else {
        meta = std::to_string(snapshot_.bookmarks.size()) + " 条书签 · " + std::to_string(folder_count()) + " 个文件夹";
    }
    float rx = W - 12;
    if (!snapshot_.warnings.empty()) {
        std::wstring wtxt = L"⚠ " + std::to_wstring(snapshot_.warnings.size()) + L" 条提示";
        float ww = ui_.measure_text(wtxt, 11.0f, FontWeight::Regular) + 14;
        Rect wr = Rect::xywh(rx - ww, ty + 6, ww, 20);
        ui_.fill_rect(wr, with_alpha(t.warning, t.dark ? 0.16 : 0.12), 4);
        ui_.draw_text(wr, wtxt, 11.0f, t.warning, FontWeight::Regular, TextAlign::Center, false);
        rx = wr.l - 8;
    }
    ui_.draw_text(Rect{bx + 8, ty, rx, ty + 32}, ws(meta), 11.5f, t.text_secondary, FontWeight::Regular,
                  TextAlign::Right, true);
    meta_bottom = ty + 32 + 8;
}

// ---------------------------------------------------------------- status bar

void App::p_statusbar() {
    const Theme& t = theme_;
    float W = win_w_, H = win_h_;
    Rect bar = {0, H - kStatusH, W, H};
    ui_.fill_rect(bar, t.surface_sheet, 0);
    ui_.draw_line(0, H - kStatusH + 0.5f, W, H - kStatusH + 0.5f, t.stroke_divider, 1.0f);

    const std::string term = trim(query_);
    bool tabs_view = nav_ == Nav::Tabs;
    std::string info;
    if (selected_ >= 0 && selected_ < (int)rows_.size()) {
        const Row& row = rows_[selected_];
        if (row.kind == Row::Kind::Bookmark) info = snapshot_.bookmarks[row.bookmarkIndex].url;
        else if (row.kind == Row::Kind::Folder) info = row.name + " · " + std::to_string(row.total) + " 条";
        else if (row.kind == Row::Kind::Action) info = row.detected.subtitle;
    }
    if (info.empty()) {
        if (!term.empty() && !tabs_view) info = "搜索结果 " + std::to_string(rows_.size()) + " 条";
        else if (nav_ == Nav::Recent || nav_ == Nav::Starred || nav_ == Nav::Duplicates)
            info = std::to_string(rows_.size()) + " 条";
        else if (tabs_view) info = "Edge 打开的页面 · " + std::to_string(tabs_.tabs.size()) + " 个";
        else if (is_project_nav(nav_)) info = std::to_string(rows_.size()) + " 个项目";
        else info = std::to_string(snapshot_.bookmarks.size()) + " 条书签 · " + std::to_string(folder_count()) + " 个文件夹";
    }
    std::wstring hints = L"↑↓ 选择 · ←→ 折叠 · Enter 打开 · Ctrl+K 搜索 · Esc 收起";
    if (tabs_view) hints = L"Enter 打开标签页 · Ctrl+D 收藏到 Edge · Esc 收起";
    float hw = ui_.measure_text(hints, 10.5f, FontWeight::Regular);
    ui_.draw_text(Rect{W - hw - 12, H - kStatusH, W - 12, H}, hints, 10.5f, t.text_disabled, FontWeight::Regular,
                  TextAlign::Right, true);
    ui_.draw_text(Rect{12, H - kStatusH, std::max(120.0f, W - hw - 24), H}, ws(info), 11.0f, t.text_secondary,
                  FontWeight::Regular, TextAlign::Left, true);
}

// ---------------------------------------------------------------- list / rows

void App::p_list() {
    const Theme& t = theme_;
    float view_h = list_bottom_ - list_top_;
    scroll_view_h_ = view_h;
    scroll_max_ = std::max(0.0f, content_height_ - view_h);
    scroll_y_ = std::clamp(scroll_y_, 0.0f, scroll_max_);
    bool interactive = dlg_.kind == DialogKind::None && !theme_popup_ && !folder_popup_ && !help_popup_;
    if (rows_.empty()) {
        p_empty(Rect{list_left_, list_top_, list_right_, list_bottom_});
        p_scrollbar();
        return;
    }
    ui_.push_clip(Rect{list_left_ - 2, list_top_, pane_rect_.r - 2, list_bottom_});
    for (int i = 0; i < (int)rows_.size(); i++) {
        float top = list_top_ + row_offsets_[i] - scroll_y_;
        float h = rows_[i].height;
        if (top + h < list_top_ - 4) continue;
        if (top > list_bottom_ + 4) break;
        Rect rc = Rect{list_left_, top, list_right_, top + h};
        hits_.push_back({Hit::Kind::Row, i, 0, rc});
        p_row(i, rows_[i], rc);
    }
    ui_.pop_clip();
    p_scrollbar();
    (void)t;
    (void)interactive;
}

void App::p_scrollbar() {
    const Theme& t = theme_;
    scroll_thumb_valid_ = false;
    if (scroll_max_ <= 0.5f || content_height_ <= 0) return;
    float track_top = list_top_ + 2, track_bottom = list_bottom_ - 2;
    float view = std::max(1.0f, track_bottom - track_top);
    float thumb_h = std::max(24.0f, view * (view / content_height_));
    float range = std::max(1.0f, view - thumb_h);
    float thumb_top = track_top + (scroll_y_ / scroll_max_) * range;
    float cx = pane_rect_.r - 10;
    bool hover = Rect{cx - 9, thumb_top - 2, cx + 9, thumb_top + thumb_h + 2}.contains(mouse_x_, mouse_y_);
    bool active = dragging_scroll_ || hover;
    float w = active ? 6.0f : 3.0f;
    if (active) ui_.fill_rect(Rect{cx - w / 2 - 2, track_top, cx + w / 2 + 2, track_bottom}, t.fill_hover, 4);
    scroll_thumb_ = Rect{cx - w / 2, thumb_top, cx + w / 2, thumb_top + thumb_h};
    scroll_thumb_valid_ = true;
    double base = t.scrollbar_thumb.a;
    D2D1_COLOR_F thumb = t.scrollbar_thumb;
    if (dragging_scroll_) thumb = with_alpha(thumb, std::min(0.85, base + 0.3));
    else if (hover) thumb = with_alpha(thumb, std::min(0.75, base + 0.2));
    ui_.fill_rect(scroll_thumb_, thumb, w / 2);
    hits_.push_back({Hit::Kind::ScrollTrack, -1, 0, Rect{cx - 10, track_top, cx + 10, track_bottom}});
    hits_.push_back({Hit::Kind::ScrollThumb, -1, 0, Rect{cx - 8, thumb_top - 2, cx + 8, thumb_top + thumb_h + 2}});
}

void App::p_empty(const Rect& area) {
    const Theme& t = theme_;
    const std::string term = trim(query_);
    bool searching = !term.empty() && nav_ != Nav::Tabs;
    std::wstring title = searching ? L"没有匹配的书签" : L"这里还没有书签";
    std::wstring hint;
    if (searching) hint = L"试试更短的关键词，或用空格分隔多个词，例如「edge 文档」。";
    else if (nav_ == Nav::Starred) hint = L"在列表里点右侧的星标即可收藏常用书签。";
    else if (nav_ == Nav::Recent) hint = L"打开过的书签会按时间出现在这里。";
    else if (nav_ == Nav::Duplicates) hint = L"没有发现重复收藏的链接，很干净。";
    else if (is_vscode_nav(nav_))
        hint = vscode_installed_ ? L"还没有 VS Code 工作区记录；在 VS Code 里打开一个项目后就会出现在这里。" : L"未检测到 VS Code（Code.exe），请先安装。";
    else if (nav_ == Nav::Winc)
        hint = winc_installed_ ? L"还没有 Winc 项目记录；在 Winc 里打开一个目录后就会出现在这里。" : L"未检测到 Winc（winc.exe），请先安装。";
    else if (nav_ == Nav::Tabs) {
        if (!tabs_loaded_ || tabs_loading_) hint = L"读取 Edge 标签页…";
        else if (tabs_.reason == "no-edge-window") hint = L"Edge 未运行";
        else if (tabs_.reason == "no-tabs") hint = L"没有读到标签页，请确认浏览器窗口未最小化";
        else hint = L"读取失败，点右侧刷新重试";
        title = tabs_loaded_ && tabs_.ok ? L"没有匹配的标签页" : L"Edge 打开的页面";
    } else hint = L"确认 Edge 中已保存书签，然后点击「重新扫描」。";
    float cx = area.l + area.w() / 2;
    float cy = area.t + std::min(190.0f, area.h() * 0.30f);
    ui_.draw_icon("inbox", Rect{cx - 20, cy - 20, cx + 20, cy + 20}, t.text_disabled, 0.8f);
    ui_.draw_text(Rect{cx - 240, cy + 30, cx + 240, cy + 58}, title, 16, t.text, FontWeight::SemiBold, TextAlign::Center, false);
    ui_.draw_text(Rect{cx - 280, cy + 62, cx + 280, cy + 86}, hint, 12, t.text_secondary, FontWeight::Regular, TextAlign::Center, true);
}

void App::p_row(int index, const Row& row, const Rect& rc) {
    const Theme& t = theme_;
    bool selected = index == selected_;
    bool interactive = dlg_.kind == DialogKind::None && !theme_popup_ && !folder_popup_ && !help_popup_;
    bool hovered = interactive && rc.contains(mouse_x_, mouse_y_);
    if (row.kind != Row::Kind::Action) {
        if (selected) {
            ui_.fill_rect_hgradient(rc, t.list_selected_start, t.list_selected_end, 6);
            ui_.fill_rect(Rect{rc.l + 3, rc.t + (rc.h() - 20) / 2, rc.l + 6, rc.t + (rc.h() + 20) / 2}, t.accent_ink, 1.5f);
        } else if (hovered) {
            ui_.fill_rect(rc, t.fill_hover, 6);
        }
    }
    switch (row.kind) {
        case Row::Kind::Folder: p_row_folder(row, rc, hovered); break;
        case Row::Kind::Bookmark: p_row_bookmark(row, rc, hovered); break;
        case Row::Kind::Project: p_row_project(row, rc, hovered); break;
        case Row::Kind::Action: p_row_action(row, rc, hovered); break;
        case Row::Kind::Tab: p_row_tab(row, rc, hovered); break;
    }
}

void App::p_row_folder(const Row& row, const Rect& rc, bool hovered) {
    const Theme& t = theme_;
    bool selected = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].key == row.key &&
                    rows_[selected_].kind == Row::Kind::Folder;
    float x = rc.l + 12 + row.depth * 16.0f;
    float cy = rc.t + rc.h() / 2;
    if (row.expanded) {
        ui_.draw_line(x + 3, cy - 2, x + 7, cy + 2, t.text_secondary, 1.4f);
        ui_.draw_line(x + 7, cy + 2, x + 11, cy - 2, t.text_secondary, 1.4f);
    } else {
        ui_.draw_icon("chevron-right", Rect{x, cy - 7, x + 14, cy + 7}, t.text_secondary, 0.9f);
    }
    ui_.draw_icon(row.expanded ? "folder-open" : "folder", Rect{x + 18, cy - 8, x + 34, cy + 8}, t.icon_folder, 1.0f, true);
    float right = rc.r - 8;
    bool manageable = row.parts.size() >= 2;
    if (hovered || selected) {
        struct Act { const char* icon; Hit::Kind kind; bool always; };
        const Act acts[] = {
            {"star", Hit::Kind::FolderAddBookmark, true},
            {"folder-plus", Hit::Kind::NewSubfolderBtn, false},
            {"folder-pen", Hit::Kind::RenameFolderBtn, false},
            {"trash", Hit::Kind::DeleteFolderBtn, false},
        };
        // Draw right-to-left: trash, rename, new, add.
        for (int k = 3; k >= 0; k--) {
            if (!acts[k].always && !manageable) continue;
            Rect br = Rect::xywh(right - 24, cy - 12, 24, 24);
            bool hot = br.contains(mouse_x_, mouse_y_);
            if (hot) ui_.fill_rect(br, t.fill_hover, 4);
            ui_.draw_icon(acts[k].icon, Rect{br.l + 5, br.t + 5, br.r - 5, br.b - 5},
                          k == 3 ? t.danger_ink : t.text_secondary, 0.95f);
            hits_.push_back({acts[k].kind, (int)(&row - rows_.data()), 0, br});
            right -= 25;
        }
        right -= 5;
    }
    ui_.draw_text(Rect{x + 42, rc.t, std::max(x + 60.0f, right - 44), rc.b}, ws(row.name), 13, t.text,
                  FontWeight::Regular, TextAlign::Left, true);
    ui_.draw_text(Rect{std::max(x + 60.0f, right - 42), rc.t, right, rc.b}, std::to_wstring(row.total), 11.5f,
                  t.text_secondary, FontWeight::Regular, TextAlign::Right, false);
}

void App::p_row_bookmark(const Row& row, const Rect& rc, bool hovered) {
    const Theme& t = theme_;
    const Bookmark& b = snapshot_.bookmarks[row.bookmarkIndex];
    bool selected = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Bookmark &&
                    rows_[selected_].bookmarkIndex == row.bookmarkIndex && rows_[selected_].depth == row.depth;
    float x = rc.l + 12 + row.depth * 16.0f;
    std::string host = url_host(b.url);
    if (host.empty()) host = b.url;
    Rect badge = Rect::xywh(x, rc.t + 11, 28, 28);
    ui_.fill_rect(badge, t.fill_hover, 6);
    ui_.draw_text(badge, ws(first_char_upper(b.title)), 12.0f, t.text_secondary, FontWeight::SemiBold, TextAlign::Center, false);

    float right = rc.r - 8;
    Rect star_btn = Rect::xywh(right - 24, rc.t + 13, 24, 24);
    {
        bool hot = star_btn.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(star_btn, t.fill_hover, 4);
        bool starred = favorites_.count(b.url) > 0;
        if (starred)
            ui_.draw_icon("star", Rect{star_btn.l + 5, star_btn.t + 5, star_btn.r - 5, star_btn.b - 5}, t.accent_ink, 1.0f, true);
        else
            ui_.draw_icon("star", Rect{star_btn.l + 5, star_btn.t + 5, star_btn.r - 5, star_btn.b - 5}, t.text_secondary, 0.9f, false);
        hits_.push_back({Hit::Kind::StarBtn, (int)(&row - rows_.data()), 0, star_btn});
        right = star_btn.l - 2;
    }
    if (selected) {
        float tw = ui_.measure_text(L"打开 ↵", 10.5f, FontWeight::Regular);
        ui_.draw_text(Rect{right - tw - 4, rc.t, right, rc.b}, L"打开 ↵", 10.5f, t.text_secondary, FontWeight::Regular,
                      TextAlign::Right, false);
        right -= tw + 10;
    }
    if (hovered || selected) {
        const char* icons[3] = {"trash", "pencil", "folder-input"};
        Hit::Kind kinds[3] = {Hit::Kind::DeleteBtn, Hit::Kind::EditBtn, Hit::Kind::MoveBtn};
        for (int k = 0; k < 3; k++) {
            Rect br = Rect::xywh(right - 24, rc.t + 13, 24, 24);
            bool hot = br.contains(mouse_x_, mouse_y_);
            if (hot) ui_.fill_rect(br, t.fill_hover, 4);
            ui_.draw_icon(icons[k], Rect{br.l + 5, br.t + 5, br.r - 5, br.b - 5},
                          k == 0 ? t.danger_ink : t.text_secondary, 0.95f);
            hits_.push_back({kinds[k], (int)(&row - rows_.data()), 0, br});
            right -= 25;
        }
        right -= 5;
    }
    // Pills on the right: profile label, duplicate count.
    auto pill = [&](const std::wstring& text, D2D1_COLOR_F fg) {
        float tw = ui_.measure_text(text, 10.0f, FontWeight::Regular);
        Rect pr = Rect::xywh(right - tw - 12, rc.t + 17, tw + 12, 16);
        ui_.fill_rect(pr, t.fill_hover, 4);
        ui_.draw_text(pr, text, 10.0f, fg, FontWeight::Regular, TextAlign::Center, false);
        right = pr.l - 5;
    };
    if (snapshot_.profiles.size() > 1) pill(ws(b.profile_label), t.text_secondary);
    if (b.duplicates > 0) pill(L"×" + std::to_wstring(b.duplicates + 1), t.text_secondary);
    // Host label.
    Rect host_rc = Rect{std::max(x + 150.0f, right - 160), rc.t + 5, right, rc.t + 24};
    if (host_rc.w() > 30 && right > x + 170)
        ui_.draw_text(host_rc, ws(host), 11.0f, t.text_secondary, FontWeight::Regular, TextAlign::Right, true);

    float main_l = x + 38;
    float main_r = std::max(main_l + 80, rc.r - 180);
    Rect title_rc = Rect{main_l, rc.t + 5, main_r, rc.t + 25};
    ui_.draw_highlight_text(title_rc, ws(b.title), row.titleMatches, 13, t.text, t.accent_ink,
                            FontWeight::SemiBold, false, true);
    Rect path_rc = Rect{main_l, rc.t + 26, main_r, rc.t + 44};
    ui_.draw_highlight_text(path_rc, ws(b.path), row.pathMatches, 11, t.text_secondary, t.accent_ink,
                            FontWeight::Regular, true, true);
}

void App::p_row_project(const Row& row, const Rect& rc, bool hovered) {
    const Theme& t = theme_;
    const ProjectEntry& e = (row.projectWinc ? winc_entries_ : vscode_entries_)[row.projectIndex];
    bool selected = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Project &&
                    rows_[selected_].projectIndex == row.projectIndex && rows_[selected_].projectWinc == row.projectWinc;
    Rect tile = Rect::xywh(rc.l + 12, rc.t + 10, 32, 32);
    ui_.fill_rect(tile, t.fill_hover, 6);
    bool remote = starts_with(e.kind, "remote");
    if (row.projectWinc) p_winc_logo(Rect{tile.l + 7, tile.t + 7, tile.r - 7, tile.b - 7});
    else p_vscode_logo(Rect{tile.l + 7, tile.t + 7, tile.r - 7, tile.b - 7});

    float right = rc.r - 8;
    if (hovered || selected) {
        const char* icons[3] = {"copy", "folder", "square-terminal"};
        int subs[3] = {2, 1, 0};
        for (int k = 0; k < 3; k++) {
            Rect br = Rect::xywh(right - 24, rc.t + 13, 24, 24);
            bool hot = br.contains(mouse_x_, mouse_y_);
            if (hot) ui_.fill_rect(br, t.fill_hover, 4);
            ui_.draw_icon(icons[k], Rect{br.l + 5, br.t + 5, br.r - 5, br.b - 5}, t.text_secondary, 0.95f);
            hits_.push_back({Hit::Kind::RowAction, (int)(&row - rows_.data()), subs[k], br});
            right -= 25;
        }
        right -= 5;
    }
    std::string when = relative_time(e.last_used_ms, now_ms());
    if (!when.empty()) {
        float tw = ui_.measure_text(ws(when), 11.0f, FontWeight::Regular);
        ui_.draw_text(Rect{right - tw - 2, rc.t, right, rc.b}, ws(when), 11.0f, t.text_secondary, FontWeight::Regular,
                      TextAlign::Right, false);
        right -= tw + 10;
    }

    float mx = tile.r + 12;
    // Title line: name + tags (Pulse-style flat badges, radius 4).
    float tx = mx;
    float name_w = std::min(ui_.measure_text(ws(e.name), 13, FontWeight::SemiBold), std::max(60.0f, right - mx - 120));
    ui_.draw_text(Rect{tx, rc.t + 7, tx + name_w + 4, rc.t + 27}, ws(e.name), 13, t.text, FontWeight::SemiBold,
                  TextAlign::Left, true);
    float tag_x = tx + name_w + 8;
    auto tag = [&](const std::wstring& text, D2D1_COLOR_F bg, D2D1_COLOR_F fg, const char* icon) -> bool {
        float tw = ui_.measure_text(text, 10.0f, FontWeight::Regular) + (icon ? 11.0f : 0.0f) + 12.0f;
        if (tag_x + tw > right) return false;
        Rect tr = Rect::xywh(tag_x, rc.t + 9, tw, 17);
        ui_.fill_rect(tr, bg, 4);
        float cxp = tr.l + 5;
        if (icon) {
            ui_.draw_icon(icon, Rect{cxp, tr.t + 3.5f, cxp + 10, tr.t + 13.5f}, fg, 0.95f);
            cxp += 10.5f;
        }
        ui_.draw_text(Rect{cxp, tr.t, tr.r - 3, tr.b}, text, 10.0f, fg, FontWeight::Regular, TextAlign::Left, false);
        tag_x = tr.r + 5;
        return true;
    };
    if (!row.projectWinc) {
        if (remote) {
            std::string label = e.remote_host;
            if (label.empty()) {
                std::string kind = e.kind.substr(e.kind.find(':') + 1);
                if (ends_with(kind, "-remote")) kind = kind.substr(0, kind.size() - 7);
                label = kind;
            }
            tag(ws(label), t.accent_subtle, t.accent_ink, "globe");
        } else if (e.kind == "workspace") {
            tag(L"工作区", t.fill_hover, t.text_secondary, nullptr);
        }
    }
    if (!e.exists) {
        tag(L"目录不存在", with_alpha(t.warning, t.dark ? 0.16 : 0.12), t.warning, "triangle-exclamation-point");
    }
    if (!e.git_branch.empty()) {
        std::wstring branch = ws(e.git_branch);
        if (e.git_dirty > 0) branch += L" ●" + std::to_wstring(e.git_dirty);
        tag(branch, t.fill_hover, e.git_dirty > 0 ? t.warning : t.text_secondary, "git-branch");
    }
    // Path line.
    std::string display_path = e.path;
    if (remote) {
        size_t colon = display_path.find(':');
        if (colon != std::string::npos) display_path = display_path.substr(colon + 1);
    }
    ui_.draw_text(Rect{mx, rc.t + 29, std::max(mx + 60.0f, right - 4), rc.t + 47}, ws(display_path), 11.0f,
                  t.text_secondary, FontWeight::Regular, TextAlign::Left, true, true, true);
}

void App::p_row_action(const Row& row, const Rect& rc, bool hovered) {
    const Theme& t = theme_;
    bool selected = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Action;
    (void)hovered;
    Rect card = Rect{rc.l + 2, rc.t + 3, rc.r - 2, rc.b - 2};
    ui_.fill_rect(card, t.fill_selected, 8);
    ui_.stroke_rect(card, with_alpha(t.accent, selected ? 0.9 : 0.45), selected ? 1.4f : 1.0f, 8);
    Rect badge = Rect::xywh(card.l + 12, card.t + 14, 32, 32);
    ui_.fill_rect(badge, t.accent_subtle, 6);
    ui_.draw_text(badge, ws(row.detected.badge), 14, t.accent_ink, FontWeight::Bold, TextAlign::Center, false);
    float tx = badge.r + 12;
    float buttons_w = 0;
    auto measure_primary = [&]() { return ui_.measure_text(ws(row.detected.actions[0].label), 12.0f, FontWeight::SemiBold) + 12 + 24; };
    auto measure_alt = [&](int i) { return ui_.measure_text(ws(row.detected.actions[i].label), 12.0f, FontWeight::Regular) + 14 + 18; };
    if (!row.detected.actions.empty()) buttons_w += measure_primary();
    for (int i = 1; i < (int)row.detected.actions.size(); i++) buttons_w += 8 + measure_alt(i);
    float text_r = std::max(tx + 120, card.r - 16 - buttons_w - 12);
    ui_.draw_text(Rect{tx, card.t + 10, text_r, card.t + 32}, ws(row.detected.title), 13.5f, t.text,
                  FontWeight::SemiBold, TextAlign::Left, true);
    ui_.draw_text(Rect{tx, card.t + 33, text_r, card.t + 52}, ws(row.detected.subtitle), 11, t.text_secondary,
                  FontWeight::Regular, TextAlign::Left, true);

    float bx = card.r - 14 - buttons_w;
    float btn_y = card.t + (card.h() - 30) / 2;
    for (int i = 0; i < (int)row.detected.actions.size(); i++) {
        if (i == 0) {
            float w = measure_primary();
            Rect br = Rect::xywh(bx, btn_y, w, 30);
            bool hot = br.contains(mouse_x_, mouse_y_);
            ui_.fill_rect(br, hot ? t.accent_hover : t.accent, 6);
            ui_.draw_text(Rect{br.l + 11, br.t, br.l + w - 28, br.b}, ws(row.detected.actions[0].label), 12.0f,
                          t.accent_text, FontWeight::SemiBold, TextAlign::Left, false);
            ui_.draw_icon("corner-down-left", Rect{br.r - 24, br.t + 8, br.r - 8, br.b - 8}, t.accent_text, 0.95f);
            hits_.push_back({Hit::Kind::ActionPrimary, 0, 0, br});
            bx += w + 8;
        } else {
            float w = measure_alt(i);
            Rect br = Rect::xywh(bx, btn_y, w, 30);
            bool hot = br.contains(mouse_x_, mouse_y_);
            ui_.fill_rect(br, hot ? t.fill_pressed : t.fill_hover, 6);
            ui_.stroke_rect(br, t.stroke_card, 1.0f, 6);
            ui_.draw_text(Rect{br.l + 10, br.t, br.l + w - 22, br.b}, ws(row.detected.actions[i].label), 12.0f, t.text,
                          FontWeight::Regular, TextAlign::Left, false);
            ui_.draw_icon("arrow-right", Rect{br.r - 20, br.t + 9, br.r - 6, br.b - 9}, t.text_secondary, 0.9f);
            hits_.push_back({Hit::Kind::ActionAlt, i, 0, br});
            bx += w + 8;
        }
    }
}

void App::p_row_tab(const Row& row, const Rect& rc, bool hovered) {
    const Theme& t = theme_;
    if (row.tabIndex < 0 || row.tabIndex >= (int)tabs_.tabs.size()) return;
    const TabInfo& tab = tabs_.tabs[row.tabIndex];
    bool selected = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Tab &&
                    rows_[selected_].tabIndex == row.tabIndex;
    std::string host = url_host(tab.url);
    Rect badge = Rect::xywh(rc.l + 12, rc.t + 13, 28, 28);
    ui_.fill_rect(badge, t.fill_hover, 6);
    ui_.draw_text(badge, ws(first_char_upper(tab.title)), 12.0f, t.text_secondary, FontWeight::SemiBold, TextAlign::Center, false);
    float right = rc.r - 8;
    if (hovered || selected) {
        const char* icons[3] = {"star", "copy", "external-link"};
        int subs[3] = {2, 1, 0};
        for (int k = 0; k < 3; k++) {
            Rect br = Rect::xywh(right - 24, rc.t + 15, 24, 24);
            bool hot = br.contains(mouse_x_, mouse_y_);
            if (hot) ui_.fill_rect(br, t.fill_hover, 4);
            ui_.draw_icon(icons[k], Rect{br.l + 5, br.t + 5, br.r - 5, br.b - 5}, t.text_secondary, 0.95f);
            hits_.push_back({Hit::Kind::TabAction, (int)(&row - rows_.data()), subs[k], br});
            right -= 25;
        }
        right -= 5;
    }
    if (tab.active) {
        std::wstring label = L"当前";
        float tw = ui_.measure_text(label, 10.0f, FontWeight::SemiBold);
        Rect pr = Rect::xywh(right - tw - 14, rc.t + 11, tw + 14, 17);
        ui_.fill_rect(pr, t.accent_subtle, 4);
        ui_.draw_text(pr, label, 10.0f, t.accent_ink, FontWeight::SemiBold, TextAlign::Center, false);
        right = pr.l - 8;
    }
    float mx = badge.r + 10;
    ui_.draw_text(Rect{mx, rc.t + 7, std::max(mx + 80.0f, right), rc.t + 28}, ws(tab.title), 13, t.text,
                  FontWeight::SemiBold, TextAlign::Left, true);
    if (!tab.url.empty()) {
        float host_w = ui_.measure_text(ws(host), 11, FontWeight::SemiBold);
        Rect host_rc = Rect{mx, rc.t + 29, mx + host_w + 4, rc.t + 48};
        ui_.draw_text(host_rc, ws(host), 11, t.text, FontWeight::SemiBold, TextAlign::Left, false);
        Rect rest_rc = Rect{host_rc.r + 2, rc.t + 29, std::max(host_rc.r + 40, right), rc.t + 48};
        ui_.draw_text(rest_rc, ws(url_rest(tab.url)), 11, t.text_secondary, FontWeight::Regular, TextAlign::Left, true, true, true);
    } else {
        ui_.draw_text(Rect{mx, rc.t + 29, std::max(mx + 80.0f, right), rc.t + 48},
                      L"未匹配到地址（打开该标签页后刷新）", 11, t.text_secondary, FontWeight::Regular, TextAlign::Left, true);
    }
}

// ---------------------------------------------------------------- tabs panel

void App::p_tabs_panel(float top, float bottom, float& list_bottom) {
    const Theme& t = theme_;
    float W = win_w_;
    Rect pane = Rect{kSidebarW + 12, top, W - 12, bottom};
    pane_rect_ = pane;
    tabs_panel_rect_ = pane;
    ui_.fill_rect(pane, t.surface_card, 8);
    ui_.stroke_rect(pane, t.stroke_card, 1.0f, 8);

    // Header: title + count + refresh icon button.
    std::wstring title = L"打开的页面";
    ui_.draw_text(Rect{pane.l + 14, pane.t, pane.l + 160, pane.t + 40}, title, 13, t.text, FontWeight::SemiBold,
                  TextAlign::Left, false);
    float title_w = ui_.measure_text(title, 13, FontWeight::SemiBold);
    std::string head_sub;
    if (!tabs_loaded_ || tabs_loading_) head_sub = "读取中…";
    else if (!tabs_.ok) {
        if (tabs_.reason == "no-edge-window") head_sub = "Edge 未运行";
        else if (tabs_.reason == "no-tabs") head_sub = "没有读到标签页";
        else if (tabs_.reason == "helper-failed") head_sub = "读取脚本未能启动";
        else head_sub = "读取失败";
    } else if (!trim(tabs_query_).empty())
        head_sub = "匹配 " + std::to_string(rows_.size()) + " / " + std::to_string(tabs_.tabs.size()) + " 个";
    else head_sub = std::to_string(tabs_.tabs.size()) + " 个";
    ui_.draw_text(Rect{pane.l + 22 + title_w, pane.t, pane.r - 52, pane.t + 40}, ws(head_sub), 11.5f, t.text_secondary,
                  FontWeight::Regular, TextAlign::Left, true);
    tabs_head_refresh_ = Rect::xywh(pane.r - 40, pane.t + 6, 28, 28);
    {
        bool hot = tabs_head_refresh_.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(tabs_head_refresh_, t.fill_hover, 4);
        ui_.draw_icon(tabs_loading_ ? "loader-circle" : "refresh-cw",
                      Rect{tabs_head_refresh_.l + 6, tabs_head_refresh_.t + 6, tabs_head_refresh_.r - 6, tabs_head_refresh_.b - 6},
                      tabs_loading_ ? t.text_disabled : t.text_secondary, 0.95f);
        hits_.push_back({Hit::Kind::TabsRefresh, -1, 0, tabs_head_refresh_});
    }
    ui_.draw_line(pane.l, pane.t + 40.5f, pane.r, pane.t + 40.5f, t.stroke_divider, 1.0f);

    // Filter box inside the card.
    float y = pane.t + 40 + 10;
    tabs_filter_rect_ = Rect::xywh(pane.l + 12, y, pane.w() - 24, 32);
    bool ffocus = GetFocus() == edit_tabs_filter_;
    ui_.fill_rect(tabs_filter_rect_, t.fill_input_focus, 6);
    ui_.stroke_rect(tabs_filter_rect_, ffocus ? t.accent : t.stroke_card, ffocus ? 1.6f : 1.0f, 6);
    ui_.draw_icon("search", Rect{tabs_filter_rect_.l + 9, tabs_filter_rect_.t + 9, tabs_filter_rect_.l + 23, tabs_filter_rect_.t + 23},
                  t.text_secondary, 0.9f);
    if (!tabs_query_.empty()) {
        Rect clr = Rect::xywh(tabs_filter_rect_.r - 28, tabs_filter_rect_.t + 4, 24, 24);
        bool hot = clr.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(clr, t.fill_hover, 4);
        ui_.draw_icon("x", Rect{clr.l + 4, clr.t + 4, clr.r - 4, clr.b - 4}, t.text_secondary, 0.9f);
        hits_.push_back({Hit::Kind::TabsFilterClear, -1, 0, clr});
    }
    float list_top = tabs_filter_rect_.b + 6;

    // Bottom action bar inside the card.
    float bar_h = 48.0f;
    float bar_y = pane.b - bar_h;
    tabs_bar_rect_ = Rect{pane.l, bar_y, pane.r, bar_y + bar_h};
    ui_.draw_line(pane.l, bar_y + 0.5f, pane.r, bar_y + 0.5f, t.stroke_divider, 1.0f);
    list_left_ = pane.l + 6;
    list_right_ = pane.r - 14;
    list_top_ = list_top;
    list_bottom_ = bar_y - 6;
    list_bottom = list_bottom_;
    p_list();

    // Folder target combo.
    float ctl_y = bar_y + 8;
    {
        float label_w = ui_.measure_text(ws(tabs_target_), 12, FontWeight::Regular) + 38;
        float w = std::clamp(label_w, 150.0f, 300.0f);
        Rect r = Rect::xywh(pane.l + 12, ctl_y, w, 32);
        tabs_folder_rect_ = r;
        bool hot = r.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(r, hot ? t.fill_input_hover : t.fill_input, 6);
        ui_.stroke_rect(r, t.stroke_card, 1.0f, 6);
        ui_.draw_text(Rect{r.l + 11, r.t, r.r - 28, r.b}, ws(tabs_target_), 12, t.text, FontWeight::Regular,
                      TextAlign::Left, true);
        float cx = r.r - 18, cy = r.t + 16;
        ui_.draw_line(cx - 3.5f, cy - 1.5f, cx, cy + 2, t.text_secondary, 1.4f);
        ui_.draw_line(cx, cy + 2, cx + 3.5f, cy - 1.5f, t.text_secondary, 1.4f);
        if (!tabs_create_mode_) hits_.push_back({Hit::Kind::TabFolderSelect, -1, 0, r});
    }
    float bx = tabs_folder_rect_.r + 6;
    {
        Rect r = Rect::xywh(bx, ctl_y, 32, 32);
        tabs_create_btn_rect_ = r;
        bool hot = r.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(r, tabs_create_mode_ ? t.fill_selected : (hot ? t.fill_input_hover : t.fill_input), 6);
        ui_.stroke_rect(r, tabs_create_mode_ ? t.accent : t.stroke_card, tabs_create_mode_ ? 1.4f : 1.0f, 6);
        ui_.draw_icon("folder-plus", Rect{r.l + 8, r.t + 8, r.r - 8, r.b - 8},
                      tabs_create_mode_ ? t.accent_ink : t.text_secondary, 0.95f);
        hits_.push_back({Hit::Kind::TabCreateFolderToggle, -1, 0, r});
        bx += 38;
    }
    if (tabs_create_mode_) {
        Rect r = Rect::xywh(bx, ctl_y, 168, 32);
        tabs_new_rect_ = r;
        ui_.fill_rect(r, t.fill_input_focus, 6);
        ui_.stroke_rect(r, t.stroke_card, 1.0f, 6);
        bx += 174;
    } else {
        tabs_new_rect_ = Rect{};
    }

    // Right side: open button + primary save button.
    Rect open_btn = Rect::xywh(pane.r - 12 - 32, ctl_y, 32, 32);
    tabs_open_rect_ = open_btn;
    {
        bool hot = open_btn.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(open_btn, t.fill_hover, 6);
        ui_.draw_icon("external-link", Rect{open_btn.l + 8, open_btn.t + 8, open_btn.r - 8, open_btn.b - 8}, t.text_secondary, 0.95f);
        hits_.push_back({Hit::Kind::TabOpenBtn, -1, 0, open_btn});
    }
    std::wstring save_label = tabs_adding_ ? L"正在保存…" : L"收藏到 Edge";
    float save_w = ui_.measure_text(save_label, 12.5f, FontWeight::SemiBold) + 42;
    tabs_save_rect_ = Rect::xywh(open_btn.l - 8 - save_w, ctl_y, save_w, 32);
    {
        bool has_target = selected_ >= 0 && selected_ < (int)rows_.size() && rows_[selected_].kind == Row::Kind::Tab &&
                          !tabs_.tabs[rows_[selected_].tabIndex].url.empty();
        bool enabled = has_target && !tabs_adding_;
        Rect r = tabs_save_rect_;
        bool hot = enabled && r.contains(mouse_x_, mouse_y_);
        D2D1_COLOR_F bg = enabled ? (hot ? t.accent_hover : t.accent) : t.fill_input_disabled;
        ui_.fill_rect(r, bg, 6);
        if (!enabled) ui_.stroke_rect(r, t.stroke_card, 1.0f, 6);
        D2D1_COLOR_F fg = enabled ? t.accent_text : t.text_disabled;
        ui_.draw_icon("star", Rect{r.l + 11, r.t + 9, r.l + 25, r.t + 23}, fg, 0.95f, false);
        ui_.draw_text(Rect{r.l + 30, r.t, r.r - 8, r.b}, save_label, 12.5f, fg, FontWeight::SemiBold, TextAlign::Left, false);
        if (enabled) hits_.push_back({Hit::Kind::TabSaveBtn, -1, 0, r});
    }
}

// ---------------------------------------------------------------- theme flyout

void App::p_theme_popup() {
    const Theme& t = theme_;
    float W = win_w_;
    float pw = 300.0f;
    float px = std::clamp(theme_btn_rect_.r + 8 - pw, 8.0f, W - pw - 8);
    float py = kTitleH + 6;
    float inner_w = pw - 28;
    float panel_h = 14 + 16 + 6 + 32 + 14 + 16 + 6 + 24 + 14 + 16 + 6 + 24 + 8 + 24 + 14 + 16 + 4 + 30 + 14 + 18 + 14;
    Rect panel = Rect{px, py, px + pw, py + panel_h};
    theme_panel_rect_ = panel;
    hits_.push_back({Hit::Kind::ThemeBackdrop, -1, 0, Rect{0, 0, W, win_h_}});
    soft_shadow(ui_, panel, 12, t.dark);
    ui_.fill_rect(panel, t.surface_flyout, 12);
    ui_.stroke_rect(panel, t.stroke_card, 1.0f, 12);
    hits_.push_back({Hit::Kind::None, -1, 0, panel});

    float x = panel.l + 14;
    float cy = py + 14;
    auto section = [&](const std::wstring& label) {
        ui_.draw_text(Rect{x, cy, x + inner_w, cy + 16}, label, 11.5f, t.text_secondary, FontWeight::SemiBold,
                      TextAlign::Left, false);
        cy += 22;
    };

    // Appearance modes.
    section(L"外观");
    const char* mode_ids[3] = {"light", "dark", "system"};
    const wchar_t* mode_labels[3] = {L"浅色", L"深色", L"跟随系统"};
    const char* mode_icons[3] = {"sun", "moon", "monitor"};
    float mw = (inner_w - 12) / 3;
    for (int i = 0; i < 3; i++) {
        Rect r = Rect::xywh(x + i * (mw + 6), cy, mw, 32);
        theme_mode_rects_[i] = r;
        bool active = mode_ == mode_ids[i];
        bool hot = r.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(r, active ? t.fill_selected : (hot ? t.fill_hover : t.fill_input), 6);
        ui_.stroke_rect(r, active ? t.accent : t.stroke_card, active ? 1.5f : 1.0f, 6);
        D2D1_COLOR_F fg = active ? t.accent_ink : t.text_secondary;
        float tw = ui_.measure_text(mode_labels[i], 11.5f, active ? FontWeight::SemiBold : FontWeight::Regular);
        float total = 14 + 4 + tw;
        float bx = r.l + (r.w() - total) / 2;
        ui_.draw_icon(mode_icons[i], Rect{bx, r.t + 9, bx + 14, r.t + 23}, fg, 0.95f);
        ui_.draw_text(Rect{bx + 18, r.t, r.r, r.b}, mode_labels[i], 11.5f, fg,
                      active ? FontWeight::SemiBold : FontWeight::Regular, TextAlign::Left, false);
        hits_.push_back({Hit::Kind::ModeBtn, i, 0, r});
    }
    cy += 32 + 14;

    // Accent swatches.
    static const wchar_t* accent_names[kAccentCount] = {L"蓝", L"绿", L"紫", L"橙", L"玫红"};
    int selected_accent = 0;
    for (int i = 0; i < kAccentCount; i++) if (accent_ == kAccentIds[i]) selected_accent = i;
    ui_.draw_text(Rect{x, cy, x + inner_w, cy + 16}, L"强调色", 11.5f, t.text_secondary, FontWeight::SemiBold, TextAlign::Left, false);
    ui_.draw_text(Rect{x, cy, x + inner_w, cy + 16}, accent_names[selected_accent], 11.0f, t.text_secondary,
                  FontWeight::Regular, TextAlign::Right, false);
    cy += 22;
    for (int i = 0; i < kAccentCount; i++) {
        Rect r = Rect::xywh(x + i * 34, cy, 24, 24);
        theme_swatch_rects_[i] = r;
        float ccx = r.l + 12, ccy = r.t + 12;
        bool active = i == selected_accent;
        bool hot = r.contains(mouse_x_, mouse_y_);
        D2D1_COLOR_F sw = accent_for_id(kAccentIds[i]);
        if (hot && !active) ui_.stroke_rect(Rect{ccx - 12, ccy - 12, ccx + 12, ccy + 12}, t.stroke_divider, 1.5f, 12);
        ui_.fill_circle(ccx, ccy, 9, sw);
        if (active) {
            ui_.stroke_rect(Rect{ccx - 11.5f, ccy - 11.5f, ccx + 11.5f, ccy + 11.5f}, t.accent_ink, 2.0f, 11.5f);
            D2D1_COLOR_F ink = (0.2126f * sw.r + 0.7152f * sw.g + 0.0722f * sw.b) < 0.5f
                                   ? D2D1::ColorF(1, 1, 1, 1) : D2D1::ColorF(0, 0, 0, 1);
            ui_.draw_icon("check", Rect{ccx - 6, ccy - 6, ccx + 6, ccy + 6}, ink, 1.0f);
        }
        hits_.push_back({Hit::Kind::PaletteBtn, i, 0, r});
    }
    cy += 24 + 14;

    // Launcher switches: auto-hide after activation, launch at logon.
    section(L"启动器");
    auto switch_row = [&](const std::wstring& label, bool on, Hit::Kind kind) -> Rect {
        Rect row = Rect{x, cy, x + inner_w, cy + 24};
        ui_.draw_text(Rect{x, cy, x + inner_w - 52, cy + 24}, label, 12, t.text, FontWeight::Regular, TextAlign::Left,
                      false);
        Rect sw_rc = Rect::xywh(x + inner_w - 40, cy + 2, 40, 20);
        if (on) {
            ui_.fill_rect(sw_rc, t.accent, 10);
        } else {
            ui_.fill_rect(sw_rc, t.fill_input, 10);
            ui_.stroke_rect(sw_rc, t.stroke_input_bottom, 1.0f, 10);
        }
        float kx = on ? sw_rc.r - 10 : sw_rc.l + 10;
        ui_.fill_circle(kx, sw_rc.t + 10, 6.5f, on ? D2D1::ColorF(1, 1, 1, 1) : t.text_secondary);
        hits_.push_back({kind, -1, 0, row});
        return row;
    };
    theme_autohide_rect_ = switch_row(L"选中后自动收起窗口", auto_hide_, Hit::Kind::AutoHideBtn);
    cy += 24 + 8;
    theme_autostart_rect_ = switch_row(L"开机自动启动", autostart_enabled(), Hit::Kind::AutoStartBtn);
    cy += 24 + 14;

    // Jira base.
    ui_.draw_text(Rect{x, cy, x + inner_w, cy + 16}, L"Jira 地址", 11.5f, t.text_secondary, FontWeight::SemiBold,
                  TextAlign::Left, false);
    cy += 20;
    theme_jira_rect_ = Rect::xywh(x, cy, inner_w, 30);
    ui_.fill_rect(theme_jira_rect_, t.fill_input_focus, 6);
    bool jf = GetFocus() == edit_theme_jira_;
    ui_.stroke_rect(theme_jira_rect_, jf ? t.accent : t.stroke_card, jf ? 1.6f : 1.0f, 6);
    cy += 30 + 14;

    // Hotkey hint with a key cap.
    {
        std::wstring a = L"热键", b = L"Ctrl+Alt+Space", c = L"随时唤起";
        float aw = ui_.measure_text(a, 11.0f, FontWeight::Regular);
        float bw = ui_.measure_text(b, 10.5f, FontWeight::Regular);
        float cx = x;
        ui_.draw_text(Rect{cx, cy, cx + aw + 4, cy + 20}, a, 11.0f, t.text_secondary, FontWeight::Regular, TextAlign::Left, false);
        cx += aw + 6;
        Rect chip = Rect::xywh(cx, cy, bw + 14, 20);
        ui_.fill_rect(chip, t.fill_input, 4);
        ui_.stroke_rect(chip, t.stroke_card, 1.0f, 4);
        ui_.draw_text(chip, b, 10.5f, t.text, FontWeight::Regular, TextAlign::Center, false);
        cx = chip.r + 6;
        ui_.draw_text(Rect{cx, cy, x + inner_w, cy + 20}, c, 11.0f, t.text_secondary, FontWeight::Regular, TextAlign::Left, false);
    }
    theme_panel_bottom_ = panel.b;
}

// ---------------------------------------------------------------- shortcut help

void App::p_help_popup() {
    const Theme& t = theme_;
    float W = win_w_, H = win_h_;
    struct HelpRow { const wchar_t* keys; const wchar_t* desc; };
    static const HelpRow rows[] = {
        {L"Ctrl+K", L"聚焦搜索框（打开的页面视图聚焦过滤框）"},
        {L"↑ ↓  /  PgUp PgDn", L"移动选择 / 翻页"},
        {L"←  →", L"折叠或展开目录，跳转到父 / 子文件夹"},
        {L"Enter", L"打开所选项目（Shift+Enter 用默认浏览器）"},
        {L"Alt+1…9", L"打开当前列表第 1–9 项"},
        {L"Ctrl+C", L"复制所选书签链接或项目路径"},
        {L"Ctrl+D", L"收藏 / 取消收藏当前书签"},
        {L"Ctrl+N", L"新建书签"},
        {L"Ctrl+E", L"全部展开 / 折叠目录树"},
        {L"Ctrl+R", L"重新扫描当前视图"},
        {L"Ctrl+/", L"打开 / 关闭本快捷键面板"},
        {L"Ctrl+Alt+Space", L"全局唤起 / 隐藏窗口（托盘图标同样可切换）"},
        {L"Esc", L"关闭浮层 → 清空搜索 → 收起窗口"},
    };
    const int row_count = (int)(sizeof(rows) / sizeof(rows[0]));
    const float row_h = 28.0f;
    const float key_col = 150.0f;
    float pw = 468.0f;
    float ph = 52.0f + row_count * row_h + 40.0f;
    float px = (W - pw) / 2;
    float py = std::max(kTitleH + 12, (H - ph) / 2);
    Rect panel = Rect{px, py, px + pw, py + ph};
    hits_.push_back({Hit::Kind::HelpBackdrop, -1, 0, Rect{0, 0, W, H}});
    ui_.fill_rect(Rect{0, 0, W, H}, D2D1::ColorF(0.03f, 0.03f, 0.03f, t.dark ? 0.30f : 0.12f), 0);
    soft_shadow(ui_, panel, 12, t.dark, 1.1f);
    ui_.fill_rect(panel, t.surface_flyout, 12);
    ui_.stroke_rect(panel, t.stroke_card, 1.0f, 12);
    hits_.push_back({Hit::Kind::None, -1, 0, panel});
    float x = panel.l + 20;
    float inner_w = pw - 40;
    ui_.draw_icon("circle-help", Rect{panel.l + 18, panel.t + 16, panel.l + 36, panel.t + 34}, t.accent_ink, 0.95f);
    ui_.draw_text(Rect{panel.l + 44, panel.t + 14, panel.r - 20, panel.t + 36}, L"快捷键与快速操作", 14, t.text,
                  FontWeight::SemiBold, TextAlign::Left, false);
    ui_.draw_line(panel.l, panel.t + 46.5f, panel.r, panel.t + 46.5f, t.stroke_divider, 1.0f);
    float cy = panel.t + 54;
    for (int i = 0; i < row_count; i++) {
        std::wstring key = rows[i].keys;
        float kw = ui_.measure_text(key, 10.5f, FontWeight::SemiBold);
        Rect chip = Rect::xywh(x + key_col - kw - 16, cy + 3, kw + 16, 21);
        ui_.fill_rect(chip, t.fill_input, 4);
        ui_.stroke_rect(chip, t.stroke_card, 1.0f, 4);
        ui_.draw_text(chip, key, 10.5f, t.text, FontWeight::SemiBold, TextAlign::Center, false);
        ui_.draw_text(Rect{x + key_col + 14, cy, x + inner_w, cy + row_h}, rows[i].desc, 12.0f, t.text,
                      FontWeight::Regular, TextAlign::Left, true);
        cy += row_h;
    }
    ui_.draw_text(Rect{x, panel.b - 32, x + inner_w, panel.b - 12},
                  L"提示：托盘图标可切换窗口/退出；智能卡片下 Alt+1–3 执行卡片动作。", 11.0f, t.text_secondary,
                  FontWeight::Regular, TextAlign::Left, true);
}

// ---------------------------------------------------------------- folder popup

void App::p_folder_popup() {
    const Theme& t = theme_;
    if (folder_options_.empty()) {
        folder_popup_ = false;
        return;
    }
    float W = win_w_, H = win_h_;
    float opt_h = 30.0f;
    float max_label = 0;
    for (const FolderOption& o : folder_options_) max_label = std::max(max_label, ui_.measure_text(ws(o.label), 12, FontWeight::Regular));
    float pw = std::clamp(max_label + 48, 240.0f, 380.0f);
    float ph = std::min(240.0f, folder_options_.size() * opt_h + 8.0f);
    Rect anchor = dlg_.kind != DialogKind::None && dialog_folder_rect_.w() > 0 ? dialog_folder_rect_ : tabs_folder_rect_;
    float px = std::clamp(anchor.l, 8.0f, W - pw - 8);
    float py = anchor.b + 4;
    if (py + ph > H - 8) py = std::max(8.0f, anchor.t - ph - 4);
    folder_popup_rect_ = Rect{px, py, px + pw, py + ph};
    folder_popup_max_scroll_ = std::max(0.0f, folder_options_.size() * opt_h + 8.0f - ph);
    folder_popup_scroll_ = std::clamp(folder_popup_scroll_, 0.0f, folder_popup_max_scroll_);
    hits_.push_back({Hit::Kind::PopupBackdrop, -1, 0, Rect{0, 0, W, H}});
    soft_shadow(ui_, folder_popup_rect_, 8, t.dark, 0.9f);
    ui_.fill_rect(folder_popup_rect_, t.surface_flyout, 8);
    ui_.stroke_rect(folder_popup_rect_, t.stroke_card, 1.0f, 8);
    hits_.push_back({Hit::Kind::None, -1, 0, folder_popup_rect_});
    std::string current = (dlg_.kind == DialogKind::Add || dlg_.kind == DialogKind::Move) ? dlg_.folder : tabs_target_;
    ui_.push_clip(Rect{px + 1, py + 1, px + pw - 1, py + ph - 1});
    int first = (int)(folder_popup_scroll_ / opt_h);
    int visible = (int)(ph / opt_h) + 2;
    for (int i = first; i < (int)folder_options_.size() && i < first + visible; i++) {
        float oy = py + 4 + i * opt_h - folder_popup_scroll_;
        Rect r = Rect{px + 4, oy, px + pw - 4, oy + opt_h - 2};
        bool hot = r.contains(mouse_x_, mouse_y_);
        if (hot) ui_.fill_rect(r, t.fill_hover, 4);
        bool sel = folder_options_[i].label == current;
        ui_.draw_text(Rect{r.l + 10, r.t, r.r - 28, r.b}, ws(folder_options_[i].label), 12, sel ? t.accent_ink : t.text,
                      sel ? FontWeight::SemiBold : FontWeight::Regular, TextAlign::Left, true);
        if (sel) ui_.draw_icon("check", Rect{r.r - 24, r.t + 8, r.r - 10, r.t + 22}, t.accent_ink, 1.0f);
        hits_.push_back({Hit::Kind::PopupOption, i, 0, r});
    }
    ui_.pop_clip();
}

// ---------------------------------------------------------------- dialogs

void App::p_dialog() {
    const Theme& t = theme_;
    float W = win_w_, H = win_h_;
    float cw = 420.0f;
    float ch = 300.0f;
    switch (dlg_.kind) {
        case DialogKind::Add: ch = 384; break;
        case DialogKind::Edit: ch = 282; break;
        case DialogKind::Move: ch = 226; break;
        case DialogKind::Delete: ch = 250; break;
        case DialogKind::FolderCreate: ch = 222; break;
        case DialogKind::FolderRename: ch = 222; break;
        case DialogKind::FolderDelete: ch = 246; break;
        default: break;
    }
    float x = (W - cw) / 2, y = (H - ch) / 2;
    dialog_rect_ = Rect{x, y, x + cw, y + ch};
    hits_.push_back({Hit::Kind::DialogBackdrop, -1, 0, Rect{0, 0, W, H}});
    ui_.fill_rect(Rect{0, 0, W, H}, D2D1::ColorF(0.03f, 0.03f, 0.03f, t.dark ? 0.42f : 0.24f), 0);
    soft_shadow(ui_, dialog_rect_, 12, t.dark);
    ui_.fill_rect(dialog_rect_, t.surface_flyout, 12);
    ui_.stroke_rect(dialog_rect_, t.stroke_card, 1.0f, 12);
    hits_.push_back({Hit::Kind::None, -1, 0, dialog_rect_});

    std::wstring title;
    std::wstring primary_label = L"确定";
    bool danger = false;
    switch (dlg_.kind) {
        case DialogKind::Add: title = L"新建书签"; primary_label = L"添加"; break;
        case DialogKind::Edit: title = L"编辑书签"; primary_label = L"保存"; break;
        case DialogKind::Move: title = L"移动到文件夹"; primary_label = L"移动"; break;
        case DialogKind::Delete: title = L"删除书签"; primary_label = L"删除"; danger = true; break;
        case DialogKind::FolderCreate: title = L"新建子文件夹"; primary_label = L"创建"; break;
        case DialogKind::FolderRename: title = L"重命名文件夹"; primary_label = L"重命名"; break;
        case DialogKind::FolderDelete: title = L"删除文件夹"; primary_label = L"删除文件夹"; danger = true; break;
        default: break;
    }
    float fx = x + 20;
    float fw = cw - 40;
    float cy = y + 18;
    ui_.draw_text(Rect{fx, cy, fx + fw, cy + 26}, title, 16, t.text, FontWeight::SemiBold, TextAlign::Left, false);
    cy += 40;

    dialog_field1_rect_ = Rect{};
    dialog_field2_rect_ = Rect{};
    dialog_field_new_rect_ = Rect{};
    dialog_folder_rect_ = Rect{};

    auto label = [&](const std::wstring& s) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 16}, s, 11.5f, t.text_secondary, FontWeight::Regular, TextAlign::Left, false);
        cy += 18;
    };
    auto box = [&](bool focused, bool hoverable, bool folder_style, const std::string& value) -> Rect {
        Rect r = Rect{fx, cy, fx + fw, cy + 34};
        bool hot = hoverable && r.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(r, folder_style ? (hot ? t.fill_input_hover : t.fill_input) : t.fill_input_focus, 6);
        D2D1_COLOR_F stroke = focused ? t.accent : (hot && folder_style ? t.stroke_input_bottom : t.stroke_card);
        ui_.stroke_rect(r, stroke, focused ? 1.6f : 1.0f, 6);
        if (folder_style) {
            ui_.draw_text(Rect{r.l + 11, r.t, r.r - 28, r.b}, ws(value), 12.5f, t.text, FontWeight::Regular,
                          TextAlign::Left, true);
            float cx = r.r - 18, cym = r.t + 17;
            ui_.draw_line(cx - 3.5f, cym - 1.5f, cx, cym + 2, t.text_secondary, 1.4f);
            ui_.draw_line(cx, cym + 2, cx + 3.5f, cym - 1.5f, t.text_secondary, 1.4f);
        }
        cy += 34 + 8;
        return r;
    };

    if (dlg_.kind == DialogKind::Add) {
        label(L"标题");
        dialog_field1_rect_ = box(GetFocus() == edit_dlg1_, true, false, dlg_.title);
        label(L"网址");
        dialog_field2_rect_ = box(GetFocus() == edit_dlg2_, true, false, dlg_.url);
        label(L"收藏到");
        dialog_folder_rect_ = box(false, true, true, dlg_.folder);
        hits_.push_back({Hit::Kind::DialogFolderSelect, -1, 0, dialog_folder_rect_});
        label(L"同时新建子文件夹（可选）");
        dialog_field_new_rect_ = box(GetFocus() == edit_dlg_new_, true, false, dlg_.newFolder);
    } else if (dlg_.kind == DialogKind::Edit) {
        label(L"标题");
        dialog_field1_rect_ = box(GetFocus() == edit_dlg1_, true, false, dlg_.title);
        label(L"网址");
        dialog_field2_rect_ = box(GetFocus() == edit_dlg2_, true, false, dlg_.url);
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 18}, ws("当前位于 " + dlg_.folder), 11.5f, t.text_secondary,
                      FontWeight::Regular, TextAlign::Left, true);
        cy += 20;
    } else if (dlg_.kind == DialogKind::Move) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 22}, ws(dlg_.title), 13, t.text, FontWeight::SemiBold, TextAlign::Left, true);
        cy += 26;
        label(L"目标文件夹");
        dialog_folder_rect_ = box(false, true, true, dlg_.folder);
        hits_.push_back({Hit::Kind::DialogFolderSelect, -1, 0, dialog_folder_rect_});
    } else if (dlg_.kind == DialogKind::Delete) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 24}, ws("确定删除「" + dlg_.title + "」吗？"), 13, t.text, FontWeight::SemiBold,
                      TextAlign::Left, true);
        cy += 30;
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 20}, ws(dlg_.url), 11.5f, t.text_secondary, FontWeight::Regular,
                      TextAlign::Left, true, true, true);
        cy += 26;
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 20}, L"删除前会自动备份到 %APPDATA%\\Lumen\\backups。", 11.5f,
                      t.text_secondary, FontWeight::Regular, TextAlign::Left, true);
        cy += 24;
    } else if (dlg_.kind == DialogKind::FolderCreate || dlg_.kind == DialogKind::FolderRename) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 20}, ws(dlg_.folderKey), 12, t.text_secondary, FontWeight::Regular,
                      TextAlign::Left, true);
        cy += 26;
        label(dlg_.kind == DialogKind::FolderCreate ? L"子文件夹名称" : L"新的文件夹名称");
        dialog_field1_rect_ = box(GetFocus() == edit_dlg1_, true, false, dlg_.name);
    } else if (dlg_.kind == DialogKind::FolderDelete) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 20}, L"文件夹内的所有书签会一并删除，删除前会自动备份。", 11.5f,
                      t.text_secondary, FontWeight::Regular, TextAlign::Left, true);
        cy += 26;
        label(ws("输入「" + dlg_.title + "」以确认删除"));
        dialog_field1_rect_ = box(GetFocus() == edit_dlg1_, true, false, dlg_.name);
    }

    if (!dlg_.error.empty()) {
        ui_.draw_text(Rect{fx, cy, fx + fw, cy + 18}, ws(dlg_.error), 11.5f, t.danger_ink, FontWeight::Regular,
                      TextAlign::Left, true);
    }

    // Buttons row.
    float by = y + ch - 20 - 32;
    float pw_btn = ui_.measure_text(primary_label, 12.5f, FontWeight::SemiBold) + 34;
    dialog_primary_rect_ = Rect::xywh(x + cw - 20 - pw_btn, by, pw_btn, 32);
    dialog_cancel_rect_ = Rect::xywh(dialog_primary_rect_.l - 10 - 72, by, 72, 32);
    {
        Rect r = dialog_cancel_rect_;
        bool hot = r.contains(mouse_x_, mouse_y_);
        ui_.fill_rect(r, hot ? t.fill_input_hover : t.fill_input, 6);
        ui_.stroke_rect(r, t.stroke_card, 1.0f, 6);
        ui_.draw_text(r, L"取消", 12.5f, t.text, FontWeight::Regular, TextAlign::Center, false);
        if (!dlg_.busy) hits_.push_back({Hit::Kind::DialogCancel, -1, 0, r});
    }
    {
        Rect r = dialog_primary_rect_;
        bool enabled = !dlg_.busy;
        bool hot = enabled && r.contains(mouse_x_, mouse_y_);
        D2D1_COLOR_F bg = danger ? (hot ? t.danger_hover : t.danger) : (hot ? t.accent_hover : t.accent);
        if (!enabled) bg = with_alpha(bg, 0.45);
        ui_.fill_rect(r, bg, 6);
        ui_.draw_text(r, primary_label, 12.5f, enabled ? t.accent_text : t.text_disabled, FontWeight::SemiBold,
                      TextAlign::Center, false);
        if (enabled) hits_.push_back({Hit::Kind::DialogPrimary, -1, 0, r});
    }
}

void App::p_toast() {
    if (toast_.empty()) return;
    if (now_ms() > toast_until_) {
        toast_.clear();
        return;
    }
    const Theme& t = theme_;
    std::wstring text = ws(toast_);
    float tw = ui_.measure_text(text, 12, FontWeight::Regular) + 32;
    Rect r = Rect::xywh((win_w_ - tw) / 2, win_h_ - 58, tw, 32);
    soft_shadow(ui_, r, 8, t.dark, 0.8f);
    ui_.fill_rect(r, t.surface_flyout, 8);
    ui_.stroke_rect(r, t.stroke_card, 1.0f, 8);
    ui_.fill_rect(Rect{r.l + 8, r.t + 10, r.l + 11, r.b - 10}, t.accent, 1.5f);
    ui_.draw_text(Rect{r.l + 16, r.t, r.r - 8, r.b}, text, 12, t.text, FontWeight::Regular, TextAlign::Center, true);
}

// ---------------------------------------------------------------- paint entry

void App::p_paint() {
    if (!ui_.begin()) return;
    hits_.clear();
    const Theme& t = theme_;
    float W = win_w_, H = win_h_;

    // Everything below the title strip shares one sheet (Pulse's surface_sheet).
    ui_.fill_rect(Rect{0, 0, W, H}, t.surface_sheet, 0);
    p_titlebar();
    p_sidebar();
    float meta_bottom = kTitleH;
    p_header(meta_bottom);
    float content_top = meta_bottom;
    float content_bottom = H - kStatusH;
    bool interactive = dlg_.kind == DialogKind::None && !theme_popup_ && !folder_popup_ && !help_popup_;

    if (nav_ == Nav::Tabs) {
        float holder = content_bottom - 8;
        p_tabs_panel(content_top, holder, holder);
    } else {
        Rect pane = {kSidebarW + 12, content_top, W - 12, content_bottom - 8};
        pane_rect_ = pane;
        ui_.fill_rect(pane, t.surface_card, 8);
        ui_.stroke_rect(pane, t.stroke_card, 1.0f, 8);
        const bool searching = !trim(query_).empty();
        const bool tree_view = is_tree_nav(nav_) && !searching;
        std::wstring title = pane_title(nav_, searching);
        ui_.draw_text(Rect{pane.l + 14, pane.t, pane.l + 220, pane.t + 40}, title, 13, t.text, FontWeight::SemiBold,
                      TextAlign::Left, false);
        float hx = pane.r - 14;
        if (tree_view) {
            std::wstring lbl = all_expanded() ? L"全部折叠" : L"全部展开";
            float tw = ui_.measure_text(lbl, 11.5f, FontWeight::Regular);
            Rect br = Rect::xywh(hx - tw - 26, pane.t + 7, tw + 26, 26);
            bool hot = interactive && br.contains(mouse_x_, mouse_y_);
            if (hot) ui_.fill_rect(br, t.fill_hover, 4);
            ui_.draw_icon("chevrons-up-down", Rect{br.l + 6, br.t + 6, br.l + 20, br.t + 20}, t.text_secondary, 0.9f);
            ui_.draw_text(Rect{br.l + 23, br.t, br.r - 4, br.b}, lbl, 11.5f, t.text_secondary, FontWeight::Regular,
                          TextAlign::Left, false);
            hits_.push_back({Hit::Kind::ExpandAllBtn, -1, 0, br});
            meta_expand_rect_ = br;
            hx = br.l - 10;
        }
        std::string count = std::to_string(rows_.size()) + (tree_view ? " 行" : " 项");
        ui_.draw_text(Rect{pane.l + 150, pane.t, hx, pane.t + 40}, ws(count), 11.5f, t.text_secondary,
                      FontWeight::Regular, TextAlign::Right, false);
        ui_.draw_line(pane.l, pane.t + 40.5f, pane.r, pane.t + 40.5f, t.stroke_divider, 1.0f);
        list_left_ = pane.l + 6;
        list_right_ = pane.r - 14;
        list_top_ = pane.t + 44;
        list_bottom_ = pane.b - 6;
        p_list();
    }
    p_statusbar();
    if (dlg_.kind != DialogKind::None) p_dialog();
    if (theme_popup_ && dlg_.kind == DialogKind::None) p_theme_popup();
    if (folder_popup_) p_folder_popup();
    if (help_popup_) p_help_popup();
    p_toast();

    // ---- Native EDIT children follow the layout computed above ----
    bool modal = dlg_.kind != DialogKind::None;
    // Search box.
    {
        bool visible = nav_ != Nav::Tabs && !modal && !theme_popup_ && !folder_popup_ && !help_popup_;
        float right_pad = query_.empty() ? 60.0f : 32.0f;
        Rect inner = {search_box_rect_.l + 34, search_box_rect_.t + 5, search_box_rect_.r - right_pad, search_box_rect_.b - 5};
        place_edit(edit_search_, inner, visible, L"搜索书签、文件夹或网址…", query_);
    }
    // Tabs filter.
    {
        bool visible = nav_ == Nav::Tabs && !modal && !theme_popup_ && !folder_popup_ && !help_popup_;
        float right_pad = tabs_query_.empty() ? 10.0f : 34.0f;
        Rect inner = {tabs_filter_rect_.l + 30, tabs_filter_rect_.t + 5, tabs_filter_rect_.r - right_pad, tabs_filter_rect_.b - 5};
        place_edit(edit_tabs_filter_, inner, visible, L"在打开的标签页里过滤标题或网址…", tabs_query_);
    }
    // Tabs new-folder field.
    {
        bool visible = nav_ == Nav::Tabs && tabs_create_mode_ && !modal && !theme_popup_ && !folder_popup_ && !help_popup_;
        Rect inner = {tabs_new_rect_.l + 8, tabs_new_rect_.t + 5, tabs_new_rect_.r - 8, tabs_new_rect_.b - 5};
        place_edit(edit_tabs_new_, inner, visible, L"新文件夹名称", tabs_new_folder_);
    }
    // Theme popup Jira field.
    {
        bool visible = theme_popup_ && !modal;
        Rect inner = {theme_jira_rect_.l + 9, theme_jira_rect_.t + 5, theme_jira_rect_.r - 9, theme_jira_rect_.b - 5};
        place_edit(edit_theme_jira_, inner, visible, L"http://jira/browse/", jira_field_);
    }
    // Dialog fields (hidden while the folder picker popup is layered above).
    {
        bool open = modal && !folder_popup_ && !help_popup_;
        bool add = dlg_.kind == DialogKind::Add;
        bool edit = dlg_.kind == DialogKind::Edit;
        bool folder_single = dlg_.kind == DialogKind::FolderCreate || dlg_.kind == DialogKind::FolderRename || dlg_.kind == DialogKind::FolderDelete;
        bool show1 = open && (add || edit || folder_single);
        bool show2 = open && (add || edit);
        bool show_new = open && add;
        Rect in1 = {dialog_field1_rect_.l + 10, dialog_field1_rect_.t + 7, dialog_field1_rect_.r - 10, dialog_field1_rect_.b - 7};
        Rect in2 = {dialog_field2_rect_.l + 10, dialog_field2_rect_.t + 7, dialog_field2_rect_.r - 10, dialog_field2_rect_.b - 7};
        Rect in_new = {dialog_field_new_rect_.l + 10, dialog_field_new_rect_.t + 7, dialog_field_new_rect_.r - 10, dialog_field_new_rect_.b - 7};
        std::wstring ph1 = L"书签名称";
        std::string val1 = dlg_.title;
        if (folder_single) {
            val1 = dlg_.name;
            if (dlg_.kind == DialogKind::FolderCreate) ph1 = L"例如：设计资料";
            else ph1 = ws(dlg_.title);
        }
        place_edit(edit_dlg1_, in1, show1, ph1, val1);
        place_edit(edit_dlg2_, in2, show2, L"https://…", dlg_.url);
        place_edit(edit_dlg_new_, in_new, show_new, L"留空则直接放进上方文件夹", dlg_.newFolder);
    }
    ui_.end();
}
