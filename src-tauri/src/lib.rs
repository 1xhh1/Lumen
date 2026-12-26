mod actions;
mod bookmarks;
mod notes;
mod open;
mod page;
mod vscode;
mod winc;

use actions::SshHost;
use bookmarks::Snapshot;
use notes::NotesSnapshot;
use page::{AddResult, EdgeTabs};
use std::path::PathBuf;
use tauri::{Emitter, Manager};
use vscode::VscodeSnapshot;
use winc::WincSnapshot;

// Blocking work is pushed onto the blocking pool: a synchronous Tauri command
// runs on the UI thread and would stall repaints (and the sidebar highlight).
#[tauri::command]
async fn scan_bookmarks() -> Snapshot {
    tauri::async_runtime::spawn_blocking(bookmarks::scan_cached)
        .await
        .unwrap_or_default()
}

/// Just the mtime/size fingerprint, so the UI can poll without pulling the
/// whole bookmark index across IPC every few seconds.
#[tauri::command]
async fn bookmarks_revision() -> u64 {
    tauri::async_runtime::spawn_blocking(bookmarks::current_revision)
        .await
        .unwrap_or(0)
}

#[tauri::command]
fn open_bookmark(url: String, profile: String, mode: String) -> Result<(), String> {
    open::open_url(&url, &profile, &mode)
}

#[tauri::command]
fn open_bookmarks_folder() -> Result<(), String> {
    let dir = bookmarks::edge_user_data_dir().ok_or_else(|| "未找到 Edge 用户数据目录".to_string())?;
    let target: PathBuf = dir;
    open::open_folder(&target)
}

#[tauri::command]
fn edge_available() -> bool {
    bookmarks::edge_exe_path().is_some()
}

#[tauri::command]
fn edge_running() -> bool {
    page::is_edge_running()
}

/// Every tab open in Edge. UI Automation is a blocking COM call, so keep it off
/// the async workers.
#[tauri::command]
async fn edge_tabs() -> EdgeTabs {
    tauri::async_runtime::spawn_blocking(page::edge_tabs)
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn add_bookmark(
    url: String,
    title: String,
    folder_path: Vec<String>,
    profile: String,
) -> AddResult {
    // Writes a backup and sleeps ~1s to verify; must never run on the UI thread.
    tauri::async_runtime::spawn_blocking(move || page::add_bookmark(&url, &title, &folder_path, &profile))
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn export_bookmarks() -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(bookmarks::export_html)
        .await
        .unwrap_or_else(|err| Err(format!("导出线程失败：{err}")))
}

/// Branch names come from `.git/HEAD` (file reads, ~100 ms for ~100 projects).
#[tauri::command]
async fn vscode_recent(force: Option<bool>) -> VscodeSnapshot {
    let force = force.unwrap_or(false);
    tauri::async_runtime::spawn_blocking(move || vscode::recent_cached(force))
        .await
        .unwrap_or_default()
}

/// Dirty counts spawn `git status` per repo (~5 s total), so the UI fetches
/// them after the list is already visible and patches them in.
#[tauri::command]
async fn vscode_dirty() -> VscodeSnapshot {
    tauri::async_runtime::spawn_blocking(|| {
        let snapshot = vscode::recent_cached(false);
        vscode::with_git(snapshot)
    })
    .await
    .unwrap_or_default()
}

#[tauri::command]
async fn vscode_open(uri: String, kind: String) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || vscode::open(&uri, &kind))
        .await
        .unwrap_or_else(|err| Err(format!("启动线程失败：{err}")))
}

/// Winc projects: recent folders merged from state.json, branches from
/// `.git/HEAD` (plain file reads, same fast path as the VS Code scan).
#[tauri::command]
async fn winc_recent(force: Option<bool>) -> WincSnapshot {
    let force = force.unwrap_or(false);
    tauri::async_runtime::spawn_blocking(move || winc::recent_cached(force))
        .await
        .unwrap_or_default()
}

/// Dirty counts spawn `git status` per repo, so the UI fetches them after the
/// Winc list is already visible and patches them in.
#[tauri::command]
async fn winc_dirty() -> WincSnapshot {
    tauri::async_runtime::spawn_blocking(|| {
        let snapshot = winc::recent_cached(false);
        winc::with_git(snapshot)
    })
    .await
    .unwrap_or_default()
}

#[tauri::command]
async fn winc_open(path: String) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || winc::open(&path))
        .await
        .unwrap_or_else(|err| Err(format!("启动线程失败：{err}")))
}

/// Hiding through the window plugin needed capability wiring and could fail
/// silently; a dedicated command is deterministic.
#[tauri::command]
fn hide_window(app: tauri::AppHandle) {
    if let Some(window) = app.get_webview_window("main") {
        let _ = window.hide();
    }
}

// ---- quick notes -----------------------------------------------------------
// Small file, but it sits on the same disk as everything else: parse and write
// on the blocking pool so a slow disk never stalls the sidebar highlight.

/// Pinned-first, newest-edit-first ordering happens here so the UI stays dumb.
#[tauri::command]
async fn notes_list() -> NotesSnapshot {
    tauri::async_runtime::spawn_blocking(|| notes::sorted(notes::load_cached()))
        .await
        .unwrap_or_default()
}

/// Cheap fingerprint of notes.json for idle polling; never parses the file.
#[tauri::command]
async fn notes_revision() -> u64 {
    tauri::async_runtime::spawn_blocking(notes::current_revision)
        .await
        .unwrap_or(0)
}

#[tauri::command]
async fn notes_add(content: String) -> NotesSnapshot {
    tauri::async_runtime::spawn_blocking(move || notes::sorted(notes::add(&content)))
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn notes_update(id: String, content: String) -> NotesSnapshot {
    tauri::async_runtime::spawn_blocking(move || notes::sorted(notes::update(&id, &content)))
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn notes_toggle_pin(id: String) -> NotesSnapshot {
    tauri::async_runtime::spawn_blocking(move || notes::sorted(notes::toggle_pin(&id)))
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn notes_delete(id: String) -> NotesSnapshot {
    tauri::async_runtime::spawn_blocking(move || notes::sorted(notes::delete(&id)))
        .await
        .unwrap_or_default()
}

/// Returns the note text for the UI to place on the clipboard (the clipboard
/// plugin is not part of this build).
#[tauri::command]
async fn notes_copy(id: String) -> String {
    tauri::async_runtime::spawn_blocking(move || notes::copy_text(&id))
        .await
        .unwrap_or_default()
}

/// Opens a local folder/file: "explorer" | "vscode" | "terminal" | "reveal".
#[tauri::command]
async fn open_path(path: String, mode: String) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || actions::open_path(&path, &mode))
        .await
        .unwrap_or_else(|err| Err(format!("启动线程失败：{err}")))
}

#[tauri::command]
async fn ssh_hosts() -> Vec<SshHost> {
    tauri::async_runtime::spawn_blocking(actions::ssh_hosts)
        .await
        .unwrap_or_default()
}

/// Opens an SSH target in a terminal, or as a VS Code remote window.
#[tauri::command]
async fn ssh_open(host: String, mode: String) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || actions::ssh_open(&host, &mode))
        .await
        .unwrap_or_else(|err| Err(format!("启动线程失败：{err}")))
}

/// Exposed for the `--dump-bookmarks` CLI flag in `main.rs`.
pub fn dump_bookmarks() -> Snapshot {
    bookmarks::scan_cached()
}

/// Exposed for the `--dump-vscode` CLI flag in `main.rs`.
pub fn dump_vscode() -> VscodeSnapshot {
    vscode::recent()
}

/// Exposed for the `--dump-vscode-git` CLI flag in `main.rs`.
pub fn with_git(snapshot: VscodeSnapshot) -> VscodeSnapshot {
    vscode::with_git(snapshot)
}

/// Exposed for the `--open-vscode` CLI flag in `main.rs`.
pub fn open_vscode(uri: &str, kind: &str) -> Result<(), String> {
    vscode::open(uri, kind)
}

/// Exposed for the `--dump-notes` CLI flag in `main.rs`.
pub fn dump_notes() -> NotesSnapshot {
    notes::dump()
}

/// Exposed for the `--dump-winc` CLI flag in `main.rs`.
pub fn dump_winc() -> WincSnapshot {
    winc::recent()
}

/// Exposed for the `--dump-winc-git` CLI flag in `main.rs`.
pub fn with_winc_git(snapshot: WincSnapshot) -> WincSnapshot {
    winc::with_git(snapshot)
}

/// Exposed for the `--open-winc` CLI flag in `main.rs`.
pub fn open_winc(path: &str) -> Result<(), String> {
    winc::open(path)
}

/// Summon/dismiss key. Registered from Rust so it works without the window
/// having focus, which is the whole point of a launcher.
const HOTKEY: &str = "CommandOrControl+Alt+Space";

#[cfg(windows)]
mod win32 {
    extern "system" {
        pub fn GetForegroundWindow() -> isize;
        pub fn SetForegroundWindow(hwnd: isize) -> i32;
        pub fn SetFocus(hwnd: isize) -> isize;
        pub fn GetFocus() -> isize;
        pub fn GetWindowThreadProcessId(hwnd: isize, pid: *mut u32) -> u32;
        pub fn GetCurrentProcessId() -> u32;
        pub fn GetCurrentThreadId() -> u32;
        pub fn AttachThreadInput(attach: u32, to: u32, attach_flag: i32) -> i32;
        pub fn SetWindowPos(hwnd: isize, after: isize, x: i32, y: i32, cx: i32, cy: i32, flags: u32) -> i32;
        pub fn EnumChildWindows(
            parent: isize,
            callback: Option<extern "system" fn(isize, isize) -> i32>,
            param: isize,
        ) -> i32;
        pub fn GetClassNameW(hwnd: isize, buffer: *mut u16, capacity: i32) -> i32;
        pub fn keybd_event(key: u8, scan: u8, flags: u32, extra: usize);
        /// Undocumented but stable: what Alt-Tab itself uses, not subject to the
        /// foreground lock that blocks SetForegroundWindow for background apps.
        pub fn SwitchToThisWindow(hwnd: isize, alt_tab: i32);
    }

    pub const HWND_TOPMOST: isize = -1;
    pub const HWND_NOTOPMOST: isize = -2;
    pub const SWP_NOMOVE: u32 = 0x0002;
    pub const SWP_NOSIZE: u32 = 0x0001;
}

/// WebView2 splits input across three child windows: "WRY_WEBVIEW", the
/// controller (`Chrome_WidgetWin_0`, same process) and the renderer
/// (`Chrome_RenderWidgetHostHWND`, WebView2 process). `SetFocus` is only legal
/// for windows owned by the calling thread, so the controller comes first.
#[cfg(windows)]
fn find_focus_target(parent: isize) -> Option<isize> {
    struct Search {
        own_pid: u32,
        controller: Option<isize>,
        renderer: Option<isize>,
    }
    extern "system" fn visit(child: isize, param: isize) -> i32 {
        let search = unsafe { &mut *(param as *mut Search) };
        let mut buffer = [0u16; 128];
        let len = unsafe { win32::GetClassNameW(child, buffer.as_mut_ptr(), buffer.len() as i32) };
        if len <= 0 {
            return 1;
        }
        let class = String::from_utf16_lossy(&buffer[..len as usize]);
        if class.starts_with("Chrome_WidgetWin") {
            let mut pid = 0u32;
            unsafe { win32::GetWindowThreadProcessId(child, &mut pid) };
            if pid == search.own_pid {
                search.controller = Some(child);
                return 0;
            }
        }
        if class.contains("RenderWidgetHost") {
            search.renderer = Some(child);
        }
        1
    }

    let mut search = Search {
        own_pid: unsafe { win32::GetCurrentProcessId() },
        controller: None,
        renderer: None,
    };
    unsafe {
        win32::EnumChildWindows(
            parent,
            Some(visit),
            &mut search as *mut Search as isize,
        );
    }
    search.controller.or(search.renderer)
}

/// Summoning from a global shortcut happens while another window is foreground,
/// and Windows refuses focus changes from background processes. Attaching to the
/// foreground thread (plus a topmost bounce) is what actually moves keyboard
/// focus into the webview, so typing works without clicking first.
#[cfg(windows)]
fn focus_webview(hwnd: isize) {
    unsafe {
        let foreground = win32::GetForegroundWindow();
        let mut foreground_pid = 0u32;
        let foreground_thread = win32::GetWindowThreadProcessId(foreground, &mut foreground_pid);
        let ours = win32::GetCurrentThreadId();
        let attached = foreground_thread != 0
            && foreground_thread != ours
            && win32::AttachThreadInput(foreground_thread, ours, 1) != 0;

        // Windows refuses foreground changes from background processes unless the
        // current input queue just saw an ALT event; this is the standard unlock.
        win32::keybd_event(0x12, 0, 0, 0);
        win32::keybd_event(0x12, 0, 0x0002, 0);

        win32::SetWindowPos(
            hwnd,
            win32::HWND_TOPMOST,
            0,
            0,
            0,
            0,
            win32::SWP_NOMOVE | win32::SWP_NOSIZE,
        );
        win32::SwitchToThisWindow(hwnd, 1);
        win32::SetForegroundWindow(hwnd);
        win32::SetWindowPos(
            hwnd,
            win32::HWND_NOTOPMOST,
            0,
            0,
            0,
            0,
            win32::SWP_NOMOVE | win32::SWP_NOSIZE,
        );

        if let Some(host) = find_focus_target(hwnd) {
            // The renderer lives in the WebView2 process; SetFocus only works
            // when the calling thread shares its input queue.
            let mut host_pid = 0u32;
            let host_thread = win32::GetWindowThreadProcessId(host, &mut host_pid);
            let attached_host = host_thread != 0
                && host_thread != ours
                && win32::AttachThreadInput(ours, host_thread, 1) != 0;
            win32::SetFocus(host);
            if attached_host {
                win32::AttachThreadInput(ours, host_thread, 0);
            }
        }

        if attached {
            win32::AttachThreadInput(foreground_thread, ours, 0);
        }
    }
}

/// `is_focused()` can lag behind the real Win32 foreground window, which made
/// the hotkey occasionally re-show instead of hiding. Compare handles instead.
fn window_is_foreground(window: &tauri::WebviewWindow) -> bool {
    #[cfg(windows)]
    {
        if let Ok(hwnd) = window.hwnd() {
            return unsafe { win32::GetForegroundWindow() } == hwnd.0 as isize;
        }
    }
    window.is_focused().unwrap_or(false)
}

fn toggle_window(app: &tauri::AppHandle) {
    let Some(window) = app.get_webview_window("main") else {
        return;
    };
    if window_is_foreground(&window) {
        let _ = window.hide();
        return;
    }
    let _ = window.show();
    let _ = window.unminimize();
    let _ = window.set_focus();
    #[cfg(windows)]
    if let Ok(hwnd) = window.hwnd() {
        focus_webview(hwnd.0 as isize);
    }
    // Let the UI clear the previous query and focus the search box.
    let _ = window.emit("lumen://shown", ());
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .plugin(
            tauri_plugin_global_shortcut::Builder::new()
                .with_handler(|app, _shortcut, event| {
                    if event.state() == tauri_plugin_global_shortcut::ShortcutState::Pressed {
                        // Window and focus operations must run on the UI thread;
                        // from the shortcut thread Windows silently refuses focus.
                        let handle = app.clone();
                        let _ = app.run_on_main_thread(move || toggle_window(&handle));
                    }
                })
                .build(),
        )
        .setup(|app| {
            use tauri_plugin_global_shortcut::GlobalShortcutExt;
            if let Err(err) = app.global_shortcut().register(HOTKEY) {
                eprintln!("global hotkey registration failed: {err}");
            }
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            scan_bookmarks,
            bookmarks_revision,
            open_bookmark,
            open_bookmarks_folder,
            edge_available,
            edge_running,
            edge_tabs,
            add_bookmark,
            export_bookmarks,
            vscode_recent,
            vscode_dirty,
            vscode_open,
            winc_recent,
            winc_dirty,
            winc_open,
            hide_window,
            open_path,
            ssh_hosts,
            ssh_open,
            notes_list,
            notes_revision,
            notes_add,
            notes_update,
            notes_toggle_pin,
            notes_delete,
            notes_copy
        ])
        .run(tauri::generate_context!())
        .expect("error while running tauri application");
}
