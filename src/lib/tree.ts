import type { Bookmark } from "./types";

export interface FolderNode {
  /** Full folder path, also used as the expansion key. */
  key: string;
  name: string;
  depth: number;
  folders: FolderNode[];
  bookmarks: Bookmark[];
  /** Number of bookmarks in this folder and all descendants. */
  total: number;
  /** Full path including the root label ("收藏夹栏 / 开发"). */
  parts: string[];
}

export type TreeRow =
  | { kind: "folder"; node: FolderNode; expanded: boolean; depth: number }
  | { kind: "bookmark"; bookmark: Bookmark; depth: number };

const SEP = " / ";

/**
 * Rebuilds the folder hierarchy from flat paths.
 * `stripRoot` drops the "收藏夹栏" style label when the view is already
 * scoped to one root, so the tree starts at the user's own folders.
 */
export function buildTree(
  bookmarks: Bookmark[],
  stripRoot: boolean,
  compareBookmarks: (a: Bookmark, b: Bookmark) => number,
): FolderNode[] {
  const roots: FolderNode[] = [];
  const index = new Map<string, FolderNode>();

  for (const bookmark of bookmarks) {
    const parts = stripRoot ? bookmark.pathParts.slice(1) : bookmark.pathParts;
    if (parts.length === 0) {
      // Bookmark sitting directly in the root: park it in a synthetic node.
      const key = SEP;
      let loose = index.get(key);
      if (!loose) {
        loose = { key, name: "根目录", depth: 0, folders: [], bookmarks: [], total: 0, parts: [] };
        index.set(key, loose);
        roots.push(loose);
      }
      loose.bookmarks.push(bookmark);
      continue;
    }

    let level = roots;
    let parent: FolderNode | undefined;
    for (let i = 0; i < parts.length; i++) {
      const key = parts.slice(0, i + 1).join(SEP);
      let node = index.get(key);
      if (!node) {
        node = {
          key,
          name: parts[i],
          depth: i,
          folders: [],
          bookmarks: [],
          total: 0,
          parts: parts.slice(0, i + 1),
        };
        index.set(key, node);
        level.push(node);
      }
      if (!node.parts.length) node.parts = [bookmark.rootLabel, ...parts.slice(0, i + 1)];
      parent = node;
      level = node.folders;
    }
    parent?.bookmarks.push(bookmark);
  }

  const sortRecursive = (nodes: FolderNode[]) => {
    nodes.sort((a, b) => a.name.localeCompare(b.name, "zh-CN", { numeric: true }));
    for (const node of nodes) {
      node.bookmarks.sort(compareBookmarks);
      sortRecursive(node.folders);
      node.total =
        node.bookmarks.length + node.folders.reduce((sum, child) => sum + child.total, 0);
    }
  };
  sortRecursive(roots);
  return roots;
}

export function flattenTree(nodes: FolderNode[], expanded: Set<string>): TreeRow[] {
  const rows: TreeRow[] = [];
  const walk = (list: FolderNode[]) => {
    for (const node of list) {
      const isOpen = expanded.has(node.key);
      rows.push({ kind: "folder", node, expanded: isOpen, depth: node.depth });
      if (!isOpen) continue;
      // Subfolders first, then the bookmarks that live directly in this folder.
      walk(node.folders);
      for (const bookmark of node.bookmarks) {
        rows.push({ kind: "bookmark", bookmark, depth: node.depth + 1 });
      }
    }
  };
  walk(nodes);
  return rows;
}

export function allFolderKeys(nodes: FolderNode[]): string[] {
  const keys: string[] = [];
  const walk = (list: FolderNode[]) => {
    for (const node of list) {
      keys.push(node.key);
      walk(node.folders);
    }
  };
  walk(nodes);
  return keys;
}

/** Folders shown by default: only the first level, so nothing is dumped at once. */
export function defaultExpanded(nodes: FolderNode[]): string[] {
  return nodes.map((node) => node.key);
}

export function parentKeyOf(key: string): string | null {
  const parts = key.split(SEP);
  if (parts.length <= 1) return null;
  return parts.slice(0, -1).join(SEP);
}
