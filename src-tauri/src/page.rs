use serde::Serialize;
use serde_json::Value;
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::bookmarks::edge_user_data_dir;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

/// Chrome/Edge stores timestamps as microseconds since 1601-01-01.
const CHROME_EPOCH_OFFSET_MS: u64 = 11_644_473_600_000;

const SCRIPT: &str = include_str!("../scripts/edge_tabs.ps1");

const ROOT_KEYS: [(&str, &str); 4] = [
    ("收藏夹栏", "bookmark_bar"),
    ("其他收藏夹", "other"),
    ("移动设备书签", "synced"),
    ("工作区", "workspaces_v2"),
];

/// Suffixes Edge appends to tab titles when memory saver or tab sleep kicks in.
const TAB_TITLE_MARKERS: [&str; 8] = [
    " - 内存使用率",
    " - 已丢弃",
    " - 睡眠",
    " - 已静音",
    " - 正在播放",
    " - 音频",
    " - 已固定",
    " - 阅读器",
];

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct TabInfo {
    pub title: String,
    pub url: String,
    pub active: bool,
    pub window: String,
    /// "Edge", "Chrome", ... so the UI can tell windows apart.
    pub browser: String,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct EdgeTabs {
    pub ok: bool,
    pub reason: String,
    pub tabs: Vec<TabInfo>,
    pub profile_label: String,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct AddResult {
    pub ok: bool,
    pub message: String,
    pub folder: String,
    pub url: String,
    /// False when Edge rewrote the file right after our write (running instance).
    pub verified: bool,
    pub backup: String,
}

fn hidden(cmd: &mut Command) -> &mut Command {
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd
}

// ---------------------------------------------------------------- tab listing

/// Runs the UIA helper, then fills in background-tab URLs from history.
pub fn edge_tabs() -> EdgeTabs {
    let mut last = read_tabs_once();
    for _ in 0..2 {
        if last.ok || last.reason == "no-edge-window" {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(350));
        last = read_tabs_once();
    }
    last
}

fn read_tabs_once() -> EdgeTabs {
    let out_path = std::env::temp_dir().join(format!("lumen-tabs-{}.json", std::process::id()));
    let _ = fs::remove_file(&out_path);

    let encoded = encode_command(SCRIPT);
    let mut cmd = Command::new("powershell.exe");
    cmd.args(["-NoProfile", "-NonInteractive", "-EncodedCommand", &encoded]);
    // -EncodedCommand cannot carry script arguments, so hand the path over by env.
    cmd.env("MANGOBOOK_PAGE_OUT", &out_path);

    // Never let a wedged helper freeze the UI.
    let Ok(mut child) = hidden(&mut cmd).spawn() else {
        return EdgeTabs {
            reason: "spawn-failed".into(),
            ..Default::default()
        };
    };
    let deadline = std::time::Instant::now() + std::time::Duration::from_secs(10);
    loop {
        match child.try_wait() {
            Ok(Some(_)) => break,
            Ok(None) => {
                if std::time::Instant::now() >= deadline {
                    let _ = child.kill();
                    let _ = child.wait();
                    break;
                }
                std::thread::sleep(std::time::Duration::from_millis(40));
            }
            Err(_) => break,
        }
    }

    let parsed = fs::read_to_string(&out_path)
        .ok()
        .and_then(|raw| serde_json::from_str::<Value>(&raw).ok());
    let _ = fs::remove_file(&out_path);

    let Some(json) = parsed else {
        return EdgeTabs {
            reason: "helper-failed".into(),
            ..Default::default()
        };
    };
    if !json.get("ok").and_then(Value::as_bool).unwrap_or(false) {
        return EdgeTabs {
            reason: json
                .get("reason")
                .and_then(Value::as_str)
                .unwrap_or("unknown")
                .to_string(),
            ..Default::default()
        };
    }

    let history = edge_user_data_dir()
        .map(|dir| history_titles(&dir))
        .unwrap_or_default();

    let mut tabs: Vec<TabInfo> = Vec::new();
    let mut foreground_window = String::new();

    if let Some(windows) = json.get("windows").and_then(Value::as_array) {
        for window in windows {
            let browser = window
                .get("browser")
                .and_then(Value::as_str)
                .unwrap_or("")
                .to_string();
            let window_title = window
                .get("title")
                .and_then(Value::as_str)
                .unwrap_or("")
                .to_string();
            let is_foreground = window
                .get("foreground")
                .and_then(Value::as_bool)
                .unwrap_or(false);
            let active_url = normalize_url(
                window
                    .get("activeUrl")
                    .and_then(Value::as_str)
                    .unwrap_or(""),
            );
            if is_foreground {
                foreground_window = window_title.clone();
            }

            if let Some(list) = window.get("tabs").and_then(Value::as_array) {
                for raw in list {
                    let title = clean_tab_title(
                        raw.get("title").and_then(Value::as_str).unwrap_or(""),
                    );
                    let active = raw.get("selected").and_then(Value::as_bool).unwrap_or(false);
                    // The address bar is only accurate for the selected tab.
                    let url = if active && !active_url.is_empty() {
                        active_url.clone()
                    } else {
                        lookup_url(&history, &title)
                    };
                    tabs.push(TabInfo {
                        title,
                        url,
                        active,
                        window: window_title.clone(),
                        browser: browser.clone(),
                    });
                }
            }
        }
    }

    if tabs.is_empty() {
        return EdgeTabs {
            reason: "no-tabs".into(),
            ..Default::default()
        };
    }

    // Foreground window first, active tab first inside each window.
    tabs.sort_by(|a, b| {
        let rank = |tab: &TabInfo| {
            let mut value = 0;
            if !foreground_window.is_empty() && tab.window == foreground_window {
                value += 2;
            }
            if tab.active {
                value += 1;
            }
            2 - value
        };
        rank(a).cmp(&rank(b))
    });

    EdgeTabs {
        ok: true,
        reason: String::new(),
        tabs,
        profile_label: json
            .get("profileLabel")
            .and_then(Value::as_str)
            .unwrap_or("")
            .to_string(),
    }
}

/// Chromium strips the memory-saver annotations from the real title.
fn clean_tab_title(raw: &str) -> String {
    let mut text = clean(raw);
    loop {
        let lower = text.to_lowercase();
        let mut cut: Option<usize> = None;
        for marker in TAB_TITLE_MARKERS {
            if let Some(pos) = lower.rfind(marker) {
                if text.is_char_boundary(pos) {
                    cut = Some(pos);
                    break;
                }
            }
        }
        let Some(pos) = cut else { break };
        text.truncate(pos);
        text = text.trim_end().to_string();
    }
    text
}

/// Maps a history title to its most recent URL.
fn lookup_url(index: &HashMap<String, String>, title: &str) -> String {
    let key = normalize_title(title);
    if key.is_empty() {
        return String::new();
    }
    index.get(&key).cloned().unwrap_or_default()
}

fn normalize_title(title: &str) -> String {
    clean(title)
        .to_lowercase()
        .split_whitespace()
        .collect::<Vec<_>>()
        .join(" ")
}

/// Copies the (locked) history database aside and reads title → url.
fn history_titles(user_data: &Path) -> HashMap<String, String> {
    let mut out = HashMap::new();
    let profile = user_data.join("Default");
    let source = profile.join("History");
    if !source.is_file() {
        return out;
    }
    let stamp = format!("{}-{}", std::process::id(), now_millis());
    let copy = std::env::temp_dir().join(format!("lumen-history-{stamp}.db"));
    if fs::copy(&source, &copy).is_err() {
        return out;
    }
    // WAL sidecars hold the newest visits; copying them lets SQLite replay.
    let wal_copy = copy.with_extension("db-wal");
    let shm_copy = copy.with_extension("db-shm");
    for (side, dest) in [
        (profile.join("History-wal"), &wal_copy),
        (profile.join("History-shm"), &shm_copy),
    ] {
        if side.is_file() {
            let _ = fs::copy(&side, dest);
        }
    }

    if let Ok(conn) = rusqlite::Connection::open(&copy) {
        if let Ok(mut stmt) = conn.prepare(
            "SELECT title, url FROM urls WHERE title <> '' ORDER BY last_visit_time DESC LIMIT 20000",
        ) {
            if let Ok(rows) = stmt.query_map([], |row| {
                Ok((row.get::<_, String>(0)?, row.get::<_, String>(1)?))
            }) {
                for (title, url) in rows.flatten() {
                    // Newest first, so only keep the first mapping per title.
                    out.entry(normalize_title(&title)).or_insert(url);
                }
            }
        }
    }

    let _ = fs::remove_file(&copy);
    let _ = fs::remove_file(&wal_copy);
    let _ = fs::remove_file(&shm_copy);
    out
}

pub fn is_edge_running() -> bool {
    let mut cmd = Command::new("tasklist.exe");
    cmd.args(["/FI", "IMAGENAME eq msedge.exe", "/NH"]);
    hidden(&mut cmd)
        .output()
        .map(|out| String::from_utf8_lossy(&out.stdout).to_ascii_lowercase().contains("msedge.exe"))
        .unwrap_or(false)
}

// ------------------------------------------------------------------- helpers

/// PowerShell -EncodedCommand expects base64 of UTF-16LE.
fn encode_command(script: &str) -> String {
    const TABLE: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut utf16 = Vec::with_capacity(script.len() * 2);
    for unit in script.encode_utf16() {
        utf16.extend_from_slice(&unit.to_le_bytes());
    }
    let mut out = String::with_capacity(utf16.len() * 4 / 3 + 4);
    for chunk in utf16.chunks(3) {
        let b0 = chunk[0] as u32;
        let b1 = *chunk.get(1).unwrap_or(&0) as u32;
        let b2 = *chunk.get(2).unwrap_or(&0) as u32;
        let triple = (b0 << 16) | (b1 << 8) | b2;
        out.push(TABLE[(triple >> 18) as usize & 63] as char);
        out.push(TABLE[(triple >> 12) as usize & 63] as char);
        out.push(if chunk.len() > 1 { TABLE[(triple >> 6) as usize & 63] as char } else { '=' });
        out.push(if chunk.len() > 2 { TABLE[triple as usize & 63] as char } else { '=' });
    }
    out
}

/// Edge's omnibox often reports a bare host (`192.168.1.10:8080/x`). Bookmark
/// entries need a scheme, and intranet hosts are usually plain http.
fn normalize_url(raw: &str) -> String {
    let url = clean(raw);
    if url.is_empty() {
        return url;
    }
    let lower = url.to_ascii_lowercase();
    if ["http://", "https://", "file://", "edge://", "about:", "ftp://"]
        .iter()
        .any(|prefix| lower.starts_with(prefix))
    {
        return url;
    }

    let host_port = url.split('/').next().unwrap_or("");
    let host = host_port.split(':').next().unwrap_or("");
    let looks_like_ip = !host.is_empty()
        && host.chars().all(|ch| ch.is_ascii_digit() || ch == '.')
        && host.contains('.');
    let is_local = looks_like_ip || host.eq_ignore_ascii_case("localhost") || !host.contains('.');

    if is_local {
        format!("http://{url}")
    } else {
        format!("https://{url}")
    }
}

/// Edge injects zero-width characters into some accessible names.
fn clean(text: &str) -> String {
    text.chars()
        .filter(|ch| *ch != '\u{200b}' && *ch != '\u{200c}' && *ch != '\u{feff}')
        .collect::<String>()
        .trim()
        .to_string()
}

fn chrome_time_now() -> String {
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as u64)
        .unwrap_or_default();
    ((now + CHROME_EPOCH_OFFSET_MS) * 1000).to_string()
}

fn now_millis() -> u128 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis())
        .unwrap_or_default()
}

/// Deterministic-enough v4-looking GUID without pulling in a random crate.
fn new_guid() -> String {
    let seed = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_nanos() as u64)
        .unwrap_or(1)
        ^ (std::process::id() as u64).rotate_left(32);
    let mut state = seed | 1;
    let mut next = || {
        state ^= state >> 12;
        state ^= state << 25;
        state ^= state >> 27;
        state.wrapping_mul(0x2545_F491_4F6C_DD1D)
    };
    let a = next();
    let b = next();
    let hex = format!("{a:016x}{b:016x}");
    format!(
        "{}-{}-4{}-a{}-{}",
        &hex[0..8],
        &hex[8..12],
        &hex[13..16],
        &hex[17..20],
        &hex[20..32]
    )
}

// --------------------------------------------------------------- bookmark I/O

fn max_id(node: &Value, max: &mut u64) {
    if let Some(id) = node.get("id").and_then(Value::as_str).and_then(|s| s.parse::<u64>().ok()) {
        *max = (*max).max(id);
    }
    if let Some(children) = node.get("children").and_then(Value::as_array) {
        for child in children {
            max_id(child, max);
        }
    }
}

fn collect_urls(node: &Value, folder: &str, out: &mut Vec<(String, String)>) {
    if node.get("type").and_then(Value::as_str) == Some("url") {
        let url = node.get("url").and_then(Value::as_str).unwrap_or("").to_string();
        let title = node.get("name").and_then(Value::as_str).unwrap_or("").to_string();
        out.push((folder.to_string(), format!("{url}\u{1}{title}")));
        return;
    }
    let name = node.get("name").and_then(Value::as_str).unwrap_or("");
    let next = if name.is_empty() {
        folder.to_string()
    } else if folder.is_empty() {
        name.to_string()
    } else {
        format!("{folder} / {name}")
    };
    if let Some(children) = node.get("children").and_then(Value::as_array) {
        for child in children {
            collect_urls(child, &next, out);
        }
    }
}

/// Index path to a folder, resolved by name from the root downwards.
fn folder_path(root: &Value, parts: &[String]) -> Result<Vec<usize>, String> {
    let mut path = Vec::new();
    let mut current = root;
    for part in parts {
        let children = current
            .get("children")
            .and_then(Value::as_array)
            .ok_or_else(|| format!("「{part}」的父级没有子节点"))?;
        let index = children
            .iter()
            .position(|child| {
                child.get("type").and_then(Value::as_str) == Some("folder")
                    && child.get("name").and_then(Value::as_str) == Some(part.as_str())
            })
            .ok_or_else(|| format!("找不到文件夹「{part}」"))?;
        path.push(index);
        current = &children[index];
    }
    Ok(path)
}

/// Walks an index path to the node it points at.
fn node_at_mut<'a>(node: &'a mut Value, path: &[usize]) -> Option<&'a mut Value> {
    let Some((&head, tail)) = path.split_first() else {
        return Some(node);
    };
    let children = node.get_mut("children")?.as_array_mut()?;
    let child = children.get_mut(head)?;
    node_at_mut(child, tail)
}

pub fn add_bookmark(url: &str, title: &str, folder_parts: &[String], profile: &str) -> AddResult {
    let normalized = normalize_url(url);
    let trimmed = normalized.as_str();
    if !(trimmed.starts_with("http://") || trimmed.starts_with("https://")) {
        return AddResult {
            ok: false,
            message: "只支持 http/https 链接".into(),
            ..Default::default()
        };
    }

    let Some(user_data) = edge_user_data_dir() else {
        return AddResult {
            ok: false,
            message: "未找到 Edge 用户数据目录".into(),
            ..Default::default()
        };
    };

    let profile_dir = if profile.is_empty() { "Default" } else { profile };
    let file = user_data.join(profile_dir).join("Bookmarks");
    let Ok(bytes) = fs::read(&file) else {
        return AddResult {
            ok: false,
            message: format!("无法读取 {}", file.display()),
            ..Default::default()
        };
    };
    let Ok(mut json) = serde_json::from_slice::<Value>(&bytes) else {
        return AddResult {
            ok: false,
            message: "书签文件无法解析".into(),
            ..Default::default()
        };
    };

    // Map the friendly root label to Edge's internal key.
    let (root_key, rest) = match folder_parts.split_first() {
        Some((label, rest)) => match ROOT_KEYS.iter().find(|(name, _)| name == label) {
            Some((_, key)) => (*key, rest),
            None => ("bookmark_bar", folder_parts),
        },
        None => ("bookmark_bar", &[][..]),
    };

    // The highest id must be known before the tree is borrowed mutably.
    let mut highest = 0u64;
    if let Some(roots) = json.get("roots").and_then(Value::as_object) {
        for (_, value) in roots {
            max_id(value, &mut highest);
        }
    }

    let Some(roots) = json.get_mut("roots").and_then(Value::as_object_mut) else {
        return AddResult {
            ok: false,
            message: "书签文件缺少 roots".into(),
            ..Default::default()
        };
    };
    let Some(root) = roots.get_mut(root_key) else {
        return AddResult {
            ok: false,
            message: format!("找不到根节点 {root_key}"),
            ..Default::default()
        };
    };

    let mut folder_label = ROOT_KEYS
        .iter()
        .find(|(_, key)| *key == root_key)
        .map(|(label, _)| *label)
        .unwrap_or("收藏夹栏")
        .to_string();
    for part in rest {
        folder_label.push_str(" / ");
        folder_label.push_str(part);
    }

    let path = match folder_path(root, rest) {
        Ok(path) => path,
        Err(message) => {
            return AddResult {
                ok: false,
                message,
                ..Default::default()
            }
        }
    };
    let Some(folder) = node_at_mut(root, &path) else {
        return AddResult {
            ok: false,
            message: "文件夹结构异常".into(),
            ..Default::default()
        };
    };

    // Skip exact duplicates inside this folder.
    let exists = folder
        .get("children")
        .and_then(Value::as_array)
        .map(|children| {
            children.iter().any(|child| {
                child.get("type").and_then(Value::as_str) == Some("url")
                    && child
                        .get("url")
                        .and_then(Value::as_str)
                        .map(|u| u.trim().trim_end_matches('/') == trimmed.trim_end_matches('/'))
                        .unwrap_or(false)
            })
        })
        .unwrap_or(false);
    if exists {
        return AddResult {
            ok: true,
            message: format!("该链接已在「{folder_label}」中"),
            folder: folder_label,
            url: trimmed.to_string(),
            verified: true,
            backup: String::new(),
        };
    }

    let guid = new_guid();
    let node_json = serde_json::json!({
        "date_added": chrome_time_now(),
        "date_last_used": "0",
        "guid": guid,
        "id": (highest + 1).to_string(),
        "name": if title.trim().is_empty() { trimmed.to_string() } else { title.trim().to_string() },
        "type": "url",
        "url": trimmed,
    });

    let modified = chrome_time_now();
    if let Some(list) = folder.get_mut("children").and_then(Value::as_array_mut) {
        list.push(node_json);
    } else if let Some(object) = folder.as_object_mut() {
        object.insert("children".into(), Value::Array(vec![node_json]));
    }
    if let Some(object) = folder.as_object_mut() {
        object.insert("date_modified".into(), Value::String(modified));
    }

    // A fresh checksum is not required: Edge reloads and recomputes it itself
    // (verified against a throwaway profile). Keep the old value untouched.
    let backup_dir = backup_dir();
    let backup_path = backup_dir.join(format!("Bookmarks-{}.json", now_millis()));
    let _ = fs::create_dir_all(&backup_dir);
    let _ = fs::write(&backup_path, &bytes);

    let serialized = match serde_json::to_vec(&json) {
        Ok(bytes) => bytes,
        Err(err) => {
            return AddResult {
                ok: false,
                message: format!("序列化失败：{err}"),
                ..Default::default()
            }
        }
    };
    let tmp = file.with_extension("lumen-tmp");
    if let Err(err) = fs::write(&tmp, &serialized) {
        return AddResult {
            ok: false,
            message: format!("写入失败：{err}"),
            ..Default::default()
        };
    }
    if let Err(err) = fs::rename(&tmp, &file) {
        let _ = fs::remove_file(&tmp);
        return AddResult {
            ok: false,
            message: format!("替换书签文件失败：{err}"),
            ..Default::default()
        };
    }

    // Edge rewrites the file on its own schedule; confirm the node survived.
    std::thread::sleep(std::time::Duration::from_millis(900));
    let verified = fs::read(&file)
        .ok()
        .and_then(|raw| serde_json::from_slice::<Value>(&raw).ok())
        .map(|fresh| {
            let mut urls = Vec::new();
            if let Some(roots) = fresh.get("roots").and_then(Value::as_object) {
                for (_, root) in roots {
                    collect_urls(root, "", &mut urls);
                }
            }
            urls.iter()
                .any(|(_, payload)| payload.split('\u{1}').next() == Some(trimmed))
        })
        .unwrap_or(false);

    AddResult {
        ok: true,
        message: if verified {
            format!("已收藏到「{folder_label}」")
        } else {
            format!("已写入「{folder_label}」，但 Edge 已覆盖文件；请重启 Edge 后重试")
        },
        folder: folder_label,
        url: trimmed.to_string(),
        verified,
        backup: backup_path.to_string_lossy().to_string(),
    }
}

fn backup_dir() -> PathBuf {
    let base = std::env::var("APPDATA")
        .map(PathBuf::from)
        .unwrap_or_else(|_| std::env::temp_dir());
    base.join("Lumen").join("backups")
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    /// Several tests redirect Edge/UserProfile env vars; keep them serial.
    /// Shared with `crud::tests`: those env vars are process-wide, so a single
    /// lock must guard every test module that mutates them.
    pub(crate) fn env_lock() -> std::sync::MutexGuard<'static, ()> {
        static LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());
        LOCK.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
    }


    #[test]
    fn encoded_command_is_utf16le_base64() {
        assert_eq!(encode_command("abc"), "YQBiAGMA");
        assert!(encode_command("").is_empty());
    }

    #[test]
    fn guid_looks_like_v4() {
        let guid = new_guid();
        assert_eq!(guid.len(), 36);
        let parts: Vec<&str> = guid.split('-').collect();
        assert_eq!(parts.len(), 5);
        assert!(parts[2].starts_with('4'));
    }

    #[test]
    fn folder_path_resolves_by_name() {
        let tree = serde_json::json!({
            "type": "folder",
            "children": [
                {"type": "folder", "name": "开发", "children": [
                    {"type": "folder", "name": "Rust", "children": []}
                ]},
                {"type": "url", "name": "X", "url": "https://x"}
            ]
        });
        let path = folder_path(&tree, &["开发".into(), "Rust".into()]).unwrap();
        assert_eq!(path, vec![0, 0]);
        assert!(folder_path(&tree, &["不存在".into()]).is_err());
    }

    #[test]
    fn normalize_url_adds_the_right_scheme() {
        assert_eq!(
            normalize_url("192.170.41.200:8003/browse/S5-423"),
            "http://192.170.41.200:8003/browse/S5-423"
        );
        assert_eq!(normalize_url("localhost:5173/x"), "http://localhost:5173/x");
        assert_eq!(normalize_url("doc.rust-lang.org/book"), "https://doc.rust-lang.org/book");
        assert_eq!(normalize_url("https://a.b/c"), "https://a.b/c");
        assert_eq!(normalize_url("edge://settings"), "edge://settings");
        assert_eq!(normalize_url("\u{200b}example.com/x\u{200b}"), "https://example.com/x");
    }

    #[test]
    fn tab_titles_lose_memory_annotations() {
        assert_eq!(
            clean_tab_title("[V3-279] 确认串口 - Jira - 已丢弃 - 内存使用率 - 200 MB"),
            "[V3-279] 确认串口 - Jira"
        );
        assert_eq!(clean_tab_title("企业微信"), "企业微信");
        assert_eq!(
            clean_tab_title("Pull Request #9 - Bitbucket - 睡眠 - 内存使用率 - 142 MB"),
            "Pull Request #9 - Bitbucket"
        );
        assert_eq!(clean_tab_title("\u{200b}知乎\u{200b}"), "知乎");
    }

    #[test]
    fn history_lookup_matches_by_title() {
        let mut index = HashMap::new();
        index.insert(
            normalize_title("Pull Request #9 - Bitbucket"),
            "https://bitbucket/pr/9".to_string(),
        );
        assert_eq!(
            lookup_url(&index, "Pull Request #9 - Bitbucket"),
            "https://bitbucket/pr/9"
        );
        assert_eq!(lookup_url(&index, "无关标题"), "");
    }

    #[test]
    fn add_bookmark_round_trip_in_temp_profile() {
        let _guard = env_lock();
        let dir = std::env::temp_dir().join("lumen_add_test");
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("Default")).unwrap();

        let sample = serde_json::json!({
            "roots": {
                "bookmark_bar": {"type": "folder", "name": "书签栏", "children": [
                    {"type": "folder", "name": "开发", "children": []}
                ]},
                "other": {"type": "folder", "children": []},
                "synced": {"type": "folder", "children": []}
            }
        });
        let file = dir.join("Default").join("Bookmarks");
        fs::write(&file, serde_json::to_vec(&sample).unwrap()).unwrap();

        std::env::set_var("LUMEN_EDGE_USER_DATA", &dir);

        let first = add_bookmark(
            "https://example.com/a",
            "Example A",
            &["收藏夹栏".to_string(), "开发".to_string()],
            "Default",
        );
        assert!(first.ok, "{}", first.message);
        assert_eq!(first.folder, "收藏夹栏 / 开发");
        assert!(first.verified, "write was not visible after the fact");
        assert!(PathBuf::from(&first.backup).is_file(), "backup missing");

        let second = add_bookmark(
            "https://example.com/a/",
            "Example A",
            &["收藏夹栏".to_string(), "开发".to_string()],
            "Default",
        );
        assert!(second.ok);
        assert!(second.message.contains("已在"), "{}", second.message);

        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let dev = &fresh["roots"]["bookmark_bar"]["children"][0];
        let children = dev["children"].as_array().unwrap();
        assert_eq!(children.len(), 1, "duplicate was written twice");
        assert_eq!(children[0]["url"], "https://example.com/a");

        std::env::remove_var("LUMEN_EDGE_USER_DATA");
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn export_html_writes_netscape_file() {
        let _guard = env_lock();
        let root = std::env::temp_dir().join("lumen_export_test");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("Default")).unwrap();

        let sample = serde_json::json!({
            "roots": {
                "bookmark_bar": {"type": "folder", "name": "书签栏", "children": [
                    {"type": "url", "name": "Rust <lang>", "url": "https://www.rust-lang.org/", "guid": "g1",
                     "date_added": "13300000000000000"}
                ]},
                "other": {"type": "folder", "children": []},
                "synced": {"type": "folder", "children": []}
            }
        });
        fs::write(root.join("Default").join("Bookmarks"), serde_json::to_vec(&sample).unwrap()).unwrap();

        std::env::set_var("LUMEN_EDGE_USER_DATA", &root);
        std::env::set_var("USERPROFILE", &root);

        let path = crate::bookmarks::export_html().expect("export failed");
        let html = fs::read_to_string(&path).unwrap();
        assert!(path.contains("Downloads"), "{path}");
        assert!(html.contains("<!DOCTYPE NETSCAPE-Bookmark-file-1>"));
        assert!(html.contains("HREF=\"https://www.rust-lang.org/\""));
        assert!(html.contains("Rust &lt;lang&gt;"));

        std::env::remove_var("LUMEN_EDGE_USER_DATA");
        std::env::remove_var("USERPROFILE");
        let _ = fs::remove_dir_all(&root);
    }
}
