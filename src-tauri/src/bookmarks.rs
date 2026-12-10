use serde::Serialize;
use serde_json::Value;
use std::collections::HashMap;
use std::fs;
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::sync::Mutex;
use std::time::UNIX_EPOCH;

/// Chrome/Edge timestamps count microseconds since 1601-01-01.
const CHROME_EPOCH_TO_UNIX_MS: i64 = 11_644_473_600_000;

/// Roots in priority order. `synced` and `workspaces_v2` usually mirror
/// `other`, so the highest-priority copy of a URL wins during de-duplication.
const ROOTS: [(&str, &str); 4] = [
    ("bookmark_bar", "收藏夹栏"),
    ("other", "其他收藏夹"),
    ("synced", "移动设备书签"),
    ("workspaces_v2", "工作区"),
];

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct Bookmark {
    pub id: String,
    pub title: String,
    pub url: String,
    pub path: String,
    /// Folder chain including the root label, used to rebuild the tree in the UI.
    pub path_parts: Vec<String>,
    pub root: String,
    pub root_label: String,
    pub profile: String,
    pub profile_label: String,
    pub date_added_ms: i64,
    pub duplicates: u32,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct ProfileInfo {
    pub dir: String,
    pub label: String,
    pub count: usize,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct Snapshot {
    pub bookmarks: Vec<Bookmark>,
    pub profiles: Vec<ProfileInfo>,
    pub revision: u64,
    pub source: String,
    pub warnings: Vec<String>,
}

/// Edge's user data directory, honouring a LUMEN_EDGE_USER_DATA override
/// so the app can be pointed at another installation in tests.
pub fn edge_user_data_dir() -> Option<PathBuf> {
    if let Ok(custom) = std::env::var("LUMEN_EDGE_USER_DATA") {
        let path = PathBuf::from(custom);
        if path.is_dir() {
            return Some(path);
        }
    }
    let local = std::env::var("LOCALAPPDATA").ok()?;
    let path = Path::new(&local).join("Microsoft").join("Edge").join("User Data");
    path.is_dir().then_some(path)
}

pub fn edge_exe_path() -> Option<PathBuf> {
    let mut candidates: Vec<PathBuf> = Vec::new();
    if let Ok(pf86) = std::env::var("ProgramFiles(x86)") {
        candidates.push(Path::new(&pf86).join("Microsoft/Edge/Application/msedge.exe"));
    }
    if let Ok(pf) = std::env::var("ProgramFiles") {
        candidates.push(Path::new(&pf).join("Microsoft/Edge/Application/msedge.exe"));
    }
    if let Ok(local) = std::env::var("LOCALAPPDATA") {
        candidates.push(
            Path::new(&local).join("Microsoft/Edge/Application/msedge.exe"),
        );
    }
    candidates.into_iter().find(|p| p.is_file())
}

fn profile_dirs(user_data: &Path) -> Vec<String> {
    let mut dirs: Vec<String> = Vec::new();
    let Ok(entries) = fs::read_dir(user_data) else {
        return dirs;
    };
    for entry in entries.flatten() {
        let Ok(ft) = entry.file_type() else { continue };
        if !ft.is_dir() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().to_string();
        let is_profile = name == "Default" || name.starts_with("Profile ");
        if is_profile && entry.path().join("Bookmarks").is_file() {
            dirs.push(name);
        }
    }
    dirs.sort_by_key(|d| {
        let n = d
            .strip_prefix("Profile ")
            .and_then(|s| s.parse::<u32>().ok())
            .unwrap_or(0);
        (n, d.clone())
    });
    dirs
}

/// Display names live in the `Local State` file managed by Edge.
fn profile_labels(user_data: &Path) -> HashMap<String, String> {
    let mut out = HashMap::new();
    let local_state = user_data.join("Local State");
    let Ok(raw) = fs::read(&local_state) else {
        return out;
    };
    let Ok(json) = serde_json::from_slice::<Value>(&raw) else {
        return out;
    };
    if let Some(cache) = json
        .pointer("/profile/info_cache")
        .and_then(Value::as_object)
    {
        for (dir, info) in cache {
            if let Some(name) = info.get("name").and_then(Value::as_str) {
                let name = name.trim();
                if !name.is_empty() {
                    out.insert(dir.clone(), name.to_string());
                }
            }
        }
    }
    out
}

fn parse_date_added(raw: Option<&Value>) -> i64 {
    let micros = match raw {
        Some(Value::String(s)) => s.parse::<i64>().ok(),
        Some(Value::Number(n)) => n.as_i64(),
        _ => None,
    };
    micros.map(|v| v / 1000 - CHROME_EPOCH_TO_UNIX_MS).unwrap_or(0)
}

fn normalize_url(url: &str) -> String {
    let trimmed = url.trim();
    trimmed.strip_suffix('/').unwrap_or(trimmed).to_string()
}

fn is_launchable(url: &str) -> bool {
    let lower = url.trim().to_ascii_lowercase();
    !lower.is_empty() && !lower.starts_with("javascript:") && !lower.starts_with("data:")
}

fn title_for(node: &Value, url: &str) -> String {
    let raw = node.get("name").and_then(Value::as_str).unwrap_or("").trim();
    if !raw.is_empty() {
        return raw.to_string();
    }
    url.trim()
        .trim_start_matches("https://")
        .trim_start_matches("http://")
        .trim_end_matches('/')
        .to_string()
}

struct WalkContext<'a> {
    profile: &'a str,
    profile_label: &'a str,
    root: &'a str,
    root_label: &'a str,
    seen: &'a mut HashMap<String, usize>,
    out: &'a mut Vec<Bookmark>,
}

fn walk(node: &Value, chain: &mut Vec<String>, ctx: &mut WalkContext) {
    let kind = node.get("type").and_then(Value::as_str).unwrap_or("");
    match kind {
        "url" => {
            let url = node.get("url").and_then(Value::as_str).unwrap_or("");
            if !is_launchable(url) {
                return;
            }
            let key = normalize_url(url);
            if let Some(&idx) = ctx.seen.get(&key) {
                ctx.out[idx].duplicates += 1;
                return;
            }
            let path = if chain.is_empty() {
                ctx.root_label.to_string()
            } else {
                chain.join(" / ")
            };
            let id = node
                .get("guid")
                .or_else(|| node.get("id"))
                .and_then(|v| v.as_str())
                .unwrap_or("")
                .to_string();
            ctx.out.push(Bookmark {
                id,
                title: title_for(node, url),
                url: url.trim().to_string(),
                path,
                path_parts: chain.clone(),
                root: ctx.root.to_string(),
                root_label: ctx.root_label.to_string(),
                profile: ctx.profile.to_string(),
                profile_label: ctx.profile_label.to_string(),
                date_added_ms: parse_date_added(node.get("date_added")),
                duplicates: 0,
            });
            ctx.seen.insert(key, ctx.out.len() - 1);
        }
        "folder" => {
            let name = node.get("name").and_then(Value::as_str).unwrap_or("").trim();
            if !name.is_empty() {
                chain.push(name.to_string());
            }
            if let Some(children) = node.get("children").and_then(Value::as_array) {
                for child in children {
                    walk(child, chain, ctx);
                }
            }
            if !name.is_empty() {
                chain.pop();
            }
        }
        _ => {
            // Workspaces and other experimental nodes keep their children nested.
            if let Some(children) = node.get("children").and_then(Value::as_array) {
                for child in children {
                    walk(child, chain, ctx);
                }
            }
        }
    }
}

fn parse_profile_file(
    dir: &str,
    label: &str,
    file: &Path,
    seen: &mut HashMap<String, usize>,
    out: &mut Vec<Bookmark>,
    warnings: &mut Vec<String>,
) -> usize {
    let before = out.len();
    let raw = match fs::read(file) {
        Ok(bytes) => bytes,
        Err(err) => {
            warnings.push(format!("无法读取 {} 的书签：{err}", label));
            return 0;
        }
    };
    let json: Value = match serde_json::from_slice(&raw) {
        Ok(v) => v,
        Err(_) => {
            // Edge occasionally leaves a half-written file; the .bak copy is intact.
            let bak = file.with_extension("bak");
            match fs::read(&bak).ok().and_then(|b| serde_json::from_slice(&b).ok()) {
                Some(v) => {
                    warnings.push(format!("{} 的书签文件损坏，已回退到备份", label));
                    v
                }
                None => {
                    warnings.push(format!("{} 的书签文件无法解析", label));
                    return 0;
                }
            }
        }
    };
    let Some(roots) = json.get("roots").and_then(Value::as_object) else {
        warnings.push(format!("{} 的书签文件缺少 roots 节点", label));
        return 0;
    };
    for (root_key, root_label) in ROOTS {
        let Some(root) = roots.get(root_key) else { continue };
        // Start the chain at the friendly root label so paths always say
        // which section they came from, e.g. "其他收藏夹 / 开发 / Rust".
        let mut chain: Vec<String> = vec![root_label.to_string()];
        if let Some(children) = root.get("children").and_then(Value::as_array) {
            let mut ctx = WalkContext {
                profile: dir,
                profile_label: label,
                root: root_key,
                root_label,
                seen,
                out,
            };
            for child in children {
                walk(child, &mut chain, &mut ctx);
            }
        }
    }
    out.len() - before
}

fn fingerprint(profiles: &[(String, PathBuf)]) -> u64 {
    let mut hasher = std::collections::hash_map::DefaultHasher::new();
    for (_, path) in profiles {
        if let Ok(meta) = fs::metadata(path) {
            path.to_string_lossy().hash(&mut hasher);
            meta.len().hash(&mut hasher);
            if let Ok(modified) = meta.modified() {
                if let Ok(dur) = modified.duration_since(UNIX_EPOCH) {
                    dur.as_nanos().hash(&mut hasher);
                }
            }
        }
    }
    hasher.finish()
}

pub fn scan() -> Snapshot {
    let mut warnings = Vec::new();
    let Some(user_data) = edge_user_data_dir() else {
        return Snapshot {
            warnings: vec!["未找到 Edge 用户数据目录".into()],
            ..Default::default()
        };
    };

    let labels = profile_labels(&user_data);
    let dirs = profile_dirs(&user_data);
    if dirs.is_empty() {
        return Snapshot {
            source: user_data.to_string_lossy().to_string(),
            warnings: vec!["没有找到任何含书签的 Edge 配置文件".into()],
            ..Default::default()
        };
    }

    let files: Vec<(String, PathBuf)> = dirs
        .iter()
        .map(|d| (d.clone(), user_data.join(d).join("Bookmarks")))
        .collect();

    let mut bookmarks: Vec<Bookmark> = Vec::new();
    let mut seen: HashMap<String, usize> = HashMap::new();
    let mut profiles: Vec<ProfileInfo> = Vec::new();

    for dir in &dirs {
        let label = labels.get(dir).cloned().unwrap_or_else(|| dir.clone());
        let file = user_data.join(dir).join("Bookmarks");
        let count = parse_profile_file(dir, &label, &file, &mut seen, &mut bookmarks, &mut warnings);
        profiles.push(ProfileInfo {
            dir: dir.clone(),
            label,
            count,
        });
    }

    bookmarks.sort_by(|a, b| b.date_added_ms.cmp(&a.date_added_ms));

    Snapshot {
        bookmarks,
        profiles,
        revision: fingerprint(&files),
        source: user_data.to_string_lossy().to_string(),
        warnings,
    }
}

/// Fingerprint of the bookmark files, without parsing them. The UI polls this
/// so an idle cycle costs a couple of `metadata` calls instead of a full index.
pub fn current_revision() -> u64 {
    let Some(user_data) = edge_user_data_dir() else {
        return 0;
    };
    let files: Vec<(String, PathBuf)> = profile_dirs(&user_data)
        .into_iter()
        .map(|dir| {
            let path = user_data.join(&dir).join("Bookmarks");
            (dir, path)
        })
        .collect();
    fingerprint(&files)
}

static CACHE: Mutex<Option<(u64, Snapshot)>> = Mutex::new(None);

fn escape_html(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for ch in text.chars() {
        match ch {
            '&' => out.push_str("&amp;"),
            '<' => out.push_str("&lt;"),
            '>' => out.push_str("&gt;"),
            '"' => out.push_str("&quot;"),
            _ => out.push(ch),
        }
    }
    out
}

/// Writes a Netscape-format bookmarks file (importable by Edge/Chrome/Firefox)
/// into the user's Downloads folder and returns its path.
pub fn export_html() -> Result<String, String> {
    let snapshot = scan_cached();
    if snapshot.bookmarks.is_empty() {
        return Err("没有可导出的书签".into());
    }

    let mut html = String::from(
        "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n",
    );
    for bookmark in &snapshot.bookmarks {
        html.push_str(&format!(
            "    <DT><A HREF=\"{}\" ADD_DATE=\"{}\">{}</A>\n",
            escape_html(&bookmark.url),
            bookmark.date_added_ms.max(0) / 1000,
            escape_html(&bookmark.title)
        ));
        html.push_str(&format!(
            "    <DD>{}\n",
            escape_html(&bookmark.path)
        ));
    }
    html.push_str("</DL><p>\n");

    let base = std::env::var("USERPROFILE")
        .map(PathBuf::from)
        .unwrap_or_else(|_| std::env::temp_dir());
    let downloads = base.join("Downloads");
    let target = downloads.join(format!(
        "lumen-{}.html",
        std::time::SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map(|d| d.as_secs())
            .unwrap_or_default()
    ));
    fs::create_dir_all(&downloads).ok();
    fs::write(&target, html).map_err(|err| format!("写入失败：{err}"))?;
    Ok(target.to_string_lossy().to_string())
}

/// Re-scan only when a bookmarks file changed on disk, so a 4s poll from the
/// UI stays nearly free.
pub fn scan_cached() -> Snapshot {
    let Some(user_data) = edge_user_data_dir() else {
        return Snapshot {
            warnings: vec!["未找到 Edge 用户数据目录".into()],
            ..Default::default()
        };
    };
    let files: Vec<(String, PathBuf)> = profile_dirs(&user_data)
        .into_iter()
        .map(|d| {
            let path = user_data.join(&d).join("Bookmarks");
            (d, path)
        })
        .collect();
    let revision = fingerprint(&files);

    if let Ok(guard) = CACHE.lock() {
        if let Some((cached_revision, snapshot)) = guard.as_ref() {
            if *cached_revision == revision && revision != 0 {
                return snapshot.clone();
            }
        }
    }

    let snapshot = scan();
    if let Ok(mut guard) = CACHE.lock() {
        *guard = Some((snapshot.revision, snapshot.clone()));
    }
    snapshot
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> serde_json::Value {
        serde_json::json!({
            "roots": {
                "bookmark_bar": {
                    "type": "folder", "name": "书签栏",
                    "children": [
                        {"type": "url", "name": "Rust", "url": "https://www.rust-lang.org/", "guid": "a", "date_added": "13300000000000000"},
                        {"type": "folder", "name": "开发", "children": [
                            {"type": "url", "name": "Docs", "url": "https://doc.rust-lang.org/", "guid": "b"}
                        ]}
                    ]
                },
                "other": {"type": "folder", "name": "其他", "children": [
                    {"type": "url", "name": "Rust dup", "url": "https://www.rust-lang.org", "guid": "c"},
                    {"type": "url", "name": "JS", "url": "javascript:alert(1)", "guid": "d"}
                ]},
                "synced": {"type": "folder", "children": []},
                "workspaces_v2": {"type": "folder", "children": []}
            }
        })
    }

    #[test]
    fn flattens_and_dedupes_across_roots() {
        let mut out = Vec::new();
        let mut seen = HashMap::new();
        let mut warnings = Vec::new();
        let dir = std::env::temp_dir().join("lumen_parse_test");
        fs::create_dir_all(&dir).unwrap();
        let file = dir.join("Bookmarks");
        fs::write(&file, serde_json::to_vec(&sample()).unwrap()).unwrap();

        let count = parse_profile_file("Default", "默认", &file, &mut seen, &mut out, &mut warnings);

        assert_eq!(count, 2, "javascript: urls are skipped and duplicates collapsed");
        assert_eq!(out[0].title, "Rust");
        assert_eq!(out[0].path, "收藏夹栏");
        assert_eq!(out[0].duplicates, 1);
        assert_eq!(out[0].path_parts, vec!["收藏夹栏".to_string()]);
        assert_eq!(out[1].path, "收藏夹栏 / 开发");
        assert_eq!(
            out[1].path_parts,
            vec!["收藏夹栏".to_string(), "开发".to_string()]
        );
        assert!(warnings.is_empty());
    }

    #[test]
    fn falls_back_to_bak_file() {
        let dir = std::env::temp_dir().join("lumen_bak_test");
        fs::create_dir_all(&dir).unwrap();
        let file = dir.join("Bookmarks");
        fs::write(&file, b"{ broken").unwrap();
        fs::write(dir.join("Bookmarks.bak"), serde_json::to_vec(&sample()).unwrap()).unwrap();

        let mut out = Vec::new();
        let mut seen = HashMap::new();
        let mut warnings = Vec::new();
        let count = parse_profile_file("Default", "默认", &file, &mut seen, &mut out, &mut warnings);

        assert_eq!(count, 2);
        assert_eq!(warnings.len(), 1);
    }

    #[test]
    fn unicode_titles_survive() {
        let mut out = Vec::new();
        let mut seen = HashMap::new();
        let mut warnings = Vec::new();
        let json = serde_json::json!({"roots": {"bookmark_bar": {"type": "folder", "children": [
            {"type": "url", "name": "哔哩哔哩", "url": "https://www.bilibili.com/"}
        ]}}});
        let dir = std::env::temp_dir().join("lumen_unicode_test");
        fs::create_dir_all(&dir).unwrap();
        let file = dir.join("Bookmarks");
        fs::write(&file, serde_json::to_vec(&json).unwrap()).unwrap();
        parse_profile_file("Default", "默认", &file, &mut seen, &mut out, &mut warnings);
        assert_eq!(out[0].title, "哔哩哔哩");
    }

    /// Reads the real Edge profile on this machine. Opt-in because it depends
    /// on the host having Edge bookmarks installed.
    #[test]
    #[ignore = "requires a live Edge profile"]
    fn scans_live_profile_without_duplicates() {
        let snapshot = scan();
        println!(
            "source={} profiles={} bookmarks={} warnings={:?}",
            snapshot.source,
            snapshot.profiles.len(),
            snapshot.bookmarks.len(),
            snapshot.warnings
        );
        assert!(!snapshot.bookmarks.is_empty(), "no bookmarks parsed");

        let mut seen = std::collections::HashSet::new();
        for bookmark in &snapshot.bookmarks {
            assert!(
                seen.insert(normalize_url(&bookmark.url)),
                "duplicate url survived de-duplication: {}",
                bookmark.url
            );
            assert!(!bookmark.path.is_empty(), "empty path for {}", bookmark.url);
            assert!(!bookmark.profile.is_empty(), "empty profile for {}", bookmark.url);
        }
    }
}
