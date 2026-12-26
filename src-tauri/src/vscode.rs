use serde::Serialize;
use std::cmp::Ordering;
use std::process::Command;
use std::sync::Mutex;
use std::time::Instant;
use std::fs;
use std::path::{Path, PathBuf};
use std::time::UNIX_EPOCH;

#[cfg(windows)]
use std::os::windows::process::CommandExt;

#[cfg(windows)]
const CREATE_NO_WINDOW: u32 = 0x0800_0000;

#[cfg(windows)]

/// VS Code keeps one folder per opened workspace under
/// `<User>/workspaceStorage/<hash>/`, and the state database's mtime is a good
/// proxy for "last opened". Its globalStorage history list is often trimmed.
const MAX_ENTRIES: usize = 200;

/// One project row shared by every editor scanner (VS Code, Winc, ...).
///
/// `kind` is `folder` | `workspace` | `remote:<scheme>` for VS Code and
/// always `folder` for editors that only open directories (Winc).
#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct ProjectEntry {
    /// Folder/workspace URI, used as the stable id and for opening.
    pub uri: String,
    pub name: String,
    /// Human readable path (local `D:\x`, remote `user@host:/x`).
    pub path: String,
    /// folder | workspace | remote
    pub kind: String,
    pub remote_host: String,
    pub last_used_ms: i64,
    /// False when a local folder no longer exists.
    pub exists: bool,
    /// Git branch when the folder is inside a work tree.
    pub git_branch: String,
    /// Number of changed/untracked files (0 when clean or not a repo).
    pub git_dirty: u32,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct VscodeSnapshot {
    pub entries: Vec<ProjectEntry>,
    pub installed: bool,
    pub source: String,
}

fn user_data_roots() -> Vec<PathBuf> {
    let mut roots = Vec::new();
    if let Ok(appdata) = std::env::var("APPDATA") {
        let base = Path::new(&appdata);
        roots.push(base.join("Code"));
        let insiders = base.join("Code - Insiders");
        if insiders.is_dir() {
            roots.push(insiders);
        }
    }
    roots.retain(|root| root.is_dir());
    roots
}

pub(crate) fn hidden(cmd: &mut Command) -> &mut Command {
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd
}

fn candidate_exes() -> Vec<PathBuf> {
    let mut out = Vec::new();
    let mut push = |base: Option<String>, rel: &str| {
        if let Some(base) = base {
            out.push(Path::new(&base).join(rel));
        }
    };
    let local = std::env::var("LOCALAPPDATA").ok();
    let program_files = std::env::var("ProgramFiles").ok();
    push(local.clone(), "Programs/Microsoft VS Code/Code.exe");
    push(program_files.clone(), "Microsoft VS Code/Code.exe");
    push(local, "Programs/Microsoft VS Code Insiders/Code.exe");
    push(program_files, "Microsoft VS Code Insiders/Code.exe");
    out
}

/// An editor can be installed anywhere (e.g. a portable folder), so the "App
/// Paths" registry entry is the reliable lookup on Windows.
pub(crate) fn from_app_paths(exe_name: &str) -> Option<PathBuf> {
    for hive in ["HKCU", "HKLM"] {
        let mut cmd = Command::new("reg.exe");
        cmd.args([
            "query",
            &format!("{hive}\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\{exe_name}"),
            "/ve",
        ]);
        let output = hidden(&mut cmd).output().ok()?;
        let text = String::from_utf8_lossy(&output.stdout);
        for line in text.lines() {
            let Some(index) = line.find("REG_SZ") else { continue };
            let value = line[index + "REG_SZ".len()..].trim().trim_matches('"');
            let path = PathBuf::from(value);
            if path.is_file() {
                return Some(path);
            }
        }
    }
    None
}

/// Last resort: `where code` points at `<install>\bin\code.cmd`.
fn from_path_lookup() -> Option<PathBuf> {
    let mut cmd = Command::new("where.exe");
    cmd.arg("code.cmd");
    let output = hidden(&mut cmd).output().ok()?;
    let text = String::from_utf8_lossy(&output.stdout);
    let shim = PathBuf::from(text.lines().next()?.trim());
    let install = shim.parent()?.parent()?;
    let exe = install.join("Code.exe");
    exe.is_file().then_some(exe)
}

pub fn code_exe() -> Option<PathBuf> {
    candidate_exes()
        .into_iter()
        .find(|path| path.is_file())
        .or_else(|| from_app_paths("Code.exe"))
        .or_else(from_path_lookup)
}

/// Decodes `%XX` escapes into raw bytes, then lossy UTF-8.
fn percent_decode(text: &str) -> String {
    let bytes = text.as_bytes();
    let mut out: Vec<u8> = Vec::with_capacity(bytes.len());
    let mut index = 0;
    while index < bytes.len() {
        if bytes[index] == b'%' && index + 2 < bytes.len() {
            let hex = &text[index + 1..index + 3];
            if let Ok(value) = u8::from_str_radix(hex, 16) {
                out.push(value);
                index += 3;
                continue;
            }
        }
        out.push(bytes[index]);
        index += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}

/// `file:///d%3A/LH/x` → `D:\LH\x`
fn local_path(uri: &str) -> String {
    let rest = uri
        .strip_prefix("file:///")
        .or_else(|| uri.strip_prefix("file://"))
        .unwrap_or(uri);
    let decoded = percent_decode(rest);
    let normalised = decoded.replace('/', "\\");
    let trimmed = normalised.trim_start_matches('\\');
    // Drive letters come back lower-case from VS Code's URI.
    let mut chars = trimmed.chars();
    match chars.next() {
        Some(first) if first.is_ascii_alphabetic() && trimmed.chars().nth(1) == Some(':') => {
            format!("{}{}", first.to_ascii_uppercase(), chars.as_str())
        }
        _ => trimmed.to_string(),
    }
}

/// Parses a VS Code URI into (kind, display path, authority).
fn describe(uri: &str) -> (String, String, String) {
    if let Some(rest) = uri.strip_prefix("vscode-remote://") {
        let decoded = percent_decode(rest);
        let (authority, path) = match decoded.split_once('/') {
            Some((authority, path)) => (authority.to_string(), format!("/{path}")),
            None => (decoded, String::new()),
        };
        let (kind, host) = match authority.split_once('+') {
            Some((scheme, host)) => (scheme.to_string(), host.to_string()),
            None => (authority.clone(), String::new()),
        };
        let display = if host.is_empty() {
            path.clone()
        } else {
            format!("{host}:{path}")
        };
        return (format!("remote:{kind}"), display, host);
    }

    let path = local_path(uri);
    let kind = if path.to_ascii_lowercase().ends_with(".code-workspace") {
        "workspace"
    } else {
        "folder"
    };
    (kind.to_string(), path, String::new())
}

pub(crate) fn display_name(kind: &str, path: &str) -> String {
    let normalised = path.trim_end_matches(['/', '\\']);
    let last = normalised
        .rsplit(['/', '\\'])
        .next()
        .unwrap_or(normalised)
        .to_string();
    if kind == "workspace" {
        last.trim_end_matches(".code-workspace")
            .trim_end_matches(".code-workspace.json")
            .to_string()
    } else if last.is_empty() {
        path.to_string()
    } else {
        last
    }
}

fn modified_ms(path: &Path) -> i64 {
    fs::metadata(path)
        .and_then(|meta| meta.modified())
        .ok()
        .and_then(|time| time.duration_since(UNIX_EPOCH).ok())
        .map(|dur| dur.as_millis() as i64)
        .unwrap_or(0)
}

fn read_workspace_uri(dir: &Path) -> Option<String> {
    let raw = fs::read(dir.join("workspace.json")).ok()?;
    let json: serde_json::Value = serde_json::from_slice(&raw).ok()?;
    json.get("folder")
        .or_else(|| json.get("workspace"))
        .and_then(|value| value.as_str())
        .map(|value| value.to_string())
}

/// Every click into the VS Code section used to walk ~100 workspace folders on
/// the UI thread. Keep the result briefly so navigation stays instant.
static CACHE: Mutex<Option<(Instant, VscodeSnapshot)>> = Mutex::new(None);
const CACHE_TTL_MS: u128 = 15_000;

pub fn recent_cached(force: bool) -> VscodeSnapshot {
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

/// Branch name straight from `.git/HEAD`, no process spawn.
///
/// Reading one small file keeps the whole project list under ~50 ms, which
/// matters because this runs on every visit to the VS Code section. Worktrees
/// and submodules store a `gitdir:` pointer instead; those are followed once.
pub fn recent() -> VscodeSnapshot {
    let roots = user_data_roots();
    if roots.is_empty() {
        return VscodeSnapshot {
            installed: code_exe().is_some(),
            ..Default::default()
        };
    }

    let mut entries: Vec<ProjectEntry> = Vec::new();
    for root in &roots {
        let storage = root.join("User").join("workspaceStorage");
        let Ok(dirs) = fs::read_dir(&storage) else {
            continue;
        };
        for dir in dirs.flatten() {
            let path = dir.path();
            if !path.is_dir() {
                continue;
            }
            let Some(uri) = read_workspace_uri(&path) else {
                continue;
            };
            let stamp = {
                let state = path.join("state.vscdb");
                if state.is_file() {
                    modified_ms(&state)
                } else {
                    modified_ms(&path)
                }
            };
            let (kind, display_path, host) = describe(&uri);
            let exists = if kind.starts_with("remote") {
                true
            } else {
                Path::new(&display_path).exists()
            };
            // Reading .git/HEAD is a plain file read, so the scan stays fast
            // enough to run on every section visit. Dirty counts come on demand.
            let git_branch = if exists && !kind.starts_with("remote") {
                branch_from_head(&display_path)
            } else {
                String::new()
            };
            entries.push(ProjectEntry {
                name: display_name(kind.split(':').next().unwrap_or(&kind), &display_path),
                uri,
                path: display_path,
                kind,
                remote_host: host,
                last_used_ms: stamp,
                exists,
                git_branch,
                git_dirty: 0,
            });
        }
    }

    // Same workspace can appear in several profile folders; keep the newest.
    entries.sort_by(|a, b| b.last_used_ms.cmp(&a.last_used_ms));
    let mut seen = std::collections::HashSet::new();
    entries.retain(|entry| seen.insert(entry.uri.clone()));
    entries.truncate(MAX_ENTRIES);
    entries.sort_by(|a, b| match b.last_used_ms.cmp(&a.last_used_ms) {
        Ordering::Equal => a.name.cmp(&b.name),
        other => other,
    });

    VscodeSnapshot {
        entries,
        installed: code_exe().is_some(),
        source: roots
            .first()
            .map(|root| root.to_string_lossy().to_string())
            .unwrap_or_default(),
    }
}

pub fn open(uri: &str, kind: &str) -> Result<(), String> {
    let Some(exe) = code_exe() else {
        return Err("未找到 VS Code 安装（Code.exe）".into());
    };
    let mut cmd = Command::new(exe);
    cmd.arg("--new-window");
    if kind.starts_with("remote") {
        // Remote windows must be opened by URI so the authority is preserved.
        cmd.arg("--folder-uri").arg(uri);
    } else if kind == "workspace" {
        cmd.arg(local_path(uri));
    } else {
        cmd.arg(local_path(uri));
    }
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd.spawn().map(|_| ()).map_err(|err| format!("启动 VS Code 失败：{err}"))
}

pub(crate) fn branch_from_head(project: &str) -> String {
    let mut dir = std::path::PathBuf::from(project);
    loop {
        let git = dir.join(".git");
        if git.is_dir() {
            let head = git.join("HEAD");
            if let Ok(text) = fs::read_to_string(&head) {
                let line = text.trim();
                if let Some(name) = line.strip_prefix("ref: refs/heads/") {
                    return name.trim().to_string();
                }
                // Detached HEAD: show a short hash.
                return line[..line.len().min(7)].to_string();
            }
            return String::new();
        }
        // `.git` file (worktree/submodule): "gitdir: <path>"
        if git.is_file() {
            if let Ok(text) = fs::read_to_string(&git) {
                if let Some(rest) = text.trim().strip_prefix("gitdir:") {
                    let pointer = std::path::Path::new(rest.trim());
                    let resolved = if pointer.is_absolute() {
                        pointer.to_path_buf()
                    } else {
                        dir.join(pointer)
                    };
                    if let Ok(head_text) = fs::read_to_string(resolved.join("HEAD")) {
                        let line = head_text.trim();
                        if let Some(name) = line.strip_prefix("ref: refs/heads/") {
                            return name.trim().to_string();
                        }
                        return line[..line.len().min(7)].to_string();
                    }
                }
            }
            return String::new();
        }
        if !dir.pop() {
            return String::new();
        }
    }
}

/// Number of changed/untracked files. Spawns `git status`, so it is only used
/// when the UI explicitly asks for dirty counts.
pub fn dirty_count(project: &str) -> u32 {
    if branch_from_head(project).is_empty() {
        return 0;
    }
    let mut cmd = Command::new("git");
    cmd.arg("-C")
        .arg(project)
        .args(["status", "--porcelain", "--untracked-files=normal"]);
    #[cfg(windows)]
    cmd.creation_flags(CREATE_NO_WINDOW);
    cmd.env("GIT_OPTIONAL_LOCKS", "0");
    cmd.output()
        .ok()
        .filter(|out| out.status.success())
        .map(|out| {
            String::from_utf8_lossy(&out.stdout)
                .lines()
                .filter(|line| !line.trim().is_empty())
                .count() as u32
        })
        .unwrap_or(0)
}

/// Branch + dirty count for one project (two-step: file read, then `git`).
pub fn git_details(path: &str) -> (String, u32) {
    let branch = branch_from_head(path);
    if branch.is_empty() {
        return (String::new(), 0);
    }
    (branch.clone(), dirty_count(path))
}

/// Fills in dirty counts for every entry that is inside a git work tree.
/// Each count spawns `git status`, so they run in parallel on the blocking
/// pool and only when the UI asks for them.
pub(crate) fn fill_dirty(entries: &mut [ProjectEntry]) {
    let paths: Vec<(usize, String)> = entries
        .iter()
        .enumerate()
        .filter(|(_, entry)| !entry.git_branch.is_empty())
        .map(|(index, entry)| (index, entry.path.clone()))
        .collect();

    let results: Vec<(usize, u32)> = std::thread::scope(|scope| {
        let mut handles = Vec::new();
        for chunk in paths.chunks(8) {
            let owned: Vec<(usize, String)> = chunk.to_vec();
            handles.push(scope.spawn(move || {
                owned
                    .into_iter()
                    .map(|(index, path)| (index, dirty_count(&path)))
                    .collect::<Vec<_>>()
            }));
        }
        handles
            .into_iter()
            .flat_map(|handle| handle.join().unwrap_or_default())
            .collect()
    });

    for (index, dirty) in results {
        if let Some(entry) = entries.get_mut(index) {
            entry.git_dirty = dirty;
        }
    }
}

/// Fills in dirty counts for every VS Code project inside a git work tree.
pub fn with_git(mut snapshot: VscodeSnapshot) -> VscodeSnapshot {
    fill_dirty(&mut snapshot.entries);
    snapshot
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decodes_local_uri() {
        assert_eq!(
            local_path("file:///d%3A/work/12_project/demo"),
            "D:\\work\\12_project\\demo"
        );
        assert_eq!(
            local_path("file:///c%3A/esp_projects/lynx"),
            "C:\\esp_projects\\lynx"
        );
    }

    #[test]
    fn decodes_remote_uri() {
        let (kind, path, host) =
            describe("vscode-remote://ssh-remote%2B203.0.113.146/home/dev/team_ws/ros2_3");
        assert_eq!(kind, "remote:ssh-remote");
        assert_eq!(host, "203.0.113.146");
        assert_eq!(path, "203.0.113.146:/home/dev/team_ws/ros2_3");
    }

    #[test]
    fn recognises_workspace_files() {
        let (kind, path, _) = describe("file:///d%3A/LH/ws/v3_programming_session.code-workspace");
        assert_eq!(kind, "workspace");
        assert!(path.ends_with(".code-workspace"));
        assert_eq!(display_name("workspace", &path), "v3_programming_session");
    }

    #[test]
    fn names_folders_by_last_segment() {
        assert_eq!(display_name("folder", "D:\\work\\demo-project"), "demo-project");
        assert_eq!(display_name("folder", "D:\\work\\demo-project\\"), "demo-project");
    }

    #[test]
    fn git_state_reports_a_real_repo() {
        // The crate itself is a git work tree: branch must be non-empty.
        let root = env!("CARGO_MANIFEST_DIR");
        let (branch, _dirty) = git_details(root);
        assert!(!branch.is_empty(), "no branch for {root}");
    }

    #[test]
    fn cached_scan_returns_the_same_result_within_the_ttl() {
        // Walking ~100 workspace folders took ~96 ms; the cache is what keeps
        // repeated clicks into the VS Code section instant.
        let first = recent_cached(true);
        let second = recent_cached(false);
        assert_eq!(first.entries.len(), second.entries.len());
        assert_eq!(first.source, second.source);
        let forced = recent_cached(true);
        assert_eq!(forced.entries.len(), first.entries.len());
    }

    #[test]
    fn percent_decoding_handles_utf8() {
        assert_eq!(percent_decode("%E4%B8%AD%E6%96%87"), "中文");
        assert_eq!(percent_decode("a%2Bb"), "a+b");
    }
}
