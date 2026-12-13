import type { Bookmark, SearchHit } from "./types";

const SEPARATORS = " \t/\\-_.:|?&=#@+()[]{}<>，。、·";

function isBoundary(text: string, index: number): boolean {
  if (index === 0) return true;
  return SEPARATORS.includes(text[index - 1]);
}

/**
 * Subsequence match with light scoring: consecutive runs, word starts and
 * exact-case positions score higher, long gaps score lower.
 */
function matchSubsequence(text: string, needle: string): { score: number; indices: number[] } | null {
  if (!needle) return { score: 0, indices: [] };
  const lowerText = text.toLowerCase();
  const indices: number[] = [];
  let score = 0;
  let cursor = 0;
  let previous = -2;

  for (const raw of needle) {
    const target = raw.toLowerCase();
    let found = -1;
    for (let i = cursor; i < lowerText.length; i++) {
      if (lowerText[i] === target) {
        found = i;
        break;
      }
    }
    if (found === -1) return null;

    let step = 1;
    if (found === previous + 1) step += 3;
    if (isBoundary(text, found)) step += 2;
    if (text[found] === raw) step += 0.5;
    if (previous >= 0) step -= Math.min(found - previous - 1, 6) * 0.2;
    score += step;

    indices.push(found);
    previous = found;
    cursor = found + 1;
  }

  if (lowerText.includes(needle.toLowerCase())) score += 6;
  return { score, indices };
}

function normaliseUrl(url: string): string {
  return url.replace(/^[a-z]+:\/\//i, "");
}

function fieldScore(text: string, needle: string): { score: number; indices: number[] } | null {
  if (!text) return null;
  return matchSubsequence(text, needle);
}

export function searchBookmarks(bookmarks: Bookmark[], query: string): SearchHit[] {
  const tokens = query.trim().toLowerCase().split(/\s+/).filter(Boolean);
  if (tokens.length === 0) return [];

  const hits: SearchHit[] = [];
  for (const bookmark of bookmarks) {
    const urlText = normaliseUrl(bookmark.url);
    let total = 0;
    let titleMatches: number[] = [];
    let pathMatches: number[] = [];
    let matchedAll = true;

    for (const token of tokens) {
      const title = fieldScore(bookmark.title, token);
      const path = fieldScore(bookmark.path, token);
      const url = fieldScore(urlText, token);

      if (!title && !path && !url) {
        matchedAll = false;
        break;
      }

      const best = Math.max(
        title ? title.score : 0,
        path ? path.score * 0.6 : 0,
        url ? url.score * 0.4 : 0,
      );
      total += best;

      if (title && titleMatches.length === 0) titleMatches = title.indices;
      if (path && pathMatches.length === 0) pathMatches = path.indices;
    }

    if (!matchedAll) continue;
    if (bookmark.title.toLowerCase() === query.trim().toLowerCase()) total += 12;
    if (bookmark.title.toLowerCase().startsWith(query.trim().toLowerCase())) total += 5;

    hits.push({ bookmark, score: total, titleMatches, pathMatches });
  }

  hits.sort((a, b) => b.score - a.score || a.bookmark.title.localeCompare(b.bookmark.title, "zh-CN"));
  return hits;
}

export interface NoteSearchHit {
  note: import("./api").Note;
  score: number;
  textMatches: number[];
}

/**
 * Fuzzy-matches quick notes with the same scoring as `searchBookmarks`, but
 * over the note text only. The input order (pinned first, newest edit first)
 * survives because the sort below is stable for equal scores.
 */
export function searchNotes(notes: import("./api").Note[], query: string): NoteSearchHit[] {
  const tokens = query.trim().toLowerCase().split(/\s+/).filter(Boolean);
  if (tokens.length === 0) return [];

  const hits: NoteSearchHit[] = [];
  for (const note of notes) {
    let total = 0;
    let textMatches: number[] = [];
    let matchedAll = true;

    for (const token of tokens) {
      const text = fieldScore(note.content, token);
      if (!text) {
        matchedAll = false;
        break;
      }
      total += text.score;
      if (textMatches.length === 0) textMatches = text.indices;
    }

    if (!matchedAll) continue;
    if (note.content.toLowerCase() === query.trim().toLowerCase()) total += 12;
    if (note.content.toLowerCase().startsWith(query.trim().toLowerCase())) total += 5;
    if (note.pinned) total += 2;

    hits.push({ note, score: total, textMatches });
  }

  hits.sort((a, b) => b.score - a.score);
  return hits;
}
