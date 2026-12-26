use serde::Serialize;
use std::cmp::Ordering;
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::Mutex;
use std::time::Instant;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

use crate::vscode::{
    branch_from_head, display_name, fill_dirty, from_app_paths, hidden, ProjectEntry,
};

/// Winc only opens folders (no workspace files, no remote sessions); the list
/// is bounded like the VS Code scanner's.
const MAX_ENTRIES: usize = 200;
/// The state file changes when a project is opened or closed; a short cache
/// keeps repeated sidebar clicks from re-reading and re-sorting it.
const CACHE_TTL_MS: u128 = 15_000;

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct WincSnapshot {
    pub entries: Vec<ProjectEntry>,
    pub installed: bool,
    pub source: String,
}

/// Looks up `winc.exe`: the App Paths registry entry first (written by the
/// installer), then PATH (portable and winget builds ship a `winc.cmd` shim
/// in `<install>\bin` while the exe sits one level up).
pub fn winc_exe() -> Option<PathBuf> {
    from_app_paths("winc.exe").or_else(from_path_lookup)
}

fn where_first(name: &str) -> Option<PathBuf> {
    let mut cmd = Command::new("where.exe");
    cmd.arg(name);
    let output = hidden(&mut cmd).output().ok()?;
    let text = String::from_utf8_lossy(&output.stdout);
    let path = PathBuf::from(text.lines().next()?.trim());
    path.is_file().then_some(path)
}

fn from_path_lookup() -> Option<PathBuf> {
    if let Some(exe) = where_first("winc.exe") {
        return Some(exe);
    }
    // `<install>\bin\winc.cmd` -> `<install>\winc.exe`
    let shim = where_first("winc.cmd")?;
    let exe = shim.parent()?.parent()?.join("winc.exe");
    exe.is_file().then_some(exe)
}

/// Winc's state.json: portable builds keep it in `data` next to winc.exe,
/// installed builds under `%LOCALAPPDATA%\winc`.
fn state_file() -> Option<PathBuf> {
    if let Some(dir) = winc_exe().as_deref().and_then(Path::parent) {
        let portable = dir.join("data").join("state.json");
        if portable.is_file() {
            return Some(portable);
        }
    }
    let local = std::env::var("LOCALAPPDATA").ok()?;
    let state = Path::new(&local).join("winc").join("state.json");
    state.is_file().then_some(state)
}

/// Winc stores `recentFolderOpened` values in microseconds since the Unix
/// epoch. Milliseconds and seconds are accepted as well so an older or newer
/// state format still sorts by recency instead of by raw magnitude.
fn to_ms(value: f64) -> i64 {
    if value >= 1e14 {
        (value / 1_000.0) as i64
    } else if value >= 1e11 {
        value as i64
    } else if value >= 1e9 {
        (value * 1_000.0) as i64
    } else {
        0
    }
}

fn folder_key(path: &str) -> String {
    path.trim_end_matches(['\\', '/']).to_ascii_lowercase()
}

/// Recent folders are plain strings in the state written by Winc 0.3; an
/// object with a path-like field is accepted as well.
fn recent_path(item: &serde_json::Value) -> Option<String> {
    if let Some(text) = item.as_str() {
        return Some(text.to_string());
    }
    let object = item.as_object()?;
    ["path", "folder", "dir", "root"]
        .iter()
        .find_map(|key| object.get(*key).and_then(|value| value.as_str()))
        .map(str::to_string)
}

struct Candidate {
    path: String,
    /// Real timestamp for display; 0 when the state does not know one.
    stamp_ms: i64,
    /// Sort key: the timestamp, or "newest" for an untimestamped `last`.
    sort_ms: i64,
    /// Position in the `recent` list; `u32::MAX` for paths found elsewhere.
    order: u32,
}

/// Merges the four places the state file keeps project folders in:
/// `recent` (ordered), `recentFolderOpened` (path -> timestamp), `sessions`
/// (folders of open windows) and `last` (folder opened most recently).
fn collect(text: &str) -> Vec<Candidate> {
    let Ok(json) = serde_json::from_str::<serde_json::Value>(text) else {
        return Vec::new();
    };

    // Lower-cased path -> (spelling as stored, timestamp in ms).
    let mut stamps: HashMap<String, (String, i64)> = HashMap::new();
    if let Some(map) = json.get("recentFolderOpened").and_then(|v| v.as_object()) {
        for (path, value) in map {
            let Some(number) = value.as_f64() else { continue };
            let stamp = to_ms(number);
            if stamp <= 0 {
                continue;
            }
            let trimmed = path.trim().trim_end_matches(['\\', '/']).to_string();
            stamps.insert(folder_key(&trimmed), (trimmed, stamp));
        }
    }

    let last_key = json
        .get("last")
        .and_then(|v| v.as_str())
        .map(folder_key)
        .unwrap_or_default();

    let mut ordered: Vec<(String, u32)> = Vec::new();
    if let Some(list) = json.get("recent").and_then(|v| v.as_array()) {
        for (index, item) in list.iter().enumerate() {
            if let Some(path) = recent_path(item) {
                ordered.push((path, index as u32));
            }
        }
    }
    if let Some(list) = json.get("sessions").and_then(|v| v.as_array()) {
        for item in list {
            if let Some(folder) = item.get("folder").and_then(|v| v.as_str()) {
                ordered.push((folder.to_string(), u32::MAX));
            }
        }
    }
    if let Some(last) = json.get("last").and_then(|v| v.as_str()) {
        ordered.push((last.to_string(), u32::MAX));
    }

    let mut by_key: HashMap<String, Candidate> = HashMap::new();
    for (raw, order) in ordered {
        let trimmed = raw.trim().trim_end_matches(['\\', '/']);
        if trimmed.is_empty() {
            continue;
        }
        let key = folder_key(trimmed);
        let stamp = stamps.get(&key).map(|(_, stamp)| *stamp).unwrap_or(0);
        match by_key.get_mut(&key) {
            Some(existing) => {
                if stamp > existing.stamp_ms {
                    existing.stamp_ms = stamp;
                    existing.sort_ms = stamp;
                }
                if order < existing.order && !existing.path.eq_ignore_ascii_case(trimmed) {
                    existing.order = order;
                }
            }
            None => {
                let untimestamped_last = stamp == 0 && key == last_key;
                by_key.insert(
                    key,
                    Candidate {
                        path: trimmed.to_string(),
                        stamp_ms: stamp,
                        sort_ms: if stamp > 0 {
                            stamp
                        } else if untimestamped_last {
                            i64::MAX
                        } else {
                            0
                        },
                        order,
                    },
                );
            }
        }
    }
    // A timestamp that only `recentFolderOpened` knows about still belongs to
    // the list: Winc keeps the two in sync, but stale entries can linger.
    for (key, (path, stamp)) in &stamps {
        by_key.entry(key.clone()).or_insert_with(|| Candidate {
            path: path.clone(),
            stamp_ms: *stamp,
            sort_ms: *stamp,
            order: u32::MAX,
        });
    }

    let mut out: Vec<Candidate> = by_key.into_values().collect();
    out.sort_by(|a, b| match b.sort_ms.cmp(&a.sort_ms) {
        Ordering::Equal => match a.order.cmp(&b.order) {
            Ordering::Equal => a.path.to_ascii_lowercase().cmp(&b.path.to_ascii_lowercase()),
            other => other,
        },
        other => other,
    });
    out.truncate(MAX_ENTRIES);
    out
}

fn parse_entries(text: &str) -> Vec<ProjectEntry> {
    collect(text)
        .into_iter()
        .map(|candidate| {
            let exists = Path::new(&candidate.path).exists();
            // Reading .git/HEAD is a plain file read, so the scan stays fast;
            // dirty counts are filled in later by `with_git`.
            let git_branch = if exists {
                branch_from_head(&candidate.path)
            } else {
                String::new()
            };
            ProjectEntry {
                name: display_name("folder", &candidate.path),
                uri: candidate.path.clone(),
                path: candidate.path,
                kind: "folder".to_string(),
                remote_host: String::new(),
                last_used_ms: candidate.stamp_ms,
                exists,
                git_branch,
                git_dirty: 0,
            }
        })
        .collect()
}

/// Fast scan: recent projects, branches from `.git/HEAD`, missing flags.
pub fn recent() -> WincSnapshot {
    let installed = winc_exe().is_some();
    let Some(state) = state_file() else {
        return WincSnapshot {
            entries: Vec::new(),
            installed,
            source: String::new(),
        };
    };
    let text = fs::read_to_string(&state).unwrap_or_default();
    WincSnapshot {
        entries: parse_entries(&text),
        installed,
        source: state.to_string_lossy().to_string(),
    }
}

static CACHE: Mutex<Option<(Instant, WincSnapshot)>> = Mutex::new(None);

pub fn recent_cached(force: bool) -> WincSnapshot {
    if !force {
        if let Ok(guard) = CACHE.lock() {
            if let Some((stamp, snapshot)) = guard.as_ref() {
                if stamp.elapsed().as_millis() < CACHE_TTL_MS {
                    return snapshot.clone();
                }
            }
        }
    }
    let snapshot = recent();
    if let Ok(mut guard) = CACHE.lock() {
        *guard = Some((Instant::now(), snapshot.clone()));
    }
    snapshot
}

/// Fills in dirty counts for every project inside a git work tree. Each count
/// spawns `git status`, so they run in parallel on the blocking pool and only
/// when the UI asks for them.
pub fn with_git(mut snapshot: WincSnapshot) -> WincSnapshot {
    fill_dirty(&mut snapshot.entries);
    snapshot
}

/// `winc <folder>` opens the folder in Winc; a running instance handles the
/// request itself.
pub fn open(path: &str) -> Result<(), String> {
    let Some(exe) = winc_exe() else {
        return Err("未找到 Winc 安装（winc.exe）".into());
    };
    let mut cmd = Command::new(exe);
    cmd.arg(path);
    #[cfg(windows)]
    cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    cmd.spawn()
        .map(|_| ())
        .map_err(|err| format!("启动 Winc 失败：{err}"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn converts_microsecond_timestamps() {
        assert_eq!(to_ms(1_798_277_970_093_415.0), 1_798_277_970_093);
        assert_eq!(to_ms(1_798_277_970_093.0), 1_798_277_970_093);
        assert_eq!(to_ms(1_798_277_970.0), 1_798_277_970_000);
        assert_eq!(to_ms(0.0), 0);
    }

    #[test]
    fn merges_recent_sessions_timestamps_and_last() {
        let state = r#"{
            "version": "0.3.1030",
            "last": "Q:\\winc-test\\beta",
            "recent": ["Q:\\winc-test\\gamma", "Q:\\winc-test\\beta", "Q:\\winc-test\\Gamma\\", "Q:\\winc-test\\gone"],
            "recentFolderOpened": {
                "Q:\\winc-test\\beta": 1798277970093415,
                "Q:\\winc-test\\gamma": 1798200000000000,
                "Q:\\winc-test\\gone": 1700000000000000,
                "Q:\\winc-test\\only-stamp": 1650000000000000
            },
            "sessions": [{ "folder": "Q:\\winc-test\\alpha", "files": ["a.c"] }]
        }"#;
        let entries = parse_entries(state);
        let names: Vec<&str> = entries.iter().map(|e| e.name.as_str()).collect();
        assert_eq!(names, vec!["beta", "gamma", "gone", "only-stamp", "alpha"]);
        assert_eq!(entries[0].last_used_ms, 1_798_277_970_093);
        assert_eq!(entries[1].last_used_ms, 1_798_200_000_000);
        // Duplicate spellings (case, trailing slash) collapse into the first seen one.
        assert_eq!(entries.iter().filter(|e| e.name.eq_ignore_ascii_case("gamma")).count(), 1);
        assert_eq!(entries[1].path, "Q:\\winc-test\\gamma");
        // Every entry is a plain folder row usable by the shared row component.
        assert!(entries
            .iter()
            .all(|e| e.kind == "folder" && e.uri == e.path && e.remote_host.is_empty()));
        // Nothing exists on the made-up drive.
        assert!(entries.iter().all(|e| !e.exists && e.git_branch.is_empty()));
    }

    #[test]
    fn untimestamped_last_ranks_first() {
        let state = r#"{
            "last": "Q:\\winc-test\\fresh",
            "recent": ["Q:\\winc-test\\older", "Q:\\winc-test\\fresh"],
            "recentFolderOpened": { "Q:\\winc-test\\older": 1798277970093415 }
        }"#;
        let entries = parse_entries(state);
        assert_eq!(entries[0].name, "fresh");
        assert_eq!(entries[0].last_used_ms, 0);
        assert_eq!(entries[1].name, "older");
    }

    #[test]
    fn garbage_and_missing_fields_are_ignored() {
        assert!(parse_entries("not json").is_empty());
        assert!(parse_entries("{}").is_empty());
        let entries = parse_entries(r#"{"recent": [123, {"path": "Q:\\winc-test\\obj"}, null]}"#);
        assert_eq!(entries.len(), 1);
        assert_eq!(entries[0].name, "obj");
        let bad_stamps = parse_entries(
            r#"{"recent": ["Q:\\winc-test\\a"], "recentFolderOpened": {"Q:\\winc-test\\a": "never"}}"#,
        );
        assert_eq!(bad_stamps.len(), 1);
        assert_eq!(bad_stamps[0].last_used_ms, 0);
    }

    #[test]
    fn cached_scan_returns_the_same_result_within_the_ttl() {
        let first = recent_cached(true);
        let second = recent_cached(false);
        assert_eq!(first.entries.len(), second.entries.len());
        assert_eq!(first.source, second.source);
    }
}
