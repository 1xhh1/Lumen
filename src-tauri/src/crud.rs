//! Bookmark creation, editing, moving, deletion and folder maintenance.
//!
//! Every mutation follows the same safe sequence used by `page::add_bookmark`:
//! copy the live file into `%APPDATA%\Lumen\backups`, write a temp file, then
//! atomically replace the original. All work is blocking and expected to run on
//! the blocking pool.
//!
//! Two addressing modes are understood by the tree walker:
//! - `id`: Edge GUIDs (falling back to the numeric id) as produced by the
//!   snapshot parser. These are stable and preferred whenever available.
//! - `path`: `[rootLabel, folder, ...]` names, used when the caller only knows
//!   a folder location (adding into an empty folder, for example).

use serde::Serialize;
use serde_json::Value;
use std::fs;
use std::path::PathBuf;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::bookmarks::edge_user_data_dir;

/// Chrome/Edge timestamps count microseconds since 1601-01-01.
const CHROME_EPOCH_OFFSET_MS: u64 = 11_644_473_600_000;

const ROOT_KEYS: [(&str, &str); 4] = [
    ("收藏夹栏", "bookmark_bar"),
    ("其他收藏夹", "other"),
    ("移动设备书签", "synced"),
    ("工作区", "workspaces_v2"),
];

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct MutateResult {
    pub ok: bool,
    pub message: String,
    /// False when Edge overwrote the file after our write (running browser).
    pub verified: bool,
    pub backup: String,
}

struct Target {
    profile_dir: String,
    file: PathBuf,
    original: Vec<u8>,
    json: Value,
}

fn backup_dir() -> PathBuf {
    let base = std::env::var("APPDATA")
        .map(PathBuf::from)
        .unwrap_or_else(|_| std::env::temp_dir());
    base.join("Lumen").join("backups")
}

fn now_millis() -> u128 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis())
        .unwrap_or_default()
}

fn chrome_time_now() -> String {
    ((now_millis() as u64 + CHROME_EPOCH_OFFSET_MS) * 1000).to_string()
}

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

fn fail(message: impl Into<String>) -> MutateResult {
    MutateResult {
        ok: false,
        message: message.into(),
        ..Default::default()
    }
}

impl Target {
    fn load(profile: &str) -> Result<Self, MutateResult> {
        let Some(user_data) = edge_user_data_dir() else {
            return Err(fail("未找到 Edge 用户数据目录"));
        };
        let profile_dir = if profile.is_empty() { "Default" } else { profile };
        let file = user_data.join(profile_dir).join("Bookmarks");
        let Ok(original) = fs::read(&file) else {
            return Err(fail(format!("无法读取 {}", file.display())));
        };
        let Ok(json) = serde_json::from_slice::<Value>(&original) else {
            return Err(fail("书签文件无法解析"));
        };
        Ok(Target {
            profile_dir: profile_dir.to_string(),
            file,
            original,
            json,
        })
    }

    /// Always backs up first, then writes atomically. `expect_url`, when given,
    /// is re-checked after the write to catch Edge overwriting the file.
    fn commit(self, success: &str, expect_url: Option<&str>, deleted_url: Option<&str>) -> MutateResult {
        let backup_dir = backup_dir();
        let _ = fs::create_dir_all(&backup_dir);
        let backup_path = backup_dir.join(format!("Bookmarks-{}-{}.json", self.profile_dir, now_millis()));
        let _ = fs::write(&backup_path, &self.original);

        let serialized = match serde_json::to_vec(&self.json) {
            Ok(bytes) => bytes,
            Err(err) => return fail(format!("序列化失败：{err}")),
        };
        let tmp = self.file.with_extension("lumen-tmp");
        if let Err(err) = fs::write(&tmp, &serialized) {
            return fail(format!("写入失败：{err}"));
        }
        if let Err(err) = fs::rename(&tmp, &self.file) {
            let _ = fs::remove_file(&tmp);
            return fail(format!("替换书签文件失败：{err}"));
        }

        // Edge may rewrite the file from memory shortly after; confirm the change stuck.
        std::thread::sleep(std::time::Duration::from_millis(700));
        let fresh = fs::read(&self.file)
            .ok()
            .and_then(|raw| serde_json::from_slice::<Value>(&raw).ok());
        let verified = match fresh {
            Some(json) => match node_state(&json, expect_url, deleted_url) {
                Some(seen) => seen,
                None => true,
            },
            None => false,
        };

        let message = if verified {
            success.to_string()
        } else {
            format!("{success}，但 Edge 已覆盖文件；请重启 Edge 后重试")
        };
        MutateResult {
            ok: verified,
            message,
            verified,
            backup: backup_path.to_string_lossy().to_string(),
        }
    }
}

/// Returns `Some(true)` when an expected URL is present (or the deleted one gone).
fn node_state(json: &Value, expect_url: Option<&str>, deleted_url: Option<&str>) -> Option<bool> {
    let roots = json.get("roots")?.as_object()?;
    let mut urls: Vec<String> = Vec::new();
    for (_, root) in roots {
        collect_url_strings(root, &mut urls);
    }
    if let Some(url) = expect_url {
        let key = url.trim().trim_end_matches('/');
        return Some(urls.iter().any(|u| u.trim_end_matches('/') == key));
    }
    deleted_url.map(|url| {
        let key = url.trim().trim_end_matches('/');
        !urls.iter().any(|u| u.trim_end_matches('/') == key)
    })
}

fn collect_url_strings(node: &Value, out: &mut Vec<String>) {
    if node.get("type").and_then(Value::as_str) == Some("url") {
        if let Some(url) = node.get("url").and_then(Value::as_str) {
            out.push(url.to_string());
        }
        return;
    }
    if let Some(children) = node.get("children").and_then(Value::as_array) {
        for child in children {
            collect_url_strings(child, out);
        }
    }
}

fn node_guid(node: &Value) -> String {
    node.get("guid")
        .or_else(|| node.get("id"))
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string()
}

fn node_id(node: &Value) -> Option<u64> {
    node.get("id").and_then(Value::as_str).and_then(|s| s.parse::<u64>().ok())
}

fn max_id(node: &Value, max: &mut u64) {
    if let Some(id) = node_id(node) {
        *max = (*max).max(id);
    }
    if let Some(children) = node.get("children").and_then(Value::as_array) {
        for child in children {
            max_id(child, max);
        }
    }
}

/// Index path (`vec![]` = the node itself) to the child whose GUID matches.
fn find_by_id(node: &Value, id: &str, path: &mut Vec<usize>) -> bool {
    if let Some(children) = node.get("children").and_then(Value::as_array) {
        for (index, child) in children.iter().enumerate() {
            if node_guid(child) == id {
                path.push(index);
                return true;
            }
            path.push(index);
            if find_by_id(child, id, path) {
                return true;
            }
            path.pop();
        }
    }
    false
}

fn node_at<'a>(node: &'a Value, path: &[usize]) -> Option<&'a Value> {
    let Some((&head, tail)) = path.split_first() else {
        return Some(node);
    };
    node.get("children")?.as_array()?.get(head).and_then(|child| node_at(child, tail))
}

fn node_at_mut<'a>(node: &'a mut Value, path: &[usize]) -> Option<&'a mut Value> {
    let Some((&head, tail)) = path.split_first() else {
        return Some(node);
    };
    let children = node.get_mut("children")?.as_array_mut()?;
    children.get_mut(head).and_then(|child| node_at_mut(child, tail))
}

fn parent_of_mut<'a>(node: &'a mut Value, path: &[usize]) -> Option<&'a mut Vec<Value>> {
    let (&last, parent_path) = path.split_last()?;
    let parent = node_at_mut(node, parent_path)?;
    let children = parent.get_mut("children")?.as_array_mut()?;
    if last < children.len() {
        Some(children)
    } else {
        None
    }
}

fn key_of_root_label(label: &str) -> Option<&'static str> {
    ROOT_KEYS.iter().find(|(name, _)| *name == label).map(|(_, key)| *key)
}

fn root_label_of_key(key: &str) -> &'static str {
    ROOT_KEYS
        .iter()
        .find(|(_, k)| *k == key)
        .map(|(label, _)| *label)
        .unwrap_or("收藏夹栏")
}

/// Resolves `[root, sub, ...]` names into `(root_key, indexes within root)`.
fn resolve_path(json: &Value, parts: &[String]) -> Result<(String, Vec<usize>), String> {
    let (root_label, rest): (&str, &[String]) = match parts.split_first() {
        Some((label, rest)) if key_of_root_label(label).is_some() => (label.as_str(), rest),
        _ => ("收藏夹栏", parts),
    };
    let root_key = key_of_root_label(root_label).unwrap_or("bookmark_bar");
    let roots = json.get("roots").and_then(Value::as_object).ok_or("书签文件缺少 roots")?;
    let root = roots.get(root_key).ok_or_else(|| format!("找不到根节点 {root_key}"))?;

    let mut path = Vec::new();
    let mut current = root;
    for part in rest {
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
    Ok((root_key.to_string(), path))
}

fn clean_url(url: &str) -> Option<String> {
    let trimmed = url.trim();
    let lower = trimmed.to_ascii_lowercase();
    if lower.starts_with("http://") || lower.starts_with("https://") {
        Some(trimmed.to_string())
    } else {
        None
    }
}

fn normalize_folder_name(name: &str) -> String {
    name.trim().to_string()
}

fn folder_label(root_key: &str, path: &[String]) -> String {
    let mut label = root_label_of_key(root_key).to_string();
    for part in path {
        label.push_str(" / ");
        label.push_str(part);
    }
    label
}

/// Registers a newly created folder so `date_modified` is also refreshed.
fn touch_folder(node: &mut Value) {
    if let Some(object) = node.as_object_mut() {
        object.insert("date_modified".into(), Value::String(chrome_time_now()));
    }
}

fn highest_id(json: &Value) -> u64 {
    let mut highest = 0u64;
    if let Some(roots) = json.get("roots").and_then(Value::as_object) {
        for (_, value) in roots {
            max_id(value, &mut highest);
        }
    }
    highest
}

// ------------------------------------------------------------------ commands

pub fn create_folder(profile: &str, folder_path: &[String], name: &str) -> MutateResult {
    let name = normalize_folder_name(name);
    if name.is_empty() {
        return fail("文件夹名称不能为空");
    }
    if name.contains('/') {
        return fail("文件夹名称不能包含 /");
    }
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let (root_key, path) = match resolve_path(&target.json, folder_path) {
        Ok(resolved) => resolved,
        Err(message) => return fail(message),
    };

    let highest = highest_id(&target.json);
    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(parent) = node_at_mut(root, &path) else {
        return fail("文件夹结构异常");
    };

    let children_exist = parent
        .get("children")
        .and_then(Value::as_array)
        .map(|children| {
            children.iter().any(|child| {
                child.get("type").and_then(Value::as_str) == Some("folder")
                    && child.get("name").and_then(Value::as_str) == Some(name.as_str())
            })
        })
        .unwrap_or(false);
    if children_exist {
        return fail(format!("「{name}」已存在"));
    }

    let folder_json = serde_json::json!({
        "children": [],
        "date_added": chrome_time_now(),
        "date_last_used": "0",
        "date_modified": chrome_time_now(),
        "guid": new_guid(),
        "id": (highest + 1).to_string(),
        "name": name,
        "type": "folder",
    });
    if let Some(list) = parent.get_mut("children").and_then(Value::as_array_mut) {
        list.push(folder_json);
    } else if let Some(object) = parent.as_object_mut() {
        object.insert("children".into(), Value::Array(vec![folder_json]));
    }
    touch_folder(parent);

    let mut full = folder_path.to_vec();
    if full.is_empty() {
        full.push(root_label_of_key(&root_key).to_string());
    }
    full.push(name.clone());
    let label = full.join(" / ");
    target.commit(&format!("已创建文件夹「{label}」"), None, None)
}

pub fn add_bookmark(
    profile: &str,
    folder_path: &[String],
    url: &str,
    title: &str,
) -> MutateResult {
    let Some(url) = clean_url(url) else {
        return fail("只支持 http/https 链接");
    };
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let (root_key, path) = match resolve_path(&target.json, folder_path) {
        Ok(resolved) => resolved,
        Err(message) => return fail(message),
    };
    let highest = highest_id(&target.json);
    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(folder) = node_at_mut(root, &path) else {
        return fail("文件夹结构异常");
    };

    let already = folder
        .get("children")
        .and_then(Value::as_array)
        .map(|children| {
            children.iter().any(|child| {
                child.get("type").and_then(Value::as_str) == Some("url")
                    && child
                        .get("url")
                        .and_then(Value::as_str)
                        .map(|u| u.trim().trim_end_matches('/') == url.trim_end_matches('/'))
                        .unwrap_or(false)
            })
        })
        .unwrap_or(false);
    let label = folder_label(&root_key, folder_path);
    if already {
        return MutateResult {
            ok: true,
            message: format!("该链接已在「{label}」中"),
            verified: true,
            ..Default::default()
        };
    }

    let display_title = if title.trim().is_empty() { url.as_str() } else { title.trim() };
    let node_json = serde_json::json!({
        "date_added": chrome_time_now(),
        "date_last_used": "0",
        "guid": new_guid(),
        "id": (highest + 1).to_string(),
        "name": display_title,
        "type": "url",
        "url": url,
    });
    if let Some(list) = folder.get_mut("children").and_then(Value::as_array_mut) {
        list.push(node_json);
    } else if let Some(object) = folder.as_object_mut() {
        object.insert("children".into(), Value::Array(vec![node_json]));
    }
    touch_folder(folder);

    target.commit(&format!("已添加到「{label}」"), Some(&url), None)
}

pub fn update_bookmark(
    profile: &str,
    id: &str,
    title: Option<&str>,
    url: Option<&str>,
) -> MutateResult {
    if id.trim().is_empty() {
        return fail("缺少书签标识");
    }
    let new_url = match url.map(|u| clean_url(u)) {
        Some(None) => return fail("只支持 http/https 链接"),
        Some(Some(url)) => Some(url),
        None => None,
    };
    let new_title = title.map(|t| t.trim().to_string());

    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let Some(roots) = target.json.get("roots").and_then(Value::as_object) else {
        return fail("书签文件缺少 roots");
    };
    let mut found: Option<(String, Vec<usize>)> = None;
    for (root_key, root) in roots {
        let mut local: Vec<usize> = Vec::new();
        if find_by_id(root, id, &mut local) {
            found = Some((root_key.clone(), local));
            break;
        }
    }
    let Some((root_key, local)) = found else {
        return fail("书签已不存在，可能已被修改，请重新扫描");
    };

    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(node) = node_at_mut(root, &local) else {
        return fail("书签结构异常");
    };
    let Some(object) = node.as_object_mut() else {
        return fail("书签结构异常");
    };
    // Only web bookmarks carry a name/url pair worth editing.
    if object.get("type").and_then(Value::as_str) != Some("url") {
        return fail("只能编辑网址类型的书签");
    }
    if let Some(title) = new_title {
        if title.is_empty() {
            return fail("标题不能为空");
        }
        object.insert("name".into(), Value::String(title));
    }
    if let Some(url) = &new_url {
        object.insert("url".into(), Value::String(url.clone()));
    }
    if let Some(parent) = {
        let mut parent_path = local.clone();
        parent_path.pop();
        node_at_mut(root, &parent_path)
    } {
        touch_folder(parent);
    }

    target.commit("书签已更新", new_url.as_deref(), None)
}

pub fn delete_bookmark(profile: &str, id: &str) -> MutateResult {
    if id.trim().is_empty() {
        return fail("缺少书签标识");
    }
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let Some(roots) = target.json.get("roots").and_then(Value::as_object) else {
        return fail("书签文件缺少 roots");
    };
    let mut found: Option<(String, Vec<usize>, String)> = None;
    for (root_key, root) in roots {
        let mut local = Vec::new();
        if find_by_id(root, id, &mut local) {
            let url = node_at(root, &local)
                .and_then(|node| node.get("url"))
                .and_then(Value::as_str)
                .unwrap_or("")
                .to_string();
            found = Some((root_key.clone(), local, url));
            break;
        }
    }
    let Some((root_key, local, url)) = found else {
        return fail("书签已不存在，可能已被修改，请重新扫描");
    };

    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(children) = parent_of_mut(root, &local) else {
        return fail("书签结构异常");
    };
    let index = *local.last().unwrap_or(&0);
    children.remove(index);
    if let Some(parent) = {
        let mut parent_path = local.clone();
        parent_path.pop();
        node_at_mut(root, &parent_path)
    } {
        touch_folder(parent);
    }

    target.commit("书签已删除", None, Some(&url))
}

pub fn move_bookmark(profile: &str, id: &str, folder_path: &[String]) -> MutateResult {
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let (root_key, dest_path) = match resolve_path(&target.json, folder_path) {
        Ok(resolved) => resolved,
        Err(message) => return fail(message),
    };

    // Locate the node first; remember its GUID so the copy keeps its identity.
    let Some(roots) = target.json.get("roots").and_then(Value::as_object) else {
        return fail("书签文件缺少 roots");
    };
    let mut source: Option<(String, Vec<usize>, Value)> = None;
    for (key, root) in roots {
        let mut local = Vec::new();
        if find_by_id(root, id, &mut local) {
            let node = node_at(root, &local).cloned().unwrap_or(Value::Null);
            source = Some((key.clone(), local, node));
            break;
        }
    }
    let Some((src_key, src_path, node)) = source else {
        return fail("书签已不存在，可能已被修改，请重新扫描");
    };
    // Same root and the same parent chain: already in the destination folder.
    let src_parent: Vec<usize> = src_path[..src_path.len().saturating_sub(1)].to_vec();
    if src_key == root_key && src_parent == dest_path {
        return fail("书签已在该文件夹中");
    }

    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let url = node.get("url").and_then(Value::as_str).unwrap_or("").to_string();

    if let Some(src_root) = roots.get_mut(&src_key) {
        if let Some(children) = parent_of_mut(src_root, &src_path) {
            let index = *src_path.last().unwrap_or(&0);
            if index < children.len() {
                children.remove(index);
            }
            let mut parent_path = src_path.clone();
            parent_path.pop();
            if let Some(parent) = node_at_mut(src_root, &parent_path) {
                touch_folder(parent);
            }
        }
    }

    if let Some(dest_root) = roots.get_mut(&root_key) {
        if let Some(folder) = node_at_mut(dest_root, &dest_path) {
            if let Some(list) = folder.get_mut("children").and_then(Value::as_array_mut) {
                list.push(node);
            } else if let Some(object) = folder.as_object_mut() {
                object.insert("children".into(), Value::Array(vec![node]));
            }
            touch_folder(folder);
        }
    }

    let label = folder_label(&root_key, folder_path);
    target.commit(&format!("已移动到「{label}」"), Some(&url), None)
}

pub fn rename_folder(profile: &str, folder_path: &[String], name: &str) -> MutateResult {
    let name = normalize_folder_name(name);
    if name.is_empty() {
        return fail("文件夹名称不能为空");
    }
    if name.contains('/') {
        return fail("文件夹名称不能包含 /");
    }
    if folder_path.is_empty() {
        return fail("根目录不能重命名");
    }
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let (root_key, path) = match resolve_path(&target.json, folder_path) {
        Ok(resolved) => resolved,
        Err(message) => return fail(message),
    };
    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(node) = node_at_mut(root, &path) else {
        return fail("文件夹已不存在，请重新扫描");
    };
    let Some(object) = node.as_object_mut() else {
        return fail("文件夹结构异常");
    };
    if object.get("type").and_then(Value::as_str) != Some("folder") {
        return fail("只能重命名文件夹");
    }
    object.insert("name".into(), Value::String(name.clone()));
    object.insert("date_modified".into(), Value::String(chrome_time_now()));
    target.commit(&format!("文件夹已重命名为「{name}」"), None, None)
}

/// Removes a folder (and everything in it). Deleting a bookmark bar's direct
/// children only, never the root node itself.
pub fn delete_folder(profile: &str, folder_path: &[String]) -> MutateResult {
    if folder_path.is_empty() {
        return fail("根目录不能删除");
    }
    let mut target = match Target::load(profile) {
        Ok(target) => target,
        Err(result) => return result,
    };
    let (root_key, path) = match resolve_path(&target.json, folder_path) {
        Ok(resolved) => resolved,
        Err(message) => return fail(message),
    };
    if path.is_empty() {
        return fail("根目录不能删除");
    }
    let name = folder_path.last().cloned().unwrap_or_default();
    let Some(roots) = target.json.get_mut("roots").and_then(Value::as_object_mut) else {
        return fail("书签文件缺少 roots");
    };
    let Some(root) = roots.get_mut(&root_key) else {
        return fail(format!("找不到根节点 {root_key}"));
    };
    let Some(children) = parent_of_mut(root, &path) else {
        return fail("文件夹已不存在，请重新扫描");
    };
    let index = *path.last().unwrap_or(&0);
    children.remove(index);
    let mut parent_path = path.clone();
    parent_path.pop();
    if let Some(parent) = node_at_mut(root, &parent_path) {
        touch_folder(parent);
    }
    target.commit(&format!("已删除文件夹「{name}」及其中内容"), None, None)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Shared crate-wide env lock; see the note in `page::tests`.
    use crate::page::tests::env_lock;

    fn setup(name: &str) -> (PathBuf, PathBuf) {
        let dir = std::env::temp_dir().join(name);
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("Default")).unwrap();
        let sample = serde_json::json!({
            "roots": {
                "bookmark_bar": {"type": "folder", "name": "书签栏", "children": [
                    {"type": "folder", "name": "开发", "guid": "dev", "id": "2", "children": []}
                ]},
                "other": {"type": "folder", "children": []},
                "synced": {"type": "folder", "children": []}
            }
        });
        let file = dir.join("Default").join("Bookmarks");
        fs::write(&file, serde_json::to_vec(&sample).unwrap()).unwrap();
        std::env::set_var("LUMEN_EDGE_USER_DATA", &dir);
        (dir, file)
    }

    fn cleanup(dir: &PathBuf) {
        std::env::remove_var("LUMEN_EDGE_USER_DATA");
        let _ = fs::remove_dir_all(dir);
    }

    #[test]
    fn full_crud_round_trip() {
        let _guard = env_lock();
        let (dir, file) = setup("lumen_crud_test");

        let added = add_bookmark(
            "Default",
            &["收藏夹栏".to_string(), "开发".to_string()],
            "https://example.com/a",
            "Example A",
        );
        assert!(added.ok, "{}", added.message);
        assert!(added.verified, "{}", added.message);

        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let node = &fresh["roots"]["bookmark_bar"]["children"][0]["children"][0];
        assert_eq!(node["url"], "https://example.com/a");
        let guid = node["guid"].as_str().unwrap().to_string();

        let updated = update_bookmark("Default", &guid, Some("Renamed"), Some("https://example.com/b"));
        assert!(updated.ok, "{}", updated.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let node = &fresh["roots"]["bookmark_bar"]["children"][0]["children"][0];
        assert_eq!(node["name"], "Renamed");
        assert_eq!(node["url"], "https://example.com/b");

        let moved = move_bookmark("Default", &guid, &["收藏夹栏".to_string()]);
        assert!(moved.ok, "{}", moved.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let bar = fresh["roots"]["bookmark_bar"]["children"].as_array().unwrap();
        assert_eq!(bar.len(), 2, "bookmark should now sit directly in the bar");
        assert_eq!(bar[1]["url"], "https://example.com/b");

        let created = create_folder("Default", &["其他收藏夹".to_string()], "新目录");
        assert!(created.ok, "{}", created.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let other = fresh["roots"]["other"]["children"].as_array().unwrap();
        assert_eq!(other[0]["name"], "新目录");

        let renamed = rename_folder("Default", &["其他收藏夹".to_string(), "新目录".to_string()], "改名后");
        assert!(renamed.ok, "{}", renamed.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        assert_eq!(fresh["roots"]["other"]["children"][0]["name"], "改名后");

        let removed = delete_folder("Default", &["其他收藏夹".to_string(), "改名后".to_string()]);
        assert!(removed.ok, "{}", removed.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        assert!(fresh["roots"]["other"]["children"].as_array().unwrap().is_empty());

        let root_delete = delete_folder("Default", &["收藏夹栏".to_string()]);
        assert!(!root_delete.ok, "root deletion must be refused");

        let deleted = delete_bookmark("Default", &guid);
        assert!(deleted.ok, "{}", deleted.message);
        let fresh: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
        let bar = fresh["roots"]["bookmark_bar"]["children"].as_array().unwrap();
        assert_eq!(bar.len(), 1, "bookmark was not removed");

        assert!(PathBuf::from(&deleted.backup).is_file(), "backup missing");
        cleanup(&dir);
    }

    #[test]
    fn update_requires_http_url_and_existing_id() {
        let _guard = env_lock();
        let (dir, _file) = setup("lumen_crud_errors_test");
        let bad = add_bookmark("Default", &["收藏夹栏".to_string()], "javascript:alert(1)", "x");
        assert!(!bad.ok);
        let missing = update_bookmark("Default", "nope", Some("x"), None);
        assert!(!missing.ok);
        cleanup(&dir);
    }
}
