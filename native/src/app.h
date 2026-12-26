#pragma once
#include <windows.h>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "data.h"
#include "theme.h"
#include "ui.h"

enum class Nav {
    All, BookmarkBar, Other, Synced, WorkspacesV2, Starred, Recent, Duplicates, Tabs,
    Vscode, VscodeRemote, VscodeWorkspace, Winc
};

enum class DialogKind { None, Add, Edit, Move, Delete, FolderCreate, FolderRename, FolderDelete };

struct DetectedAction {
    std::string id, label, hint;
};
struct Detected {
    std::string kind, badge, title, subtitle;
    std::string raw, target; // raw input for host-ssh, resolved url/path for the primary action
    std::vector<DetectedAction> actions;
};
struct RecentEntry {
    std::string url;
    int64_t ts = 0;
};

// Custom messages posted by background workers (payloads are heap objects).
constexpr UINT WM_APP_TABS_READY = WM_APP + 1;
constexpr UINT WM_APP_PROJECTS_READY = WM_APP + 2;
constexpr UINT WM_APP_DIRTY_READY = WM_APP + 3;
constexpr UINT WM_APP_TABS_SAVED = WM_APP + 4;
struct SaveMsg {
    std::string message;
    bool verified = false;
    bool reset_create = false;
};
struct TabsMsg {
    EdgeTabsResult result;
    bool edge_up = false;
};
struct ProjectsMsg {
    ProjectSnapshot vscode, winc;
};
struct DirtyMsg {
    std::vector<ProjectEntry> vscode, winc;
};

struct FolderNode {
    std::string key, name;
    int depth = 0;
    std::vector<FolderNode> folders;
    std::vector<int> bookmarks; // indices into snapshot.bookmarks
    int total = 0;
    std::vector<std::string> parts;
};

struct FolderOption {
    std::string label;
    std::vector<std::string> parts;
};

struct Row {
    enum class Kind { Folder, Bookmark, Action, Project, Tab } kind = Kind::Bookmark;
    // folder
    std::string key, name;
    int depth = 0;
    int total = 0;
    bool expanded = false;
    std::vector<std::string> parts;
    // bookmark
    int bookmarkIndex = -1;
    std::vector<int> titleMatches, pathMatches;
    // project
    int projectIndex = -1;
    bool projectWinc = false;
    // action
    Detected detected;
    // tab
    int tabIndex = -1;
    float height = 54;
};

struct Hit {
    enum class Kind {
        None, Nav, OpenFolder, SearchClear, ModeEdge, ModeDefault, ExpandAllBtn, NewBookmarkBtn,
        ExportBtn, RefreshBtn, Row, RowAction, ActionPrimary, ActionAlt, StarBtn, EditBtn, MoveBtn, DeleteBtn,
        FolderAddBookmark, NewSubfolderBtn, RenameFolderBtn, DeleteFolderBtn,
        ThemeBtn, ThemeBackdrop, PaletteBtn, ModeBtn, AutoHideBtn, WinMin, WinMax, WinClose, TitleDrag,
        TabsRefresh, TabsFilterClear, TabAction, TabFolderSelect, TabCreateFolderToggle, TabSaveBtn, TabOpenBtn,
        PopupBackdrop, PopupOption, DialogBackdrop, DialogFolderSelect, DialogFolderOption, DialogCancel,
        DialogPrimary, ScrollTrack, ScrollThumb, DialogFocusField, HelpBtn, HelpBackdrop, AutoStartBtn
    } kind = Kind::None;
    int index = -1;
    int sub = 0;
    Rect rc;
};

struct DialogState {
    DialogKind kind = DialogKind::None;
    std::string bookmarkId, bookmarkProfile, folderKey;
    std::string title, url, folder, newFolder, name;
    std::string error;
    bool busy = false;
};

class App {
public:
    App();
    void attach(HWND hwnd);
    void shutdown();
    void on_size(int width_px, int height_px, float dpi);
    void on_dpi_changed(float dpi);
    void paint();

    // Input
    void on_mouse_move(float x, float y);
    void on_leave();
    void on_click(float x, float y, bool doubleClick);
    void on_mouse_up();
    void on_wheel(int delta);
    void on_key(int vk, bool ctrl, bool shift, bool alt);
    void on_edit_key(HWND edit, int vk, bool ctrl, bool shift, bool alt);
    bool on_edit_key_handle(HWND edit, int vk, bool ctrl, bool shift, bool alt);
    WNDPROC edit_prev_proc_get() const;
    void before_subclass_key();
    void build_tree_all();
    void on_edit_change(HWND edit);
    void on_edit_focus(HWND edit);
    void on_hotkey_summon();
    void on_activate();
    void on_visibility(bool visible);
    void on_timer(UINT_PTR id);
    void on_settings_changed();

    // Worker results (take ownership)
    void on_tabs_ready(EdgeTabsResult* result, bool edge_up);
    void on_projects_ready(ProjectSnapshot* vscode, ProjectSnapshot* winc);
    void on_dirty_ready(std::vector<ProjectEntry>* vscode, std::vector<ProjectEntry>* winc);
    void on_tabs_saved(SaveMsg* msg);
    void invalidate();
    bool autostart_state() const;
    void toggle_autostart();
    void open_bookmarks_folder();
    bool copy_selected();

    bool is_dark() const;
    COLORREF edit_bg_color() const;
    COLORREF edit_text_color() const;
    HBRUSH edit_brush();
    const Theme& theme() const { return theme_; }
    void refresh_theme();
    Ui& ui() { return ui_; }
    HWND hwnd() const { return hwnd_; }

private:
    HWND hwnd_ = nullptr;
    Ui ui_;
    Theme theme_;

    // ---- data
    Snapshot snapshot_;
    std::vector<SshHost> ssh_hosts_;
    std::vector<ProjectEntry> vscode_entries_, winc_entries_;
    bool vscode_installed_ = true, winc_installed_ = true;
    bool vscode_loaded_ = false, winc_loaded_ = false;
    bool vscode_fetching_ = false, winc_fetching_ = false;
    EdgeTabsResult tabs_;
    bool tabs_loaded_ = false, tabs_loading_ = false;
    bool edge_up_ = false;
    int64_t tabs_last_scan_ = 0;
    std::string tabs_query_;
    std::string tabs_target_ = "收藏夹栏";
    bool tabs_create_mode_ = false;
    std::string tabs_new_folder_;
    bool tabs_adding_ = false;
    std::string tabs_message_; // transient status under the panel

    // ---- settings (persisted)
    std::string accent_ = "blue";
    std::string mode_ = "system";
    bool auto_hide_ = true;
    std::string jira_base_raw_;
    std::string open_mode_ = "edge";
    std::set<std::string> favorites_;
    std::vector<RecentEntry> recent_;
    std::set<std::string> expanded_;
    bool expanded_ready_ = false;
    std::string jira_field_;

    // ---- view state
    Nav nav_ = Nav::All;
    std::string query_;
    int selected_ = 0;
    float scroll_y_ = 0;
    float scroll_target_ = 0;
    float mouse_x_ = -1, mouse_y_ = -1;
    bool mouse_inside_ = false;
    bool dragging_scroll_ = false;
    float drag_offset_ = 0;
    std::vector<Row> rows_;
    std::vector<FolderNode> tree_roots_;  // current nav tree
    std::vector<FolderNode> all_tree_;    // whole library
    std::vector<FolderOption> folder_options_;
    std::vector<int> pool_;               // bookmark indices for the current nav
    std::vector<Row> flat_rows_;          // current flat list (bookmark views)
    std::optional<Detected> detected_;
    std::vector<Hit> hits_;

    // ---- layout results from last paint
    float win_w_ = 1060, win_h_ = 720;
    float list_top_ = 0, list_bottom_ = 0, list_left_ = 0, list_right_ = 0;
    std::vector<float> row_offsets_;
    float content_height_ = 0;
    Rect scroll_thumb_{};
    bool scroll_thumb_valid_ = false;
    float scroll_max_ = 0;
    float scroll_view_h_ = 0;
    float folder_popup_max_scroll_ = 0;
    Rect tabs_filter_rect_{};
    Rect tabs_new_rect_{};
    std::map<HWND, std::wstring> cues_;
    WNDPROC edit_prev_proc_ = nullptr;

    // ---- dialogs & popups
    DialogState dlg_;
    bool theme_popup_ = false;
    bool folder_popup_ = false;
    Rect folder_popup_rect_{};
    float folder_popup_scroll_ = 0;
    std::string toast_;
    int64_t toast_until_ = 0;
    int64_t tabs_retry_at_ = 0;

    // ---- native child edits
    HWND edit_search_ = nullptr;
    HWND edit_tabs_filter_ = nullptr;
    HWND edit_theme_jira_ = nullptr;
    HWND edit_dlg1_ = nullptr;
    HWND edit_dlg2_ = nullptr;
    HWND edit_dlg_new_ = nullptr;
    HWND edit_tabs_new_ = nullptr;
    HFONT edit_font_ = nullptr;
    HBRUSH edit_brush_ = nullptr;
    COLORREF edit_brush_color_ = 0xFFFFFFFF;
    struct Placement {
        Rect rc{};
        bool visible = false;
        bool valid = false;
    };
    std::map<HWND, Placement> placements_;
    bool suppress_edit_ = false;

    // ---- methods (app.cpp)
    void load_settings();
    void save_settings();
    void create_edits();
    void apply_edit_font();
    void place_edit(HWND edit, const Rect& rc, bool visible, const std::wstring& placeholder, const std::string& text);
    void sync_edit_text(HWND edit, const std::string& text);
    void focus_search(bool select_all);

    void rebuild_all();
    void rebuild_rows();
    std::vector<int> compute_pool() const;
    void build_tree(const std::vector<int>& indices, bool strip_root, std::vector<FolderNode>& out) const;
    void flatten_tree(const std::vector<FolderNode>& nodes, std::vector<Row>& out) const;
    void collect_folder_options(const std::vector<FolderNode>& nodes, std::vector<FolderOption>& out) const;
    bool folder_expanded(const std::string& key) const { return expanded_.count(key) > 0; }
    void toggle_folder(const std::string& key);
    void expand_all();
    void collapse_all();
    void reset_expansion();
    bool all_expanded() const;
    void jump_to_folder(const std::string& key);
    std::string folder_key_of(const Bookmark& b) const;
    int folder_count() const;

    void recompute_detected();
    std::string jira_base() const;
    void run_action(int index);
    void run_detected_by_id(const std::string& id);

    void select_nav(Nav nav);
    void move_selection(int delta);
    void ensure_selected_visible();
    void expand_or_down();
    void collapse_or_up();
    void on_escape();
    void hide_window();
    std::string default_profile() const;
    std::string preferred_folder() const;
    void open_row(const Row& row, bool force_default, bool double_click);
    void on_project_action(const ProjectEntry& entry, const std::string& action);
    void push_recent(const std::string& url);
    void toggle_star(const Bookmark* bookmark);
    void maybe_hide();
    void show_toast(const std::string& message);

    // data refresh
    void start_projects_worker(bool force = true);
    void start_tabs_worker(bool force = true);
    void ensure_tabs_loaded();
    void refresh_current();
    void ensure_expansion_ready();

    // bookmark/folder dialogs
    void open_add_dialog(const std::string& folder_label);
    void open_edit_dialog(const Bookmark& b);
    void open_move_dialog(const Bookmark& b);
    void open_delete_dialog(const Bookmark& b);
    void open_folder_dialog(const std::string& key, const std::vector<std::string>& parts, DialogKind kind, const std::string& name);
    void close_dialog();
    void submit_dialog();
    void apply_mutation(const MutateResult& result);
    void select_folder_option(const std::string& label);
    std::vector<std::string> parts_of(const std::string& label) const;

    // tabs actions
    void tabs_refresh(bool force);
    void tabs_open_selected();
    void tabs_copy_selected();
    void tabs_save_selected();
    void tabs_toggle_create_mode();

    // input helpers
    bool handle_global_key(int vk, bool ctrl, bool shift, bool alt, bool from_search);
    const Hit* hit_at(float x, float y) const;
    void handle_hit(const Hit& hit, bool double_click);
    void handle_global_key(int vk, bool ctrl, bool shift, bool alt, bool from_edit, bool from_search);

    // painting (render.cpp)
    void p_paint();
    void p_titlebar();
    void p_sidebar();
    void p_header(float& meta_bottom);
    void p_list();
    void p_row(int index, const Row& row, const Rect& rc);
    void p_row_folder(const Row& row, const Rect& rc, bool hovered);
    void p_row_bookmark(const Row& row, const Rect& rc, bool hovered);
    void p_row_project(const Row& row, const Rect& rc, bool hovered);
    void p_row_action(const Row& row, const Rect& rc, bool hovered);
    void p_row_tab(const Row& row, const Rect& rc, bool hovered);
    void p_tabs_panel(float top, float bottom, float& list_bottom);
    void p_statusbar();
    void p_theme_popup();
    void p_help_popup();
    void p_folder_popup();
    void p_dialog();
    void p_toast();
    void p_empty(const Rect& list_rect);
    void p_scrollbar();
    void p_vscode_logo(const Rect& box);
    void p_winc_logo(const Rect& box);

    Rect meta_new_rect_{}, meta_export_rect_{}, meta_refresh_rect_{}, meta_expand_rect_{};
    Rect search_box_rect_{};
    Rect seg_edge_rect_{}, seg_default_rect_{};
    Rect theme_btn_rect_{};
    Rect help_btn_rect_{};
    Rect win_min_rect_, win_max_rect_, win_close_rect_;
    Rect title_drag_rect_;
    Rect tabs_head_refresh_{};
    Rect tabs_folder_rect_{}, tabs_create_btn_rect_, tabs_save_rect_, tabs_open_rect_;
    Rect tabs_bar_rect_{};
    Rect tabs_panel_rect_{};
    Rect pane_rect_{};
    Rect sidebar_open_folder_rect_{};
    Rect dialog_rect_{};
    Rect dialog_cancel_rect_, dialog_primary_rect_, dialog_folder_rect_;
    Rect dialog_field1_rect_, dialog_field2_rect_, dialog_field_new_rect_;
    Rect theme_panel_rect_{};
    Rect theme_swatch_rects_[kAccentCount];
    Rect theme_mode_rects_[3];
    Rect theme_autohide_rect_;
    Rect theme_autostart_rect_;
    Rect theme_jira_rect_;
    bool help_popup_ = false;
    float theme_panel_bottom_ = 0;
    bool search_focused_last_ = false;

    friend struct RenderAccess;
};
