mod bookmarks;
mod open;
mod page;
mod vscode;

use bookmarks::Snapshot;
use page::{AddResult, EdgeTabs};
use std::path::PathBuf;
use vscode::VscodeSnapshot;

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

#[tauri::command]
async fn vscode_recent(force: Option<bool>) -> VscodeSnapshot {
    let force = force.unwrap_or(false);
    tauri::async_runtime::spawn_blocking(move || vscode::recent_cached(force))
        .await
        .unwrap_or_default()
}

#[tauri::command]
async fn vscode_open(uri: String, kind: String) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || vscode::open(&uri, &kind))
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

/// Exposed for the `--open-vscode` CLI flag in `main.rs`.
pub fn open_vscode(uri: &str, kind: &str) -> Result<(), String> {
    vscode::open(uri, kind)
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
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
            vscode_open
        ])
        .run(tauri::generate_context!())
        .expect("error while running tauri application");
}
