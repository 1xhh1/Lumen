mod bookmarks;
mod open;
mod page;
mod vscode;

use bookmarks::Snapshot;
use page::{AddResult, EdgeTabs};
use std::path::PathBuf;
use vscode::VscodeSnapshot;

#[tauri::command]
fn scan_bookmarks() -> Snapshot {
    bookmarks::scan_cached()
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
fn add_bookmark(url: String, title: String, folder_path: Vec<String>, profile: String) -> AddResult {
    page::add_bookmark(&url, &title, &folder_path, &profile)
}

#[tauri::command]
fn export_bookmarks() -> Result<String, String> {
    bookmarks::export_html()
}

#[tauri::command]
fn vscode_recent() -> VscodeSnapshot {
    vscode::recent()
}

#[tauri::command]
fn vscode_open(uri: String, kind: String) -> Result<(), String> {
    vscode::open(&uri, &kind)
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
