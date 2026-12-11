<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from "vue";
import { listen, type UnlistenFn } from "@tauri-apps/api/event";
import TitleBar from "./components/TitleBar.vue";
import Sidebar from "./components/Sidebar.vue";
import BookmarkRow from "./components/BookmarkRow.vue";
import FolderRow from "./components/FolderRow.vue";
import OpenTabs from "./components/OpenTabs.vue";
import VscodeRow from "./components/VscodeRow.vue";
import ActionCard from "./components/ActionCard.vue";
import {
  bookmarksRevision,
  createBookmark,
  createFolder,
  deleteBookmark,
  deleteFolder,
  exportBookmarks,
  moveBookmark,
  openBookmark,
  openBookmarksFolder,
  openPath,
  renameFolder,
  scanBookmarks,
  sshHosts,
  updateBookmark,
  vscodeDirty,
  vscodeOpen,
  vscodeRecent,
  type FolderOption,
  type MutateResult,
  type VscodeEntry,
} from "./lib/api";
import { detect as detectInput, type Detected } from "./lib/detect";
import { hideWindow } from "./lib/window";
import { searchBookmarks } from "./lib/search";
import {
  allFolderKeys,
  buildTree,
  defaultExpanded,
  flattenTree,
  parentKeyOf,
  type FolderNode,
} from "./lib/tree";
import type { Bookmark, NavKey, OpenMode, Snapshot } from "./lib/types";
import type { SshHost } from "./lib/api";

type Row =
  | {
      kind: "folder";
      key: string;
      name: string;
      total: number;
      depth: number;
      expanded: boolean;
      /** Full folder path including the root label, used for folder/dialog writes. */
      parts: string[];
    }
  | {
      kind: "bookmark";
      bookmark: Bookmark;
      titleMatches: number[];
      pathMatches: number[];
      depth: number;
    }
  | { kind: "vscode"; entry: VscodeEntry; depth: number }
  | { kind: "action"; detected: Detected; depth: number };

interface RecentEntry {
  url: string;
  ts: number;
}

const FAV_KEY = "lumen.favorites";
const RECENT_KEY = "lumen.recent";
const MODE_KEY = "lumen.openMode";
const EXPANDED_KEY = "lumen.expanded";

/** Idle polling only runs while the window is visible and focused. */
const POLL_MS = 20_000;

function readFavorites(): Set<string> {
  try {
    const raw = JSON.parse(localStorage.getItem(FAV_KEY) ?? "[]");
    return new Set(
      Array.isArray(raw) ? raw.filter((item): item is string => typeof item === "string") : [],
    );
  } catch {
    return new Set();
  }
}

function readRecent(): RecentEntry[] {
  try {
    const raw = JSON.parse(localStorage.getItem(RECENT_KEY) ?? "[]");
    if (!Array.isArray(raw)) return [];
    return raw.filter(
      (item): item is RecentEntry =>
        !!item && typeof item.url === "string" && typeof item.ts === "number",
    );
  } catch {
    return [];
  }
}

function readExpanded(): Set<string> {
  try {
    const raw = JSON.parse(localStorage.getItem(EXPANDED_KEY) ?? "[]");
    return new Set(
      Array.isArray(raw) ? raw.filter((item): item is string => typeof item === "string") : [],
    );
  } catch {
    return new Set();
  }
}

function readMode(): OpenMode {
  return localStorage.getItem(MODE_KEY) === "default" ? "default" : "edge";
}

const snapshot = ref<Snapshot | null>(null);
const loading = ref(true);
const error = ref<string | null>(null);
const refreshing = ref(false);
const query = ref("");
const nav = ref<NavKey>("all");
const favorites = ref<Set<string>>(readFavorites());
const recent = ref<RecentEntry[]>(readRecent());
const expanded = ref<Set<string>>(readExpanded());
const openMode = ref<OpenMode>(readMode());
const vscodeEntries = ref<VscodeEntry[]>([]);
const vscodeInstalled = ref(true);
const vscodeLoaded = ref(false);
const selected = ref(0);
const toastMsg = ref<string | null>(null);
const searchInput = ref<HTMLInputElement | null>(null);
const listEl = ref<HTMLElement | null>(null);

let toastTimer: number | undefined;
let unlistenShown: UnlistenFn | undefined;
let pollTimer: number | undefined;
let active = true;

const collator = new Intl.Collator("zh-CN", { numeric: true, sensitivity: "base" });

const bookmarks = computed<Bookmark[]>(() => snapshot.value?.bookmarks ?? []);
const warnings = computed<string[]>(() => snapshot.value?.warnings ?? []);
const profileCount = computed(() => snapshot.value?.profiles.length ?? 0);
const searching = computed(() => query.value.trim().length > 0);
const isVscodeView = computed(() => nav.value.startsWith("vscode"));
const isTabsView = computed(() => nav.value === "tabs");
const isTreeView = computed(
  () =>
    !isVscodeView.value &&
    !isTabsView.value &&
    !searching.value &&
    nav.value !== "recent" &&
    nav.value !== "starred" &&
    nav.value !== "duplicates",
);

const compareBookmarks = (a: Bookmark, b: Bookmark) => {
  const starA = favorites.value.has(a.url) ? 0 : 1;
  const starB = favorites.value.has(b.url) ? 0 : 1;
  if (starA !== starB) return starA - starB;
  return collator.compare(a.title, b.title);
};

const pool = computed<Bookmark[]>(() => {
  const all = bookmarks.value;
  switch (nav.value) {
    case "starred":
      return all.filter((bookmark) => favorites.value.has(bookmark.url));
    case "recent": {
      const byUrl = new Map(all.map((bookmark) => [bookmark.url, bookmark]));
      const seen = new Set<string>();
      const out: Bookmark[] = [];
      for (const entry of recent.value) {
        const bookmark = byUrl.get(entry.url);
        if (bookmark && !seen.has(entry.url)) {
          seen.add(entry.url);
          out.push(bookmark);
        }
      }
      return out;
    }
    case "all":
      return all;
    case "duplicates":
      return all
        .filter((bookmark) => bookmark.duplicates > 0)
        .sort((a, b) => b.duplicates - a.duplicates);
    default:
      return all.filter((bookmark) => bookmark.root === nav.value);
  }
});

const treeRoots = computed<FolderNode[]>(() =>
  buildTree(pool.value, nav.value !== "all", compareBookmarks),
);

/** Every folder in the library, independent of the current filter. */
const allTree = computed<FolderNode[]>(() => buildTree(bookmarks.value, false, compareBookmarks));

// ------------------------------------------------------------ editor dialog
type DialogMode = "add" | "edit" | "delete" | "folder" | "move";

type FolderRowRef = Extract<Row, { kind: "folder" }>;

const dialog = ref<DialogMode | null>(null);
const dialogBusy = ref(false);
const formTitle = ref("");
const formUrl = ref("");
const formFolder = ref("");
const formNewFolder = ref("");
const formError = ref<string | null>(null);
const editingBookmark = ref<Bookmark | null>(null);
const editingFolder = ref<FolderRowRef | null>(null);
const folderIntent = ref<"create" | "rename" | "delete">("create");
let addPendingInTree = false;

function flattenFolders(nodes: FolderNode[], out: FolderOption[] = []): FolderOption[] {
  for (const node of nodes) {
    out.push({ label: node.key, parts: node.parts.length ? node.parts : node.key.split(" / ") });
    flattenFolders(node.folders, out);
  }
  return out;
}

const folderOptions = computed(() => flattenFolders(allTree.value));
const defaultProfile = computed(() => snapshot.value?.profiles[0]?.dir ?? "Default");
const profileDir = computed(() => defaultProfile.value);

function preferredFolder(): string {
  return (
    folderOptions.value.find((folder) => folder.label === "收藏夹栏")?.label ??
    folderOptions.value[0]?.label ??
    "收藏夹栏"
  );
}

function partsOf(label: string): string[] {
  return folderOptions.value.find((folder) => folder.label === label)?.parts ?? ["收藏夹栏"];
}

function rootLabel(key: string): string {
  const map: Record<string, string> = {
    bookmark_bar: "收藏夹栏",
    other: "其他收藏夹",
    synced: "移动设备书签",
    workspaces_v2: "工作区",
  };
  return map[key] ?? "收藏夹栏";
}

const contentRows = computed<Row[]>(() => {
  const text = query.value.trim();

  if (isTabsView.value) return [];

  if (isVscodeView.value) {
    const term = text.toLowerCase();
    const scoped = vscodeEntries.value.filter((entry) => {
      if (nav.value === "vscodeRemote") return entry.kind.startsWith("remote");
      if (nav.value === "vscodeWorkspace") return entry.kind === "workspace";
      return true;
    });
    const list = term
      ? scoped.filter(
          (entry) =>
            entry.name.toLowerCase().includes(term) ||
            entry.path.toLowerCase().includes(term) ||
            entry.remoteHost.toLowerCase().includes(term),
        )
      : scoped;
    return list.map((entry) => ({ kind: "vscode" as const, entry, depth: 0 }));
  }

  if (text) {
    return searchBookmarks(pool.value, text).map((hit) => ({
      kind: "bookmark" as const,
      bookmark: hit.bookmark,
      titleMatches: hit.titleMatches,
      pathMatches: hit.pathMatches,
      depth: 0,
    }));
  }

  if (nav.value === "recent" || nav.value === "starred" || nav.value === "duplicates") {
    // Ordered by recency / plain list: a tree adds nothing here.
    return pool.value.map((bookmark) => ({
      kind: "bookmark" as const,
      bookmark,
      titleMatches: [],
      pathMatches: [],
      depth: 0,
    }));
  }

  return flattenTree(treeRoots.value, expanded.value).map((row) =>
    row.kind === "folder"
      ? {
          kind: "folder" as const,
          key: row.node.key,
          name: row.node.name,
          total: row.node.total,
          depth: row.depth,
          expanded: row.expanded,
          parts: row.node.parts,
        }
      : {
          kind: "bookmark" as const,
          bookmark: row.bookmark,
          titleMatches: [],
          pathMatches: [],
          depth: row.depth,
        },
  );
});

/** SSH aliases from ~/.ssh/config, used by the smart input. */
const sshHostList = ref<SshHost[]>([]);
const actionBusy = ref(false);

const AUTO_HIDE_KEY = "lumen.autoHide";

function autoHideEnabled(): boolean {
  return localStorage.getItem(AUTO_HIDE_KEY) !== "0";
}

/** Launcher mode: after opening something, step out of the way. */
function maybeHide() {
  if (autoHideEnabled()) hideWindow();
}

async function openUrlWithMode(url: string, mode: OpenMode) {
  await openBookmark(url, defaultProfile.value, mode);
}

/**
 * Anything pasted in the search box is classified first: a Jira key, a path,
 * a URL, an SSH alias. When recognised, the first list row becomes an action
 * card and Enter executes it instead of searching.
 */
const detected = computed<Detected | null>(() => {
  if (!query.value.trim()) return null;
  return detectInput(query.value, {
    sshHosts: sshHostList.value,
    openUrl: openUrlWithMode,
    browserMode: openMode.value,
  });
});

const rows = computed<Row[]>(() => {
  const base = contentRows.value;
  const hit = detected.value;
  return hit ? [{ kind: "action" as const, detected: hit, depth: 0 }, ...base] : base;
});

async function onVscodeAction(
  entry: VscodeEntry,
  kind: "terminal" | "explorer" | "copy",
) {
  if (kind === "copy") {
    try {
      await navigator.clipboard.writeText(entry.path);
      showToast("路径已复制");
    } catch {
      showToast("复制失败");
    }
    return;
  }
  try {
    await openPath(entry.path, kind);
    maybeHide();
  } catch (err) {
    showToast(String(err));
  }
}

/** Stable list key per row kind; keeps Vue from rebuilding rows on reorder. */
function rowKey(row: Row, index: number): string {
  if (row.kind === "folder") return `f:${row.key}`;
  if (row.kind === "action") return "a:detected";
  if (row.kind === "vscode") return `v:${row.entry.uri}`;
  return `b:${row.bookmark.profile}-${row.bookmark.id}-${index}`;
}

async function runDetectedAction(index: number) {
  const hit = detected.value;
  const action = hit?.actions[index];
  if (!action || actionBusy.value) return;
  if (action.id === "meta") return;
  actionBusy.value = true;
  try {
    await action.run();
    maybeHide();
  } catch (err) {
    showToast(String(err));
  } finally {
    actionBusy.value = false;
  }
}

const tabCount = ref(0);

function onTabCount(count: number) {
  tabCount.value = count;
}

const counts = computed(() => {
  const byRoot: Record<string, number> = {};
  for (const bookmark of bookmarks.value) {
    byRoot[bookmark.root] = (byRoot[bookmark.root] ?? 0) + 1;
  }
  const recentValid = new Set(bookmarks.value.map((bookmark) => bookmark.url));
  return {
    all: bookmarks.value.length,
    bookmark_bar: byRoot.bookmark_bar ?? 0,
    other: byRoot.other ?? 0,
    synced: byRoot.synced ?? 0,
    workspaces_v2: byRoot.workspaces_v2 ?? 0,
    starred: bookmarks.value.filter((bookmark) => favorites.value.has(bookmark.url)).length,
    recent: recent.value.filter((entry) => recentValid.has(entry.url)).length,
    duplicates: bookmarks.value.filter((bookmark) => bookmark.duplicates > 0).length,
    tabs: tabCount.value,
    vscode: vscodeEntries.value.length,
    vscodeRemote: vscodeEntries.value.filter((entry) => entry.kind.startsWith("remote")).length,
    vscodeWorkspace: vscodeEntries.value.filter((entry) => entry.kind === "workspace").length,
  };
});

const folderCount = computed(() => allFolderKeys(treeRoots.value).length);

const navItems = computed(() => {
  const items: Array<{ key: NavKey; label: string; count: number }> = [
    { key: "all", label: "全部书签", count: counts.value.all },
    { key: "bookmark_bar", label: "收藏夹栏", count: counts.value.bookmark_bar },
    { key: "other", label: "其他收藏夹", count: counts.value.other },
  ];
  if (counts.value.synced > 0) {
    items.push({ key: "synced", label: "移动设备书签", count: counts.value.synced });
  }
  if (counts.value.workspaces_v2 > 0) {
    items.push({ key: "workspaces_v2", label: "工作区", count: counts.value.workspaces_v2 });
  }
  items.push({ key: "starred", label: "我的收藏", count: counts.value.starred });
  items.push({ key: "recent", label: "最近打开", count: counts.value.recent });
  items.push({ key: "duplicates", label: "重复链接", count: counts.value.duplicates });
  items.push({ key: "tabs", label: "打开的页面", count: counts.value.tabs });
  items.push({ key: "vscode", label: "全部项目", count: counts.value.vscode });
  items.push({ key: "vscodeRemote", label: "远程会话", count: counts.value.vscodeRemote });
  items.push({ key: "vscodeWorkspace", label: "工作区文件", count: counts.value.vscodeWorkspace });
  return items;
});

const subtitle = computed(() => {
  if (!snapshot.value) return "";
  if (isVscodeView.value) {
    const unit =
      nav.value === "vscodeRemote" ? "个远程会话" : nav.value === "vscodeWorkspace" ? "个工作区文件" : "个 VS Code 项目";
    return `${rows.value.length} ${unit}`;
  }
  if (isTabsView.value) return "Edge 打开的页面";
  return `${bookmarks.value.length} 条书签 · ${folderCount.value} 个文件夹`;
});

const current = computed<Row | undefined>(() => rows.value[selected.value]);

const allExpanded = computed(() => {
  const keys = allFolderKeys(treeRoots.value);
  return keys.length > 0 && keys.every((key) => expanded.value.has(key));
});

function showToast(message: string) {
  toastMsg.value = message;
  window.clearTimeout(toastTimer);
  toastTimer = window.setTimeout(() => (toastMsg.value = null), 3200);
}

async function load(initial = false) {
  try {
    const next = await scanBookmarks();
    const changed = !snapshot.value || snapshot.value.revision !== next.revision;
    if (changed || initial) snapshot.value = next;
    error.value = null;
  } catch (err) {
    error.value = String(err);
  } finally {
    loading.value = false;
  }
}

let dirtyToken = 0;

async function loadVscode(force = false) {
  try {
    // Two phases: the list appears as soon as the cheap scan lands, then the
    // slow `git status` counts patch in without blocking the view.
    const snapshot = await vscodeRecent(force);
    vscodeEntries.value = snapshot.entries;
    vscodeInstalled.value = snapshot.installed;
    vscodeLoaded.value = true;
    void loadDirty();
  } catch (err) {
    showToast(String(err));
  }
}

async function loadDirty() {
  const token = ++dirtyToken;
  try {
    const snapshot = await vscodeDirty();
    if (token !== dirtyToken) return;
    const byUri = new Map(snapshot.entries.map((entry) => [entry.uri, entry.gitDirty]));
    vscodeEntries.value = vscodeEntries.value.map((entry) => ({
      ...entry,
      gitDirty: byUri.get(entry.uri) ?? entry.gitDirty,
    }));
  } catch {
    // Dirty counts are cosmetic; leave the branches as they are.
  }
}

async function refresh() {
  refreshing.value = true;
  await Promise.all([load(true), isVscodeView.value ? loadVscode(true) : Promise.resolve()]);
  refreshing.value = false;
}

function persistExpanded() {
  localStorage.setItem(EXPANDED_KEY, JSON.stringify([...expanded.value]));
}

function resetExpansion() {
  expanded.value = new Set(defaultExpanded(treeRoots.value));
  persistExpanded();
  localStorage.setItem(`${EXPANDED_KEY}.ready`, "1");
}

function toggleFolder(key: string) {
  const next = new Set(expanded.value);
  if (next.has(key)) next.delete(key);
  else next.add(key);
  expanded.value = next;
  persistExpanded();
}

function expandAll() {
  expanded.value = new Set(allFolderKeys(treeRoots.value));
  persistExpanded();
}

function collapseAll() {
  expanded.value = new Set();
  persistExpanded();
}

function move(delta: number) {
  if (rows.value.length === 0) return;
  selected.value = Math.min(Math.max(selected.value + delta, 0), rows.value.length - 1);
}

function selectRow(index: number) {
  selected.value = index;
}

/** Right arrow opens a collapsed folder, or walks into the tree. */
function expandOrDown() {
  const row = current.value;
  if (row?.kind === "folder" && !row.expanded) {
    toggleFolder(row.key);
    return;
  }
  move(1);
}

function jumpToFolder(key: string | null) {
  if (!key) return;
  const index = rows.value.findIndex((item) => item.kind === "folder" && item.key === key);
  if (index >= 0) selected.value = index;
}

/** Folder keys in the tree drop the root label when a root is selected. */
function folderKeyOf(bookmark: Bookmark): string {
  return bookmark.pathParts.slice(nav.value === "all" ? 0 : 1).join(" / ");
}

/** Left arrow closes an open folder, otherwise jumps to its parent folder. */
function collapseOrUp() {
  const row = current.value;
  if (!row) return;
  if (row.kind === "folder") {
    if (row.expanded) {
      toggleFolder(row.key);
      return;
    }
    jumpToFolder(parentKeyOf(row.key));
    return;
  }
  if (row.kind !== "bookmark") return;
  jumpToFolder(folderKeyOf(row.bookmark));
}

function focusSearch() {
  searchInput.value?.focus();
  searchInput.value?.select();
}

function selectNav(key: NavKey) {
  nav.value = key;
  query.value = "";
  selected.value = 0;
  if (key.startsWith("vscode")) {
    if (!vscodeLoaded.value) void loadVscode();
  } else if (key === "tabs") {
    // Reads Edge directly; nothing to expand here.
  } else {
    resetExpansion();
  }
  focusSearch();
}

async function open(item: Row | undefined, forceDefault = false) {
  if (!item) return;
  if (item.kind === "folder") {
    toggleFolder(item.key);
    return;
  }
  if (item.kind === "action") {
    void runDetectedAction(0);
    return;
  }
  if (item.kind === "vscode") {
    try {
      await vscodeOpen(item.entry.uri, item.entry.kind);
      showToast(`正在打开 ${item.entry.name}`);
      maybeHide();
    } catch (err) {
      showToast(String(err));
    }
    return;
  }
  try {
    const mode: OpenMode = forceDefault ? "default" : openMode.value;
    await openBookmark(item.bookmark.url, item.bookmark.profile, mode);
    pushRecent(item.bookmark.url);
    maybeHide();
  } catch (err) {
    showToast(String(err));
  }
}

function pushRecent(url: string) {
  recent.value = [
    { url, ts: Date.now() },
    ...recent.value.filter((entry) => entry.url !== url),
  ].slice(0, 80);
  localStorage.setItem(RECENT_KEY, JSON.stringify(recent.value));
}

// ------------------------------------------------------------ editor actions

function resetForm() {
  formTitle.value = "";
  formUrl.value = "";
  formFolder.value = "";
  formNewFolder.value = "";
  formError.value = null;
}

function closeDialog() {
  dialog.value = null;
  dialogBusy.value = false;
  editingBookmark.value = null;
  editingFolder.value = null;
  addPendingInTree = false;
  resetForm();
}

/** New bookmark; starts in the folder the current view is about. */
function openAdd() {
  resetForm();
  const row = current.value;
  if (!searching.value && row?.kind === "folder") {
    formFolder.value = row.key;
    addPendingInTree = true;
  } else if (row?.kind === "bookmark") {
    formFolder.value = row.bookmark.path || row.bookmark.rootLabel;
  } else if (nav.value !== "all" && !nav.value.startsWith("vscode") && !isTabsView.value) {
    formFolder.value = rootLabel(nav.value);
  } else {
    formFolder.value = preferredFolder();
  }
  dialog.value = "add";
}

function openEdit(bookmark: Bookmark) {
  resetForm();
  editingBookmark.value = bookmark;
  formTitle.value = bookmark.title;
  formUrl.value = bookmark.url;
  dialog.value = "edit";
}

function openMove(bookmark: Bookmark) {
  resetForm();
  editingBookmark.value = bookmark;
  formFolder.value = bookmark.path || bookmark.rootLabel;
  dialog.value = "move";
}

function openDelete(bookmark: Bookmark) {
  resetForm();
  editingBookmark.value = bookmark;
  dialog.value = "delete";
}

function openFolderDialog(row: FolderRowRef, intent: "create" | "rename" | "delete") {
  resetForm();
  editingFolder.value = row;
  folderIntent.value = intent;
  dialog.value = "folder";
}

function applyMutation(result: MutateResult) {
  if (!result.ok) {
    formError.value = result.message;
    return false;
  }
  showToast(result.message);
  closeDialog();
  void load(true);
  return true;
}

async function submitDialog() {
  if (dialogBusy.value) return;
  formError.value = null;
  const title = formTitle.value.trim();

  try {
    if (dialog.value === "add" || dialog.value === "edit") {
      if (!title) {
        formError.value = "标题不能为空";
        return;
      }
      const url = formUrl.value.trim();
      if (!/^https?:\/\//i.test(url)) {
        formError.value = "只支持 http / https 链接";
        return;
      }
      if (dialog.value === "edit") {
        const bookmark = editingBookmark.value;
        if (!bookmark) return;
        dialogBusy.value = true;
        const result = await updateBookmark(
          bookmark.profile,
          bookmark.id,
          title === bookmark.title ? null : title,
          url === bookmark.url ? null : url,
        );
        dialogBusy.value = false;
        applyMutation(result);
        return;
      }
      let parts = partsOf(formFolder.value);
      const newFolder = formNewFolder.value.trim();
      dialogBusy.value = true;
      if (newFolder) {
        const folder = await createFolder(profileDir.value, parts, newFolder);
        if (!folder.ok) {
          dialogBusy.value = false;
          formError.value = folder.message;
          return;
        }
        parts = [...parts, newFolder];
      }
      const result = await createBookmark(profileDir.value, parts, url, title);
      const ok = applyMutation(result);
      dialogBusy.value = false;
      if (ok && addPendingInTree && parts.length > 1) {
        expanded.value = new Set([...expanded.value, parts.slice(1).join(" / ")]);
        persistExpanded();
      }
      return;
    }

    if (dialog.value === "move") {
      const bookmark = editingBookmark.value;
      if (!bookmark) return;
      dialogBusy.value = true;
      const result = await moveBookmark(bookmark.profile, bookmark.id, partsOf(formFolder.value));
      dialogBusy.value = false;
      applyMutation(result);
      return;
    }

    if (dialog.value === "delete") {
      const bookmark = editingBookmark.value;
      if (!bookmark) return;
      const wasFavorite = favorites.value.has(bookmark.url);
      dialogBusy.value = true;
      const result = await deleteBookmark(bookmark.profile, bookmark.id);
      dialogBusy.value = false;
      if (result.ok && wasFavorite) {
        const next = new Set(favorites.value);
        next.delete(bookmark.url);
        favorites.value = next;
        localStorage.setItem(FAV_KEY, JSON.stringify([...next]));
      }
      applyMutation(result);
      return;
    }

    if (dialog.value === "folder" && folderIntent.value === "create") {
      const row = editingFolder.value;
      if (!row) return;
      if (!title) {
        formError.value = "文件夹名称不能为空";
        return;
      }
      const parts = row.parts.length ? row.parts.slice(0, -1) : [rootLabel(row.key)];
      dialogBusy.value = true;
      const result = await createFolder(profileDir.value, parts, title);
      dialogBusy.value = false;
      const ok = applyMutation(result);
      if (ok) {
        expanded.value = new Set([...expanded.value, row.key, [...parts, title].join(" / ")]);
        persistExpanded();
      }
    }
  } catch (err) {
    dialogBusy.value = false;
    formError.value = String(err);
  }
}

async function renameCurrentFolder(row: FolderRowRef) {
  const name = formNewFolder.value.trim();
  if (!name) {
    formError.value = "文件夹名称不能为空";
    return;
  }
  if (!row.parts.length) {
    formError.value = "根目录不能重命名";
    return;
  }
  dialogBusy.value = true;
  try {
    const result = await renameFolder(profileDir.value, row.parts, name);
    dialogBusy.value = false;
    applyMutation(result);
  } catch (err) {
    dialogBusy.value = false;
    formError.value = String(err);
  }
}

async function deleteCurrentFolder(row: FolderRowRef) {
  if (!row.parts.length) {
    formError.value = "根目录不能删除";
    return;
  }
  if (formNewFolder.value.trim() !== row.name) {
    formError.value = `请输入文件夹名称「${row.name}」以确认删除`;
    return;
  }
  dialogBusy.value = true;
  try {
    const result = await deleteFolder(profileDir.value, row.parts);
    dialogBusy.value = false;
    applyMutation(result);
  } catch (err) {
    dialogBusy.value = false;
    formError.value = String(err);
  }
}

function toggleStar(bookmark: Bookmark | undefined) {
  if (!bookmark) return;
  const next = new Set(favorites.value);
  if (next.has(bookmark.url)) {
    next.delete(bookmark.url);
    showToast(`已取消收藏：${bookmark.title}`);
  } else {
    next.add(bookmark.url);
    showToast(`已收藏：${bookmark.title}`);
  }
  favorites.value = next;
  localStorage.setItem(FAV_KEY, JSON.stringify([...next]));
}

function setMode(mode: OpenMode) {
  openMode.value = mode;
  localStorage.setItem(MODE_KEY, mode);
}

async function openFolder() {
  try {
    await openBookmarksFolder();
  } catch (err) {
    showToast(String(err));
  }
}

async function exportHtml() {
  try {
    const path = await exportBookmarks();
    showToast(`已导出书签：${path}`);
  } catch (err) {
    showToast(String(err));
  }
}

function onEscape() {
  if (query.value) {
    query.value = "";
    focusSearch();
    return;
  }
  if (nav.value !== "all") {
    selectNav("all");
    return;
  }
  // Launcher etiquette: Esc puts the window away, the window controls close it.
  hideWindow();
}

function onKeydown(event: KeyboardEvent) {
  // Never hijack keys while an IME is composing (pinyin input, etc.).
  if (event.isComposing) return;

  const mod = event.ctrlKey || event.metaKey;
  const key = event.key;

  if (mod && key.toLowerCase() === "k") {
    event.preventDefault();
    focusSearch();
    return;
  }
  // The tabs section owns its own arrow keys and filter box.
  if (isTabsView.value && document.activeElement !== searchInput.value) {
    if (key === "Escape") {
      onEscape();
      return;
    }
    if (key === "/") {
      event.preventDefault();
      focusSearch();
      return;
    }
    return;
  }
  if (mod && key.toLowerCase() === "n") {
    event.preventDefault();
    openAdd();
    return;
  }
  if (key === "/" && document.activeElement !== searchInput.value) {
    event.preventDefault();
    focusSearch();
    return;
  }
  if (key === "ArrowDown") {
    event.preventDefault();
    move(1);
    return;
  }
  if (key === "ArrowUp") {
    event.preventDefault();
    move(-1);
    return;
  }
  if (key === "ArrowRight") {
    event.preventDefault();
    expandOrDown();
    return;
  }
  if (key === "ArrowLeft") {
    event.preventDefault();
    collapseOrUp();
    return;
  }
  if (key === "PageDown") {
    event.preventDefault();
    move(8);
    return;
  }
  if (key === "PageUp") {
    event.preventDefault();
    move(-8);
    return;
  }
  if (key === "Enter") {
    // Let focused buttons handle their own Enter presses.
    if (event.target instanceof HTMLElement && event.target.tagName === "BUTTON") return;
    event.preventDefault();
    // Shift+Enter temporarily ignores the browser preference above.
    void open(current.value, event.shiftKey);
    return;
  }
  if (key === "Escape") {
    event.preventDefault();
    onEscape();
    return;
  }
  if (mod && key.toLowerCase() === "d") {
    event.preventDefault();
    const row = current.value;
    toggleStar(row?.kind === "bookmark" ? row.bookmark : undefined);
    return;
  }
  if (event.altKey && /^[1-3]$/.test(key) && detected.value) {
    event.preventDefault();
    void runDetectedAction(Number(key) - 1);
    return;
  }
  if (mod && key.toLowerCase() === "e") {
    event.preventDefault();
    if (allExpanded.value) collapseAll();
    else expandAll();
    return;
  }
  if (mod && key.toLowerCase() === "r") {
    event.preventDefault();
    void refresh();
  }
}

watch([nav, query], () => {
  selected.value = 0;
});

watch(rows, (list) => {
  if (selected.value >= list.length) selected.value = Math.max(list.length - 1, 0);
});

watch(selected, async () => {
  await nextTick();
  listEl.value?.querySelector(".is-selected")?.scrollIntoView({ block: "nearest" });
});

// ---- idle polling: only while the window is visible and focused ----------
/**
 * Idle cycles only fetch the file fingerprint; the full index (and the list
 * re-render it causes) happens solely when Edge actually changed the file.
 */
async function pollOnce() {
  if (!active) return;
  try {
    const revision = await bookmarksRevision();
    if (snapshot.value && revision === snapshot.value.revision) return;
    await load();
  } catch {
    // A transient read error is fine; the next tick retries.
  }
}

function startPolling() {
  if (pollTimer !== undefined) return;
  pollTimer = window.setInterval(() => void pollOnce(), POLL_MS);
}

function stopPolling() {
  if (pollTimer === undefined) return;
  window.clearInterval(pollTimer);
  pollTimer = undefined;
}

function onVisibility() {
  const visible = document.visibilityState === "visible";
  if (visible && active) {
    void pollOnce();
    startPolling();
  } else {
    stopPolling();
  }
}

function onWindowBlur() {
  active = false;
  stopPolling();
}

function onWindowFocus() {
  active = true;
  void pollOnce();
  startPolling();
}

onMounted(async () => {
  window.addEventListener("keydown", onKeydown);
  document.addEventListener("visibilitychange", onVisibility);
  window.addEventListener("blur", onWindowBlur);
  window.addEventListener("focus", onWindowFocus);
  // Boot on the bookmark tree; a stray click while the window is being created
  // must not leave the app parked on another section.
  nav.value = "all";
  void sshHosts()
    .then((list) => (sshHostList.value = list))
    .catch(() => {});
  // The global hotkey summons the window; start each visit from a clean slate.
  try {
      unlistenShown = await listen("lumen://shown", () => {
      query.value = "";
      selected.value = 0;
      // The OS-level focus transfer into WebView2 is unreliable, so the page
      // itself pulls keyboard focus back in on every summon.
      focusSearch();
      requestAnimationFrame(() => {
        focusSearch();
        // If the webview never got the focus event, nudge it once more.
        window.addEventListener("focus", focusSearch, { once: true });
      });
    });
  } catch {
    // Not running under Tauri (browser preview).
  }
  await load(true);
  // Sidebar counts for the VS Code section; cheap directory scan.
  void loadVscode();
  // First run (or folders renamed since the last run) gets sensible defaults;
  // an explicit "collapse everything" is preserved.
  const ready = localStorage.getItem(`${EXPANDED_KEY}.ready`) === "1";
  const known = new Set(allFolderKeys(allTree.value));
  const hasStale = expanded.value.size > 0 && ![...expanded.value].some((key) => known.has(key));
  if (!ready || hasStale) resetExpansion();
  focusSearch();
  startPolling();
});

onBeforeUnmount(() => {
  window.removeEventListener("keydown", onKeydown);
  document.removeEventListener("visibilitychange", onVisibility);
  window.removeEventListener("blur", onWindowBlur);
  window.removeEventListener("focus", onWindowFocus);
  stopPolling();
  window.clearTimeout(toastTimer);
  unlistenShown?.();
});
</script>

<template>
  <div class="app">
    <TitleBar :subtitle="subtitle" />
    <div class="body">
      <Sidebar
        :nav="nav"
        :items="navItems"
        :source="snapshot?.source ?? ''"
        :profile-count="profileCount"
        @select="selectNav"
        @open-folder="openFolder"
      />

      <main class="workspace">
        <div class="workspace__header">
          <div class="search">
            <span class="search__icon">
              <svg width="15" height="15" viewBox="0 0 16 16" fill="none">
                <circle cx="7.2" cy="7.2" r="4.4" stroke="currentColor" stroke-width="1.3" />
                <path
                  d="M10.6 10.6L13.4 13.4"
                  stroke="currentColor"
                  stroke-width="1.3"
                  stroke-linecap="round"
                />
              </svg>
            </span>
            <input
              ref="searchInput"
              v-model="query"
              type="text"
              spellcheck="false"
              placeholder="搜索标题、文件夹或网址…（清空后回到树形目录）"
              @keydown.esc.stop="onEscape"
            />
            <button v-if="query" class="search__clear" title="清空 (Esc)" @click="query = ''">✕</button>
          </div>

          <div class="segmented" v-if="!isVscodeView && !isTabsView" title="打开书签时使用哪个浏览器">
            <button :class="{ 'is-active': openMode === 'edge' }" @click="setMode('edge')">
              Edge 原配置
            </button>
            <button :class="{ 'is-active': openMode === 'default' }" @click="setMode('default')">
              默认浏览器
            </button>
          </div>
        </div>

        <div class="workspace__meta">
          <span v-if="isTabsView">Edge 当前打开的页面</span>
          <span v-else-if="searching">搜索结果 {{ rows.length }} 条 · 「{{ query.trim() }}」</span>
          <span v-else-if="nav === 'recent'">按打开时间排序 · {{ rows.length }} 条</span>
          <span v-else-if="nav === 'starred'">我的收藏 · {{ rows.length }} 条</span>
          <span v-else-if="nav === 'duplicates'">同一链接被重复收藏 · {{ rows.length }} 条</span>
          <span v-else-if="isVscodeView">
            {{
              nav === "vscodeRemote" ? "远程 SSH 会话" : nav === "vscodeWorkspace" ? "工作区文件" : "VS Code 项目"
            }}
            · {{ rows.length }} 个<template v-if="!vscodeInstalled">（未检测到安装）</template>
          </span>
          <span v-else>目录树 · {{ folderCount }} 个文件夹 / {{ rows.length }} 行</span>

          <button
            v-if="isTreeView"
            class="linkbtn"
            title="Ctrl+E"
            @click="allExpanded ? collapseAll() : expandAll()"
          >
            {{ allExpanded ? "全部折叠" : "全部展开" }}
          </button>

          <template v-if="!isTabsView">
            <span class="meta-chip">
              <svg width="11" height="11" viewBox="0 0 16 16" fill="none">
                <path
                  d="M8 2.4c-2.3 0-4.1 1.9-4.1 4.1v2.3l-1 1.7h10.2l-1-1.7V6.5c0-2.2-1.8-4.1-4.1-4.1z"
                  stroke="currentColor"
                  stroke-width="1.1"
                  stroke-linejoin="round"
                />
                <path d="M6.6 12.4a1.5 1.5 0 002.8 0" stroke="currentColor" stroke-width="1.1" />
              </svg>
              {{ profileCount }} 个配置文件
            </span>
            <span v-if="warnings.length" class="meta-chip meta-chip--warn" :title="warnings.join('\n')">
              ⚠ {{ warnings.length }} 条提示
            </span>
            <span class="statusbar__spacer" />
            <button class="linkbtn" title="Ctrl+N" @click="openAdd">新建书签</button>
            <button class="linkbtn" title="导出为 HTML 书签文件（可导入任意浏览器）" @click="exportHtml">
              导出书签
            </button>
            <button class="linkbtn" :disabled="refreshing" @click="refresh">
              {{ refreshing ? "刷新中…" : "重新扫描" }}
            </button>
          </template>
          <span v-else class="statusbar__spacer" />
        </div>

        <OpenTabs
          v-if="isTabsView"
          :folders="folderOptions"
          :profile="defaultProfile"
          @notify="showToast"
          @refresh="refresh"
          @toggle="hideWindow"
          @count="onTabCount"
        />

        <div v-if="!isTabsView" ref="listEl" class="list">
          <div v-if="loading" class="empty">
            <div class="empty__icon">
              <svg width="22" height="22" viewBox="0 0 24 24" fill="none">
                <path d="M12 3v9" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" />
                <path d="M12 3a9 9 0 109 9" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" />
              </svg>
            </div>
            <div class="empty__title">正在读取 Edge 书签</div>
            <div class="empty__hint">首次扫描通常不到一秒。</div>
          </div>

          <div v-else-if="error" class="empty">
            <div class="empty__icon">!</div>
            <div class="empty__title">读取书签失败</div>
            <div class="empty__hint">{{ error }}</div>
          </div>

          <div v-else-if="rows.length === 0" class="empty">
            <div class="empty__icon">
              <svg width="22" height="22" viewBox="0 0 24 24" fill="none">
                <path
                  d="M5 4h14v16l-7-4.6L5 20V4z"
                  stroke="currentColor"
                  stroke-width="1.6"
                  stroke-linejoin="round"
                />
              </svg>
            </div>
            <div class="empty__title">{{ searching ? "没有匹配的书签" : "这里还没有书签" }}</div>
            <div class="empty__hint">
              {{
                searching
                  ? "试试更短的关键词，或用空格分隔多个词，例如「edge 文档」。"
                  : nav === "starred"
                    ? "在列表里点右侧的星标即可收藏常用书签。"
                    : nav === "recent"
                      ? "打开过的书签会按时间出现在这里。"
                      : nav === "duplicates"
                        ? "没有发现重复收藏的链接，很干净。"
                        : isVscodeView
                          ? vscodeInstalled
                            ? "还没有 VS Code 工作区记录；在 VS Code 里打开一个项目后就会出现在这里。"
                            : "未检测到 VS Code（Code.exe），请先安装。"
                          : "确认 Edge 中已保存书签，然后点击右上角「重新扫描」。"
              }}
            </div>
          </div>

          <div v-else class="list__inner">
            <template
              v-for="(row, index) in rows"
              :key="rowKey(row, index)"
            >
              <ActionCard
                v-if="row.kind === 'action'"
                :detected="row.detected"
                :selected="index === selected"
                :busy="actionBusy"
                @run="runDetectedAction"
              />
              <FolderRow
                v-else-if="row.kind === 'folder'"
                :name="row.name"
                :total="row.total"
                :depth="row.depth"
                :expanded="row.expanded"
                :selected="index === selected"
                :manageable="row.parts.length > 0"
                @toggle="toggleFolder(row.key)"
                @open="toggleFolder(row.key)"
                @add-bookmark="selectRow(index); openAdd()"
                @new-folder="selectRow(index); openFolderDialog(row, 'create')"
                @rename="selectRow(index); openFolderDialog(row, 'rename')"
                @delete="selectRow(index); openFolderDialog(row, 'delete')"
              />
              <VscodeRow
                v-else-if="row.kind === 'vscode'"
                :entry="row.entry"
                :selected="index === selected"
                @open="open(row)"
                @action="(kind) => onVscodeAction(row.entry, kind)"
              />
              <BookmarkRow
                v-else-if="row.kind === 'bookmark'"
                :bookmark="row.bookmark"
                :title-matches="row.titleMatches"
                :path-matches="row.pathMatches"
                :starred="favorites.has(row.bookmark.url)"
                :selected="index === selected"
                :show-profile="profileCount > 1"
                :depth="row.depth"
                @open="open(row)"
                @star="toggleStar(row.bookmark)"
                @edit="openEdit(row.bookmark)"
                @move="openMove(row.bookmark)"
                @delete="openDelete(row.bookmark)"
              />
            </template>
          </div>
        </div>

        <footer class="statusbar">
          <template v-if="!isTabsView">
            <span><kbd>↑</kbd><kbd>↓</kbd> 选择</span>
            <span><kbd>←</kbd><kbd>→</kbd> 折叠/展开</span>
            <span><kbd>Enter</kbd> 打开</span>
            <span><kbd>Ctrl</kbd><kbd>D</kbd> 收藏</span>
            <span><kbd>Ctrl</kbd><kbd>N</kbd> 新建</span>
            <span><kbd>Esc</kbd> 清空 / 关闭</span>
            <span class="statusbar__spacer" />
            <span v-if="current?.kind === 'bookmark'" class="row__url">{{ current.bookmark.url }}</span>
            <span v-else-if="current?.kind === 'folder'" class="row__url">{{ current.name }} · {{ current.total }} 条</span>
          </template>
          <template v-else>
            <span><kbd>↑</kbd><kbd>↓</kbd> 选择标签页</span>
            <span><kbd>Enter</kbd> / 双击 打开</span>
            <span class="statusbar__spacer" />
            <span>行内按钮：打开 · 复制 · 收藏</span>
          </template>
        </footer>
      </main>
    </div>

    <!-- ---------------------------------------------------------- editor dialog -->
    <div v-if="dialog" class="modal" @click.self="closeDialog">
      <div class="modal__card" role="dialog" aria-modal="true">
        <div class="modal__head">
          <span class="modal__title">
            <template v-if="dialog === 'add'">新建书签</template>
            <template v-else-if="dialog === 'edit'">编辑书签</template>
            <template v-else-if="dialog === 'move'">移动到文件夹</template>
            <template v-else-if="dialog === 'delete'">删除书签</template>
            <template v-else-if="folderIntent === 'create'">新建子文件夹</template>
            <template v-else-if="folderIntent === 'rename'">重命名文件夹</template>
            <template v-else>删除文件夹</template>
          </span>
        </div>

        <template v-if="dialog === 'add' || dialog === 'edit'">
          <label class="field">
            <span class="field__label">标题</span>
            <input v-model="formTitle" class="field__input" type="text" spellcheck="false" placeholder="书签名称" />
          </label>
          <label class="field">
            <span class="field__label">网址</span>
            <input v-model="formUrl" class="field__input" type="text" spellcheck="false" placeholder="https://…" />
          </label>
          <template v-if="dialog === 'add'">
            <label class="field">
              <span class="field__label">收藏到</span>
              <select v-model="formFolder" class="field__input">
                <option v-for="folder in folderOptions" :key="folder.label" :value="folder.label">
                  {{ folder.label }}
                </option>
              </select>
            </label>
            <label class="field">
              <span class="field__label">同时新建子文件夹（可选）</span>
              <input v-model="formNewFolder" class="field__input" type="text" spellcheck="false" placeholder="留空则直接放进上方文件夹" />
            </label>
          </template>
          <p v-else-if="dialog === 'edit' && editingBookmark" class="modal__hint">
            当前位于 {{ editingBookmark.path || editingBookmark.rootLabel }}
          </p>
        </template>

        <template v-else-if="dialog === 'move'">
          <p v-if="editingBookmark" class="modal__target">{{ editingBookmark.title }}</p>
          <label class="field">
            <span class="field__label">目标文件夹</span>
            <select v-model="formFolder" class="field__input">
              <option v-for="folder in folderOptions" :key="folder.label" :value="folder.label">
                {{ folder.label }}
              </option>
            </select>
          </label>
        </template>

        <template v-else-if="dialog === 'delete'">
          <p v-if="editingBookmark" class="modal__target">
            确定删除「{{ editingBookmark.title }}」吗？
          </p>
          <p v-if="editingBookmark" class="row__url">{{ editingBookmark.url }}</p>
          <p class="modal__hint">删除前会自动备份到 %APPDATA%\\Lumen\\backups。</p>
        </template>

        <template v-else-if="dialog === 'folder' && editingFolder">
          <p class="modal__target">{{ editingFolder.key }}</p>
          <label v-if="folderIntent === 'create'" class="field">
            <span class="field__label">子文件夹名称</span>
            <input v-model="formTitle" class="field__input" type="text" spellcheck="false" placeholder="例如：设计资料" />
          </label>
          <template v-else-if="folderIntent === 'rename'">
            <label class="field">
              <span class="field__label">新的文件夹名称</span>
              <input v-model="formNewFolder" class="field__input" type="text" spellcheck="false" :placeholder="editingFolder.name" />
            </label>
          </template>
          <template v-else>
            <p class="modal__hint">文件夹内的所有书签会一并删除，删除前会自动备份。</p>
            <label class="field">
              <span class="field__label">输入「{{ editingFolder.name }}」以确认删除</span>
              <input v-model="formNewFolder" class="field__input" type="text" spellcheck="false" :placeholder="editingFolder.name" />
            </label>
          </template>
        </template>

        <p v-if="formError" class="modal__error">{{ formError }}</p>

        <div class="modal__actions">
          <button class="btn" @click="closeDialog">取消</button>
          <template v-if="dialog === 'add' || dialog === 'edit'">
            <button class="btn btn--primary" :disabled="dialogBusy" @click="submitDialog">
              {{ dialog === "add" ? "添加" : "保存" }}
            </button>
          </template>
          <template v-else-if="dialog === 'move'">
            <button class="btn btn--primary" :disabled="dialogBusy" @click="submitDialog">移动</button>
          </template>
          <template v-else-if="dialog === 'delete'">
            <button class="btn btn--danger" :disabled="dialogBusy" @click="submitDialog">删除</button>
          </template>
          <template v-else-if="dialog === 'folder' && editingFolder">
            <button
              v-if="folderIntent === 'create'"
              class="btn btn--primary"
              :disabled="dialogBusy"
              @click="submitDialog"
            >
              创建
            </button>
            <button
              v-else-if="folderIntent === 'rename'"
              class="btn btn--primary"
              :disabled="dialogBusy"
              @click="renameCurrentFolder(editingFolder)"
            >
              重命名
            </button>
            <button
              v-else
              class="btn btn--danger"
              :disabled="dialogBusy"
              @click="deleteCurrentFolder(editingFolder)"
            >
              删除文件夹
            </button>
          </template>
        </div>
      </div>
    </div>

    <transition name="toast">
      <div v-if="toastMsg" class="toast">{{ toastMsg }}</div>
    </transition>
  </div>
</template>
