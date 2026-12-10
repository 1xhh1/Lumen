import { invoke } from "@tauri-apps/api/core";
import type { OpenMode, Snapshot } from "./types";

export interface TabInfo {
  title: string;
  url: string;
  active: boolean;
  window: string;
}

export interface EdgeTabs {
  ok: boolean;
  reason: string;
  tabs: TabInfo[];
  profileLabel: string;
}

export interface AddResult {
  ok: boolean;
  message: string;
  folder: string;
  url: string;
  verified: boolean;
  backup: string;
}

export interface FolderOption {
  label: string;
  parts: string[];
}

export function scanBookmarks(): Promise<Snapshot> {
  return invoke<Snapshot>("scan_bookmarks");
}

/**
 * Cheap fingerprint of the bookmark files. Polling this instead of hauling the
 * whole snapshot over IPC keeps idle cycles from re-rendering the list.
 */
export function bookmarksRevision(): Promise<number> {
  return invoke<number>("bookmarks_revision");
}

export function openBookmark(url: string, profile: string, mode: OpenMode): Promise<void> {
  return invoke<void>("open_bookmark", { url, profile, mode });
}

export function openBookmarksFolder(): Promise<void> {
  return invoke<void>("open_bookmarks_folder");
}

export function edgeAvailable(): Promise<boolean> {
  return invoke<boolean>("edge_available");
}

export function edgeRunning(): Promise<boolean> {
  return invoke<boolean>("edge_running");
}

export function edgeTabs(): Promise<EdgeTabs> {
  return invoke<EdgeTabs>("edge_tabs");
}

export function addBookmark(
  url: string,
  title: string,
  folderPath: string[],
  profile: string,
): Promise<AddResult> {
  return invoke<AddResult>("add_bookmark", { url, title, folderPath, profile });
}

export function exportBookmarks(): Promise<string> {
  return invoke<string>("export_bookmarks");
}

export interface VscodeEntry {
  uri: string;
  name: string;
  path: string;
  kind: string;
  remoteHost: string;
  lastUsedMs: number;
  exists: boolean;
  gitBranch: string;
  gitDirty: number;
}

export interface VscodeSnapshot {
  entries: VscodeEntry[];
  installed: boolean;
  source: string;
}

/** Fast scan: folder list + branch names (plain file reads). */
export function vscodeRecent(force = false): Promise<VscodeSnapshot> {
  return invoke<VscodeSnapshot>("vscode_recent", { force, withGit: false });
}

/** Dirty counts need `git status` per repo (~5 s), so they load separately. */
export function vscodeDirty(): Promise<VscodeSnapshot> {
  return invoke<VscodeSnapshot>("vscode_dirty");
}

export function vscodeOpen(uri: string, kind: string): Promise<void> {
  return invoke<void>("vscode_open", { uri, kind });
}

export interface SshHost {
  alias: string;
  hostname: string;
  user: string;
}

export type PathMode = "explorer" | "vscode" | "terminal" | "reveal";

export function sshHosts(): Promise<SshHost[]> {
  return invoke<SshHost[]>("ssh_hosts");
}

export function sshOpen(host: string, mode: "terminal" | "vscode"): Promise<void> {
  return invoke<void>("ssh_open", { host, mode });
}

export function openPath(path: string, mode: PathMode): Promise<void> {
  return invoke<void>("open_path", { path, mode });
}
