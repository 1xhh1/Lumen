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
