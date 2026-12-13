import {
  openPath,
  sshOpen,
  type PathMode,
  type SshHost,
} from "./api.ts";
import type { OpenMode } from "./types";

export type DetectedKind = "jira" | "url" | "path" | "ssh";

export interface DetectedAction {
  id: string;
  label: string;
  hint: string;
  run: () => Promise<void>;
}

export interface Detected {
  kind: DetectedKind;
  badge: string;
  title: string;
  subtitle: string;
  actions: DetectedAction[];
}

interface DetectContext {
  sshHosts: SshHost[];
  openUrl: (url: string, mode: OpenMode) => Promise<void>;
  browserMode: OpenMode;
}

const JIRA_KEY = "lumen.jiraBase";
/** Placeholder Jira base; point it at your own server from the settings panel. */
export const DEFAULT_JIRA_BASE = "http://jira.example.com/browse/";

/** localStorage is absent when the module is exercised from Node tests. */
function store(): Storage | null {
  try {
    return typeof localStorage === "undefined" ? null : localStorage;
  } catch {
    return null;
  }
}

export function jiraBase(): string {
  const stored = store()?.getItem(JIRA_KEY) ?? null;
  const base = stored && stored.trim() ? stored.trim() : DEFAULT_JIRA_BASE;
  return base.endsWith("/") ? base : `${base}/`;
}

export function setJiraBase(value: string): void {
  const storage = store();
  if (!storage) return;
  if (value.trim()) storage.setItem(JIRA_KEY, value.trim());
  else storage.removeItem(JIRA_KEY);
}

/** `PROJ-123`, `ABC-1` -- Jira issue keys, not paths. */
const JIRA_RE = /^[A-Za-z][A-Za-z0-9]{0,9}-\d{1,6}$/;
const URL_RE = /^(https?):\/\/\S+$/i;
const IP_RE = /^\d{1,3}(\.\d{1,3}){3}(:\d+)?(\/\S*)?$/;
const HOST_RE =
  /^(?:[A-Za-z0-9](?:[A-Za-z0-9-]*[A-Za-z0-9])?\.)+[A-Za-z]{2,}(:\d+)?(\/\S*)?$/;
const DRIVE_RE = /^[A-Za-z]:$/;

function stripQuotes(text: string): string {
  const trimmed = text.trim();
  if (
    trimmed.length > 1 &&
    ((trimmed.startsWith('"') && trimmed.endsWith('"')) ||
      (trimmed.startsWith("'") && trimmed.endsWith("'")))
  ) {
    return trimmed.slice(1, -1).trim();
  }
  return trimmed;
}

function isLocalPath(text: string): boolean {
  if (text.length < 3) return false;
  if (DRIVE_RE.test(text.slice(0, 2)) && (text[2] === "\\" || text[2] === "/")) return true;
  return text.startsWith("\\\\") || text.startsWith("//");
}

function localName(path: string): string {
  const parts = path.replace(/[\\/]+$/, "").split(/[\\/]/);
  return parts[parts.length - 1] || path;
}

function pathActions(path: string): DetectedAction[] {
  const make = (id: PathMode, label: string, hint: string): DetectedAction => ({
    id,
    label,
    hint,
    run: () => openPath(path, id),
  });
  return [
    make("explorer", "在资源管理器打开", "Enter"),
    make("vscode", "在 VS Code 打开", "Alt+2"),
    make("terminal", "在终端打开", "Alt+3"),
  ];
}

function sshActions(target: string, host: SshHost | undefined): DetectedAction[] {
  const label = host
    ? `${host.alias}${host.user ? ` (${host.user}@${host.hostname})` : ` (${host.hostname})`}`
    : target;
  return [
    {
      id: "ssh",
      label: "打开 SSH 终端",
      hint: "Enter",
      run: () => sshOpen(target, "terminal"),
    },
    {
      id: "ssh-vscode",
      label: "以 VS Code 远程打开",
      hint: "Alt+2",
      run: () => sshOpen(target, "vscode"),
    },
    { id: "meta", label, hint: "", run: async () => {} },
  ].slice(0, 2);
}

function withUrlScheme(text: string): string {
  const hostPart = text.split("/")[0];
  const host = hostPart.split(":")[0];
  const looksLikeIp = IP_RE.test(hostPart) || /^\d{1,3}(\.\d{1,3}){3}$/.test(host);
  const isLocal = looksLikeIp || host.toLowerCase() === "localhost" || !host.includes(".");
  return `${isLocal ? "http" : "https"}://${text}`;
}

/**
 * Turns whatever the user pasted into a concrete set of actions.
 * Returns null when the text is just a search term.
 */
export function detect(rawInput: string, ctx: DetectContext): Detected | null {
  const text = stripQuotes(rawInput);
  // "ssh host" is two words by design; everything else must be a single token.
  const sshPrefixed = /^ssh\s+\S+$/i.test(text);
  if (text.length < 3 || (/\s/.test(text) && !sshPrefixed)) return null;

  if (JIRA_RE.test(text)) {
    const url = `${jiraBase()}${text.toUpperCase()}`;
    return {
      kind: "jira",
      badge: "J",
      title: `打开 Jira 工单 ${text.toUpperCase()}`,
      subtitle: url,
      actions: [
        {
          id: "jira",
          label: "在浏览器打开",
          hint: "Enter",
          run: () => ctx.openUrl(url, ctx.browserMode),
        },
      ],
    };
  }

  if (URL_RE.test(text)) {
    return {
      kind: "url",
      badge: "U",
      title: "打开链接",
      subtitle: text,
      actions: [
        {
          id: "url",
          label: "在浏览器打开",
          hint: "Enter",
          run: () => ctx.openUrl(text, ctx.browserMode),
        },
        {
          id: "url-default",
          label: "用默认浏览器打开",
          hint: "Alt+2",
          run: () => ctx.openUrl(text, "default"),
        },
      ],
    };
  }

  if (isLocalPath(text)) {
    return {
      kind: "path",
      badge: "P",
      title: localName(text) || text,
      subtitle: text,
      actions: pathActions(text),
    };
  }

  const sshTarget = sshPrefixed
    ? text.replace(/^ssh\s+/i, "").trim()
    : text.startsWith("ssh-remote+")
      ? text.slice("ssh-remote+".length)
      : text;
  const host = ctx.sshHosts.find(
    (entry) =>
      entry.alias.toLowerCase() === sshTarget.toLowerCase() ||
      entry.hostname.toLowerCase() === sshTarget.toLowerCase(),
  );
  if (host) {
    return {
      kind: "ssh",
      badge: "S",
      title: `连接 ${host.alias}`,
      subtitle: host.user ? `${host.user}@${host.hostname}` : host.hostname,
      actions: sshActions(host.alias, host),
    };
  }

  if (IP_RE.test(text) || HOST_RE.test(text)) {
    const url = withUrlScheme(text);
    return {
      kind: "url",
      badge: "U",
      title: "打开网址",
      subtitle: url,
      actions: [
        {
          id: "host",
          label: "在浏览器打开",
          hint: "Enter",
          run: () => ctx.openUrl(url, ctx.browserMode),
        },
        {
          id: "host-ssh",
          label: "以 SSH 连接",
          hint: "Alt+2",
          run: () => sshOpen(text, "terminal"),
        },
      ],
    };
  }

  return null;
}
