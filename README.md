# Lumen · Bookmarks / Tabs / VS Code / Quick Notes in one launcher

**Lumen** — a Windows launcher written in Rust (Tauri 2 core) + Vue 3. One window to search bookmarks, browse every open browser tab, jump to recent VS Code workspaces and remote sessions, and jot down quick notes.

中文文档：[README.zh-CN.md](README.zh-CN.md)

The icon is a white geometric "L" on a deep indigo gradient with a soft glow in the top-right corner — still a crisp letter-mark at 16px.

When bookmarks outgrow the browser's own tree, tabs pile up by the dozen, and VS Code projects are scattered everywhere, this window is the entry point.

## Features

- **Folder tree**: mirrors Edge's real bookmark folder hierarchy, expand/collapse per level (only the first level starts expanded), `Ctrl+E` or a button to expand/collapse everything
- **Quick notes**: a dedicated sidebar section for jot-downs; pinned notes first, then sorted by last edit; per-row copy / pin / edit / delete (delete asks for confirmation); type in the search box and press `Ctrl+S` to save a new note; fuzzy search with highlighting
- **Themes**: two palettes (mango / warm gray) × three modes (light / dark / follow system) on a `data-color-theme` + `data-theme` two-axis model, persisted across restarts
- **Every open tab**: enumerates all Chromium windows (Edge / Chrome / Brave / Vivaldi…) via `EnumWindows`, so multiple windows of one process are never missed; shows a "current" marker, reads the active tab's URL straight from the address bar, and resolves background tabs from the history database by title
- **VS Code projects**: recent workspaces, folders and remote (SSH) sessions sorted by last use, with relative times and a "folder missing" warning; `Enter` opens in a new VS Code window
  - Each project shows its **git branch** (read from `.git/HEAD` directly, no git process, ~102 projects in 0.3 s) and **dirty file count** (`git status`, fetched asynchronously after the list renders)
  - Row actions: **open in terminal** (already cd'd into the project) / open in Explorer / copy path
- **Duplicate links**: bookmarked URLs stored in several folders are listed separately so redundancy is obvious
- **Export bookmarks**: one click writes a Netscape-format HTML file to the Downloads folder, importable into Edge/Chrome/Firefox
- **Read-only** parsing of Edge's `Bookmarks` JSON — never modifies or takes over browser data
- **Multi-profile**: scans `User Data/Default` and `User Data/Profile *` and shows real profile names
- **Automatic dedup**: entries in `synced` / `workspaces_v2` that repeat `other` are merged and tagged `×N`
- **Fuzzy search**: subsequence matching with run/word-start weighting, space-separated tokens, titles and folder paths both match, matches highlighted; the tree flattens into a result list while searching
- **One-key open**: the bookmark's original Edge profile, or the default browser; `Shift+Enter` temporarily uses the default browser
- **Favorites / recents**: persisted locally, frequently used bookmarks float to the top
- **Follows changes**: checks the bookmark file's mtime every 20 s while idle; polling stops completely when the window loses focus or hides
- **Corruption fallback**: a half-written bookmark file falls back to `Bookmarks.bak`; a corrupt notes file degrades to an empty list with an explicit warning instead of crashing

## Safe writes to Edge bookmarks

"Bookmark to Edge" does the following:

1. Copies the existing `Bookmarks` file to `%APPDATA%\Lumen\backups\Bookmarks-<millis>.json`
2. Writes back through a temp file + atomic rename, never clobbering the original
3. Re-reads the file 0.9 s later to confirm the entry is still there and reports the result in the UI

Verified against real Edge in a throwaway temp profile: after injection Edge loaded all 208 nodes (0 lost) and kept the injected entry. The `checksum` is recomputed by Edge itself — no forging needed.

One known limitation remains: while **Edge is running**, it may overwrite external writes with its in-memory tree the next time it saves bookmarks. The app re-reads after writing and, if the entry was wiped, says so explicitly ("restart Edge and retry") instead of pretending to succeed.

## Where quick notes live

`%APPDATA%\Lumen\notes.json`, written with the same temp-file + atomic-rename scheme. A corrupt file falls back to an empty list with a warning in the UI; nothing else is touched. Notes have their own snapshot and revision cycle, fully independent of the bookmark and VS Code caches and polling.

## Where VS Code data comes from

`%APPDATA%\Code\User\workspaceStorage\<hash>\workspace.json` holds one workspace each;
`state.vscdb`'s mtime is the "last opened" time; remote sessions are recorded as
`vscode-remote://` URIs and reopened with `Code.exe --new-window --folder-uri <uri>`.

`Code - Insiders` is recognized as well. VS Code's built-in `history.recentlyOpenedPathsList` is often trimmed (down to a single entry on some machines), so the workspaceStorage directory scan is used instead.

## How tab URLs are resolved

Chromium's UI Automation only exposes tab **titles**, not background-tab URLs, and the
current `Sessions/Tabs_*` files are exclusively locked by Edge. So:

1. **Active tab**: read the address bar directly (exact)
2. **Background tabs**: copy the `History` database (including WAL) and match "title → most recent URL"
3. Edge's suffixes like ` - discarded - memory usage - 123 MB` or ` - sleeping` are stripped before matching

Background-tab addresses are therefore inferred from titles: two tabs with identical titles, or a page that never made it into history (incognito, just opened), show "no address matched" — click that tab once to make it active and refresh.

## UI

The sidebar has three sections: **Bookmarks** (all / bookmarks bar / other / favorites / recent / duplicates), **VS Code** (all projects / remote sessions / workspace files) and **Notes**.

A warm light interface: mango palette in OKLCH, 256px sidebar, 40px nav rows, 24px icon containers (lucide icons), a 3px accent mark on the active item, 8px radii, 13px body text, cream canvas with white cards. Styles and components are implemented for this project.

## Memory and resource usage (measured)

| Setup | Private memory | Notes |
| --- | --- | --- |
| Default WebView2 | 241 – 252 MB | includes the separate GPU process |
| + low-memory args (current config) | 141 – 163 MB | GPU compositing off, V8 heap capped, low-end device mode |
| Idle CPU (window unfocused) | ~0.5% (single core) | polling fully stops when unfocused/hidden |

The args live in `src-tauri/tauri.conf.json` under `app.windows[0].additionalBrowserArgs`:

```
--disable-features=msWebOOUI,msPdfOOUI,msSmartScreenProtection
--enable-low-end-device-mode --js-flags=--max-old-space-size=64
--disable-gpu --disable-gpu-compositing
```

- If scrolling feels less smooth, remove `--disable-gpu --disable-gpu-compositing` and rebuild; memory returns to ~240 MB.
- The other processes (6 `msedgewebview2` children) are inherent WebView2 overhead; getting to 20–30 MB would require a natively-drawn UI, at the cost of this web look.

## Smart input

Paste anything into the search box and use it directly, without deciding which tool it belongs to:

| Input | Action |
| --- | --- |
| `PROJ-1672` | open the Jira ticket (base URL configurable in settings, default `http://jira.example.com/browse/`) |
| `D:\work\demo-project` | Explorer / VS Code / terminal, your pick |
| `https://…` or `203.0.113.200:8004/…` | open in browser (bare IPs get `http` prefixed) |
| `dev` / `ssh dev` | SSH terminal, or open as a VS Code remote (reads `~/.ssh/config`) |
| `rust book` | plain search, filters the list as usual |

When input is recognized, the first list row becomes an **action card**: `Enter` runs the primary action, `Alt+1/2/3` run the others.

## UI responsiveness

Sidebar switching used to stutter occasionally because several blocking jobs ran on the **UI thread** (Tauri synchronous commands execute on the main thread):

| Work | Cost | Fix |
| --- | --- | --- |
| Scanning VS Code workspaces (~100 dirs) | 96 ms each | `spawn_blocking` + 15 s result cache |
| Parsing the bookmarks file | 20 ms each | `spawn_blocking` |
| Idle polling (every 20 s) | full re-index + full re-render | check a file fingerprint (mtime+size) only; re-read on change |
| Re-reading tabs on focus | spawn PowerShell + copy history DB | 20 s throttle |
| Writing a bookmark (with 0.9 s verify) | ~1 s | `spawn_blocking`, UI never freezes |

## Keyboard shortcuts

| Key | Action |
| --- | --- |
| type directly / `Ctrl+K` / `/` | focus the search box |
| `↑` `↓` / `PgUp` `PgDn` | move selection |
| `→` | expand folder / move down |
| `←` | collapse folder / jump to parent folder |
| `Enter` | open the selected bookmark (folders expand/collapse) |
| `Ctrl+Alt+Space` | global hotkey: summon/hide from any app |
| `Alt+1` `2` `3` | run action card action 1/2/3 |
| `Ctrl+D` | favorite / unfavorite (inside Lumen) |
| `Ctrl+S` | save the search-box text as a quick note |
| `Ctrl+E` | expand all / collapse all |
| `Ctrl+R` | rescan bookmarks |
| `Shift+Enter` | open with the default browser (ignores the toggle) |
| `Esc` | cancel editing → clear search → back to all → close window |

Clicking a row opens it; the star on the right favorites it; note rows carry copy / pin / edit / delete buttons on the right.

## Build

Prerequisites: Rust stable (MSVC toolchain), Node.js 18+, WebView2 runtime (built into Win10/11).

```bash
npm install
npm run tauri build     # produces src-tauri/target/release/lumen.exe and an NSIS installer
```

Development:

```bash
npm run tauri dev
```

> Do not package with a bare `cargo build --release`: front-end assets won't be embedded and the app will try to connect to `localhost:1420`. Always package with `npm run tauri build`.

Backend parsing tests only (includes live tests against real Edge bookmarks):

```bash
npm run build           # dist/ is needed at Tauri compile time
cd src-tauri && cargo test -- --include-ignored
```

Dump the index as JSON (for scripting, no window):

```bash
./src-tauri/target/release/lumen.exe --dump-bookmarks > index.json
./src-tauri/target/release/lumen.exe --dump-notes      # the notes store is JSON too
```

Headless front-end check (real dist + stubbed IPC, using local Edge):

```bash
node scripts/ui_check.mjs index.json
```

## Layout

```
src/                     Vue 3 front end
  lib/search.ts          fuzzy search and scoring (shared by bookmarks and notes)
  lib/tree.ts            folder tree building / flattening
  lib/theme.ts           two-axis skin (palette × mode)
  lib/api.ts             invoke wrappers
  components/            TitleBar / Sidebar / BookmarkRow / FolderRow / VscodeRow / NotesRow / CurrentPage / ThemeMenu
src-tauri/src/
  bookmarks.rs           bookmark discovery, parsing, dedup, mtime cache, HTML export
  notes.rs               quick notes store (atomic writes, corruption fallback, pin sorting)
  page.rs                reading Edge's current page, writing bookmarks (backup + verify)
  open.rs                launching msedge.exe or the default browser
  lib.rs                 Tauri command registry
src-tauri/scripts/
  edge_tabs.ps1          enumerates Chromium windows and tabs
scripts/make_icons.py    dependency-free icon generation
```

## Notes

- The bookmark data path can be overridden with the `LUMEN_EDGE_USER_DATA` environment variable (for tests or alternate installs).
- The notes storage directory can be overridden with `LUMEN_NOTES_DIR` (for tests).
- "Original Edge profile" launches Edge with `--profile-directory=<dir>`; if a bookmark belongs to a profile that isn't active, Edge simply opens that profile.
- The app never goes online; search and indexing happen entirely on the machine.

## License

Apache-2.0 — see [LICENSE](LICENSE).
