export interface Bookmark {
  id: string;
  title: string;
  url: string;
  path: string;
  pathParts: string[];
  root: string;
  rootLabel: string;
  profile: string;
  profileLabel: string;
  dateAddedMs: number;
  duplicates: number;
}

export interface ProfileInfo {
  dir: string;
  label: string;
  count: number;
}

export interface Snapshot {
  bookmarks: Bookmark[];
  profiles: ProfileInfo[];
  revision: number;
  source: string;
  warnings: string[];
}

export type RootFilter = "all" | "bookmark_bar" | "other" | "synced" | "workspaces_v2";
export type NavKey =
  | RootFilter
  | "starred"
  | "recent"
  | "duplicates"
  | "vscode"
  | "vscodeRemote"
  | "vscodeWorkspace"
  | "notes"
  | "winc";
export type OpenMode = "edge" | "default";

export interface SearchHit {
  bookmark: Bookmark;
  score: number;
  titleMatches: number[];
  pathMatches: number[];
}
