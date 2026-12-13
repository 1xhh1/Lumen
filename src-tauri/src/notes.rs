//! Quick notes ("便签"): small texts the user jots into the launcher's search
//! box and manages in a sidebar section.
//!
//! Storage mirrors the bookmark backups in `page.rs`: a `notes.json` under
//! `%APPDATA%\Lumen`, written atomically (temp file + rename). A corrupt or
//! unreadable file degrades to an empty list and is surfaced to the UI as a
//! warning instead of taking the whole section down.

use serde::{Deserialize, Serialize};
use std::fs;
use std::path::PathBuf;
use std::sync::Mutex;
use std::time::{SystemTime, UNIX_EPOCH};

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
#[serde(rename_all = "camelCase")]
pub struct Note {
    /// Hand-written id (see `new_id`); no extra dependency for a uuid crate.
    pub id: String,
    pub content: String,
    pub pinned: bool,
    pub created_ms: i64,
    pub updated_ms: i64,
}

#[derive(Serialize, Clone, Default)]
#[serde(rename_all = "camelCase")]
pub struct NotesSnapshot {
    pub notes: Vec<Note>,
    /// Non-empty when the on-disk file existed but could not be parsed.
    #[serde(default)]
    pub warning: String,
}

/// Internal wire format for the tolerant parser: accepts either a bare list or
/// this wrapper shape.
#[derive(serde::Deserialize)]
struct NotesFile {
    #[serde(default)]
    notes: Vec<Note>,
}

/// Timestamp of the stored file, hashed so the UI can poll it cheaply (same
/// trick as `bookmarks.rs`). 0 when no file exists yet.
pub fn current_revision() -> u64 {
    match fs::metadata(&store_path()) {
        Ok(meta) => {
            let mut hash = meta.len();
            if let Ok(modified) = meta.modified() {
                if let Ok(dur) = modified.duration_since(UNIX_EPOCH) {
                    hash = hash.wrapping_add(dur.as_nanos() as u64).rotate_left(17);
                }
            }
            hash
        }
        Err(_) => 0,
    }
}

/// `%APPDATA%\Lumen\notes.json`; LUMEN_NOTES_DIR points the tests elsewhere.
pub fn store_path() -> PathBuf {
    if let Ok(dir) = std::env::var("LUMEN_NOTES_DIR") {
        return PathBuf::from(dir).join("notes.json");
    }
    let base = std::env::var("APPDATA")
        .map(PathBuf::from)
        .unwrap_or_else(|_| std::env::temp_dir());
    base.join("Lumen").join("notes.json")
}

fn new_id(now_ms: i64) -> String {
    // mixnow pushes a global counter into the seed so two notes created within
    // the same millisecond still get different ids (tests add in tight loops).
    static COUNTER: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    let tick = COUNTER.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let seed = (now_ms as u64)
        ^ (std::process::id() as u64).rotate_left(32)
        ^ tick.rotate_left(48);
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
    format!("n-{}{}{}", &hex[0..8], &hex[8..16], &hex[16..24])
}

fn now_ms() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_millis() as i64)
        .unwrap_or_default()
}

/// Parses `notes.json` content. A corrupt payload yields an empty list; the
/// caller attaches the warning so the UI can tell the user.
fn parse(raw: &[u8]) -> Result<Vec<Note>, String> {
    if raw.iter().all(|b| b.is_ascii_whitespace()) {
        return Ok(Vec::new());
    }
    // Accept both a bare list and {"notes": [...]} for robustness.
    if let Ok(list) = serde_json::from_slice::<Vec<Note>>(raw) {
        return Ok(list);
    }
    match serde_json::from_slice::<NotesFile>(raw) {
        Ok(file) => Ok(file.notes),
        Err(err) => Err(err.to_string()),
    }
}

/// Loads the notes. When the file is corrupt the warning travels with the
/// (empty) list so the UI can show a hint instead of failing.
pub fn load() -> NotesSnapshot {
    let path = store_path();
    match fs::read(&path) {
        Ok(raw) => match parse(&raw) {
            Ok(notes) => NotesSnapshot {
                notes,
                warning: String::new(),
            },
            Err(err) => NotesSnapshot {
                notes: Vec::new(),
                warning: format!("便签文件损坏，已按空列表处理：{err}"),
            },
        },
        Err(_) => NotesSnapshot::default(),
    }
}

/// Atomic write: temp file in the same directory, then rename over the target.
/// Never leaves a half-written notes.json behind.
pub fn save(notes: &[Note]) -> Result<(), String> {
    use std::io::Write;
    let path = store_path();
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|err| format!("创建目录失败：{err}"))?;
    }
    let serialized = serde_json::to_vec_pretty(notes).map_err(|err| format!("序列化失败：{err}"))?;
    let tmp = path.with_extension("lumen-notes-tmp");
    {
        let mut file = fs::File::create(&tmp).map_err(|err| format!("写入失败：{err}"))?;
        file.write_all(&serialized)
            .map_err(|err| format!("写入失败：{err}"))?;
        file.sync_all().ok();
    }
    fs::rename(&tmp, &path).map_err(|err| {
        let _ = fs::remove_file(&tmp);
        format!("替换便签文件失败：{err}")
    })
}

static CACHE: Mutex<Option<CacheEntry>> = Mutex::new(None);

#[derive(Clone)]
struct CacheEntry {
    revision: u64,
    snapshot: NotesSnapshot,
}

/// Cached read for the polling/list path. The entry stores the revision the
/// snapshot came from; a changed mtime/size invalidates it. Mutators drop the
/// cache entirely, so the next read re-parses the fresh file.
pub fn load_cached() -> NotesSnapshot {
    let revision = current_revision();
    if let Ok(guard) = CACHE.lock() {
        if let Some(entry) = guard.as_ref() {
            if entry.revision == revision {
                return entry.snapshot.clone();
            }
        }
    }
    let snapshot = load();
    if let Ok(mut guard) = CACHE.lock() {
        // The file may have changed between load() and now; record what we
        // actually saw at read time so the next call re-checks.
        *guard = Some(CacheEntry {
            revision,
            snapshot: snapshot.clone(),
        });
    }
    snapshot
}

fn invalidate() {
    if let Ok(mut guard) = CACHE.lock() {
        *guard = None;
    }
}

fn persist(mutated: impl FnOnce(&mut Vec<Note>)) -> NotesSnapshot {
    let mut snapshot = load();
    mutated(&mut snapshot.notes);
    if let Err(err) = save(&snapshot.notes) {
        return NotesSnapshot {
            notes: snapshot.notes,
            warning: err,
        };
    }
    invalidate();
    snapshot.warning = String::new();
    snapshot
}

pub fn add(content: &str) -> NotesSnapshot {
    let stamp = now_ms();
    persist(|notes| {
        notes.insert(
            0,
            Note {
                id: new_id(stamp),
                content: content.trim().to_string(),
                pinned: false,
                created_ms: stamp,
                updated_ms: stamp,
            },
        );
    })
}

pub fn update(id: &str, content: &str) -> NotesSnapshot {
    let stamp = now_ms();
    persist(|notes| {
        if let Some(note) = notes.iter_mut().find(|note| note.id == id) {
            note.content = content.trim().to_string();
            note.updated_ms = stamp;
        }
    })
}

pub fn toggle_pin(id: &str) -> NotesSnapshot {
    let stamp = now_ms();
    persist(|notes| {
        if let Some(note) = notes.iter_mut().find(|note| note.id == id) {
            note.pinned = !note.pinned;
            note.updated_ms = stamp;
        }
    })
}

pub fn delete(id: &str) -> NotesSnapshot {
    persist(|notes| notes.retain(|note| note.id != id))
}

/// `notes_copy` never touches the file; the frontend reads the clipboard text
/// from the returned snapshot. Keeping it Rust-side preserves the command
/// symmetry with the other mutators.
pub fn copy_text(id: &str) -> String {
    load_cached()
        .notes
        .iter()
        .find(|note| note.id == id)
        .map(|note| note.content.clone())
        .unwrap_or_default()
}

/// Sorted for display: pinned first, then newest edit on top.
pub fn sorted(snapshot: NotesSnapshot) -> NotesSnapshot {
    let mut notes = snapshot.notes;
    notes.sort_by(|a, b| {
        b.pinned
            .cmp(&a.pinned)
            .then_with(|| b.updated_ms.cmp(&a.updated_ms))
    });
    NotesSnapshot {
        notes,
        warning: snapshot.warning,
    }
}

/// Exposed for the `--dump-notes` CLI flag in `main.rs`.
pub fn dump() -> NotesSnapshot {
    sorted(load_cached())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::Path;

    /// Several tests redirect the notes store; keep them serial.
    static ENV_LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

    fn use_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(name);
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        std::env::set_var("LUMEN_NOTES_DIR", &dir);
        dir
    }

    fn clear_dir() {
        std::env::remove_var("LUMEN_NOTES_DIR");
    }

    #[test]
    fn parses_camel_case_list() {
        let raw = br#"[{"id":"n-1","content":"hello","pinned":true,"createdMs":10,"updatedMs":20}]"#;
        let notes = parse(raw).unwrap();
        assert_eq!(notes.len(), 1);
        assert_eq!(notes[0].id, "n-1");
        assert_eq!(notes[0].content, "hello");
        assert!(notes[0].pinned);
        assert_eq!(notes[0].created_ms, 10);
        assert_eq!(notes[0].updated_ms, 20);
    }

    #[test]
    fn parses_bare_object_wrapper() {
        let raw = br#"{"notes":[{"id":"n-2","content":"x","pinned":false,"createdMs":1,"updatedMs":2}]}"#;
        let notes = parse(raw).unwrap();
        assert_eq!(notes.len(), 1);
        assert_eq!(notes[0].id, "n-2");
    }

    #[test]
    fn corrupt_payload_reports_error() {
        assert!(parse(b"{ broken").is_err());
        // Whitespace-only counts as an empty store, not an error.
        assert_eq!(parse(b"  \n").unwrap().len(), 0);
    }

    #[test]
    fn id_shape_is_stable() {
        let id = new_id(1_700_000_000_000);
        assert!(id.starts_with("n-"));
        assert_eq!(id.len(), "n-".len() + 24);
        assert_ne!(new_id(1_700_000_000_000), id, "ids must not repeat");
    }

    #[test]
    fn sorted_puts_pinned_first_then_newest() {
        let snapshot = NotesSnapshot {
            notes: vec![
                Note { id: "a".into(), content: "old normal".into(), pinned: false, created_ms: 1, updated_ms: 100 },
                Note { id: "b".into(), content: "new normal".into(), pinned: false, created_ms: 2, updated_ms: 300 },
                Note { id: "c".into(), content: "pinned old".into(), pinned: true, created_ms: 3, updated_ms: 50 },
                Note { id: "d".into(), content: "pinned newer".into(), pinned: true, created_ms: 4, updated_ms: 200 },
            ],
            warning: String::new(),
        };
        let binding = sorted(snapshot);
        let order: Vec<&str> = binding.notes.iter().map(|n| n.id.as_str()).collect();
        assert_eq!(order, vec!["d", "c", "b", "a"]);
    }

    #[test]
    fn save_is_atomic_and_load_round_trips() {
        let _guard = ENV_LOCK.lock().unwrap();
        let dir = use_dir("lumen_notes_roundtrip");
        let path = store_path();
        assert!(Path::new(&path).starts_with(&dir), "{path:?}");

        save(&[Note {
            id: "n-9".into(),
            content: "保持原子".into(),
            pinned: true,
            created_ms: 5,
            updated_ms: 6,
        }])
        .unwrap();

        // The temp file must be gone after a successful write.
        let tmp = path.with_extension("lumen-notes-tmp");
        assert!(!tmp.exists(), "temp file left behind: {tmp:?}");

        let snapshot = load();
        assert!(snapshot.warning.is_empty());
        assert_eq!(snapshot.notes.len(), 1);
        assert_eq!(snapshot.notes[0].content, "保持原子");
        assert!(snapshot.notes[0].pinned);
        assert_eq!(snapshot.notes[0].created_ms, 5);
        assert_eq!(snapshot.notes[0].updated_ms, 6);
        clear_dir();
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn corrupt_file_falls_back_to_empty_with_warning() {
        let _guard = ENV_LOCK.lock().unwrap();
        let dir = use_dir("lumen_notes_corrupt");
        fs::write(store_path(), b"{ not json at all").unwrap();

        let snapshot = load();
        assert!(snapshot.notes.is_empty(), "corrupt file must not fail the load");
        assert!(!snapshot.warning.is_empty(), "the UI must be told about the corruption");

        // Mutating after corruption rewrites a valid file instead of crashing.
        let after = add("recovered");
        assert!(after.warning.is_empty());
        assert_eq!(after.notes.len(), 1);
        assert_eq!(load().notes[0].content, "recovered");
        clear_dir();
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn missing_file_is_an_empty_store_without_warning() {
        let _guard = ENV_LOCK.lock().unwrap();
        let dir = use_dir("lumen_notes_missing");
        let snapshot = load();
        assert!(snapshot.notes.is_empty());
        assert!(snapshot.warning.is_empty());
        assert_eq!(current_revision(), 0, "no file means revision 0");
        clear_dir();
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn mutators_rewrite_the_file_in_place() {
        let _guard = ENV_LOCK.lock().unwrap();
        let dir = use_dir("lumen_notes_mutators");
        invalidate();

        let added = add("  first note  ");
        assert_eq!(added.notes[0].content, "first note", "content is trimmed");
        let id = added.notes[0].id.clone();

        let updated = update(&id, "second note");
        assert_eq!(updated.notes[0].content, "second note");
        assert!(updated.notes[0].updated_ms >= updated.notes[0].created_ms);

        assert!(!updated.notes[0].pinned, "starts unpinned");
        assert!(toggle_pin(&id).notes[0].pinned);

        assert_eq!(copy_text(&id), "second note");
        assert_eq!(copy_text("missing-id"), "");

        let after_delete = delete(&id);
        assert!(after_delete.notes.is_empty());
        assert!(load().notes.is_empty(), "delete must reach the disk");
        invalidate();
        clear_dir();
        let _ = fs::remove_dir_all(&dir);
    }

    #[test]
    fn revision_reflects_the_file() {
        let _guard = ENV_LOCK.lock().unwrap();
        let dir = use_dir("lumen_notes_revision");
        invalidate();
        assert_eq!(current_revision(), 0);
        add("x");
        assert_ne!(current_revision(), 0);
        invalidate();
        clear_dir();
        let _ = fs::remove_dir_all(&dir);
    }
}
