// Headless UI check: serves dist/, opens it in headless Edge with a stubbed
// Tauri IPC layer, and asserts that the real bundle renders and filters.
// Usage: node scripts/ui_check.mjs <fixture.json>

import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { existsSync } from "node:fs";
import { createServer as createNetServer } from "node:net";
import { spawn } from "node:child_process";
import { mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, extname, resolve } from "node:path";

const DIST = resolve(import.meta.dirname, "..", "dist");
const FIXTURE_PATH = process.argv[2];
const EDGE = [
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
].find((p) => existsSync(p));

if (!FIXTURE_PATH) throw new Error("pass the fixture json path");
if (!EDGE) throw new Error("msedge.exe not found");

const fixture = JSON.parse(await readFile(FIXTURE_PATH, "utf8"));

const MIME = {
  ".html": "text/html; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".svg": "image/svg+xml",
  ".ico": "image/x-icon",
  ".png": "image/png",
};

function freePort() {
  return new Promise((res) => {
    const srv = createNetServer();
    srv.listen(0, "127.0.0.1", () => {
      const { port } = srv.address();
      srv.close(() => res(port));
    });
  });
}

const webPort = await freePort();
const cdpPort = await freePort();

const server = createServer(async (req, res) => {
  const urlPath = decodeURIComponent((req.url ?? "/").split("?")[0]);
  const filePath = resolve(DIST, "." + (urlPath === "/" ? "/index.html" : urlPath));
  if (!filePath.startsWith(DIST)) {
    res.writeHead(403).end();
    return;
  }
  try {
    const body = await readFile(filePath);
    res.writeHead(200, { "content-type": MIME[extname(filePath)] ?? "application/octet-stream" });
    res.end(body);
  } catch {
    res.writeHead(404).end("not found");
  }
});
await new Promise((r) => server.listen(webPort, "127.0.0.1", r));

const appUrl = `http://127.0.0.1:${webPort}/`;
const profileDir = mkdtempSync(join(tmpdir(), "lumen-ui-"));

const edge = spawn(
  EDGE,
  [
    "--headless=new",
    "--disable-gpu",
    "--no-first-run",
    "--no-default-browser-check",
    "--disable-extensions",
    `--user-data-dir=${profileDir}`,
    `--remote-debugging-port=${cdpPort}`,
    "--window-size=1060,720",
    "about:blank",
  ],
  { stdio: "ignore" },
);

async function target() {
  const deadline = Date.now() + 30_000;
  while (Date.now() < deadline) {
    try {
      const list = await (await fetch(`http://127.0.0.1:${cdpPort}/json/list`)).json();
      const page = list.find((t) => t.type === "page" && t.webSocketDebuggerUrl);
      if (page) return page;
    } catch {
      /* not up yet */
    }
    await new Promise((r) => setTimeout(r, 300));
  }
  throw new Error("headless Edge did not expose a page target");
}

const page = await target();
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((res, rej) => {
  ws.addEventListener("open", res, { once: true });
  ws.addEventListener("error", rej, { once: true });
});

let nextId = 1;
const pending = new Map();
ws.addEventListener("message", (event) => {
  const msg = JSON.parse(event.data);
  if (msg.id && pending.has(msg.id)) {
    const { resolve: done, reject } = pending.get(msg.id);
    pending.delete(msg.id);
    msg.error ? reject(new Error(JSON.stringify(msg.error))) : done(msg.result);
  }
});

function send(method, params = {}) {
  const id = nextId++;
  ws.send(JSON.stringify({ id, method, params }));
  return new Promise((done, reject) => pending.set(id, { resolve: done, reject }));
}

async function evaluate(expression, awaitPromise = false) {
  const result = await send("Runtime.evaluate", {
    expression,
    returnByValue: true,
    awaitPromise,
  });
  if (result.exceptionDetails) {
    throw new Error(result.exceptionDetails.exception?.description ?? "page exception");
  }
  return result.result.value;
}

await send("Page.enable");
await send("Runtime.enable");

const stub = `
window.__TAURI_INTERNALS__ = {
  metadata: { currentWindow: { label: "main" }, currentWebview: { label: "main" } },
  transformCallback: (cb) => cb,
  convertFileSrc: (p) => p,
  invoke: (cmd, args) => {
    window.__CALLS__ = window.__CALLS__ || [];
    window.__CALLS__.push({ cmd, args });
    if (cmd === "scan_bookmarks") return Promise.resolve(${JSON.stringify(fixture)});
    if (cmd === "edge_available") return Promise.resolve(true);
    if (cmd === "edge_running") return Promise.resolve(true);
    if (cmd === "edge_tabs") return Promise.resolve({
      ok: true, reason: "", profileLabel: "默认",
      tabs: [
        { title: "当前测试页面", url: "https://example.com/live-page", active: true, window: "窗A", browser: "Edge" },
        { title: "第二个页面", url: "https://example.org/second", active: false, window: "窗A", browser: "Edge" },
        { title: "无地址页面", url: "", active: false, window: "窗A", browser: "Edge" },
      ],
    });
    if (cmd === "add_bookmark") return Promise.resolve({
      ok: true, message: '已收藏到「收藏夹栏」', folder: "收藏夹栏",
      url: args?.url ?? "", verified: true, backup: "C:/tmp/backup.json",
    });
    if (cmd === "export_bookmarks") return Promise.resolve("C:/tmp/export.html");
    if (cmd === "vscode_recent") {
      const snap = {
      installed: true,
      source: "C:/Users/x/AppData/Roaming/Code",
      entries: [
        { uri: "file:///d%3A/work/demo-project", name: "demo-project", path: "D:/work/demo-project",
          kind: "folder", remoteHost: "", lastUsedMs: Date.now() - 3_600_000, exists: true,
          gitBranch: "main", gitDirty: 0 },
        { uri: "vscode-remote://ssh-remote%2B203.0.113.5/home/x/ws", name: "ws",
          path: "203.0.113.5:/home/x/ws", kind: "remote:ssh-remote", remoteHost: "203.0.113.5",
          lastUsedMs: Date.now() - 86_400_000, exists: true },
        { uri: "file:///d%3A/gone", name: "gone", path: "D:/gone",
          kind: "folder", remoteHost: "", lastUsedMs: 0, exists: false },
        { uri: "file:///d%3A/work/team.code-workspace", name: "team",
          path: "D:/work/team.code-workspace", kind: "workspace", remoteHost: "",
          lastUsedMs: Date.now() - 7_200_000, exists: true },
      ],
      };
      window.__VSC_LOG__ = window.__VSC_LOG__ || [];
      window.__VSC_LOG__.push({ n: snap.entries.length, args: JSON.stringify(args || {}), at: Math.round(performance.now()) });
      return Promise.resolve(snap);
    }
    if (cmd === "vscode_dirty") return Promise.resolve({
      installed: true,
      source: "stub",
      entries: [
        { uri: "file:///d%3A/work/demo-project", gitDirty: 3 },
      ],
    });
    if (cmd === "vscode_open") return Promise.resolve(null);
    if (cmd === "ssh_hosts") return Promise.resolve([
      { alias: "demo", hostname: "203.0.113.146", user: "dev" },
      { alias: "board", hostname: "203.0.113.126", user: "" },
    ]);
    if (cmd === "ssh_open" || cmd === "open_path") return Promise.resolve(null);
    if (cmd === "notes_list") return Promise.resolve({
      notes: [
        { id: "n-pinned", content: "置顶的便签：发布前跑 ui_check", pinned: true,
          createdMs: Date.now() - 86_400_000, updatedMs: Date.now() - 3_600_000 },
        { id: "n-new", content: "普通便签：记得给后端补单测", pinned: false,
          createdMs: Date.now() - 7_200_000, updatedMs: Date.now() - 7_200_000 },
        { id: "n-old", content: "更早的便签", pinned: false,
          createdMs: Date.now() - 172_800_000, updatedMs: Date.now() - 172_800_000 },
      ],
      warning: "",
    });
    if (cmd === "notes_add") return Promise.resolve({
      notes: [{ id: "n-added", content: args?.content ?? "", pinned: false,
        createdMs: Date.now(), updatedMs: Date.now() }],
      warning: "",
    });
    if (cmd === "notes_copy") return Promise.resolve("置顶的便签：发布前跑 ui_check");
    return Promise.resolve(null);
  },
};
`;
await send("Page.addScriptToEvaluateOnNewDocument", { source: stub });
await send("Page.navigate", { url: appUrl });

const deadline = Date.now() + 20_000;
let rows = 0;
while (Date.now() < deadline) {
  rows = await evaluate('document.querySelectorAll(".row").length').catch(() => 0);
  if (rows > 0) break;
  await new Promise((r) => setTimeout(r, 300));
}

const snapshot = await evaluate(`(() => {
  const css = (sel, prop) => {
    const el = document.querySelector(sel);
    return el ? getComputedStyle(el).getPropertyValue(prop) : null;
  };
  const iconSizes = [...document.querySelectorAll('.nav-icon svg')].map((svg) => {
    const rect = svg.getBoundingClientRect();
    return Math.round(Math.min(rect.width, rect.height));
  });
  const indent = [...document.querySelectorAll('.row, .frow')].map((row) =>
    Math.round(parseFloat(getComputedStyle(row).paddingLeft)),
  );
  return {
    title: document.title,
    subtitle: document.querySelector('.titlebar__subtitle')?.textContent ?? '',
    rows: document.querySelectorAll('.row').length,
    folders: document.querySelectorAll('.frow').length,
    openFolders: document.querySelectorAll('.frow.is-open').length,
    selected: document.querySelectorAll('.is-selected').length,
    nav: [...document.querySelectorAll('.nav-item')].map(n => n.textContent.replace(/\\s+/g, ' ').trim()),
    navIconCount: iconSizes.length,
    navIconMin: iconSizes.length ? Math.min(...iconSizes) : 0,
    navGroupLabels: [...document.querySelectorAll('.nav-group-label')].map(n => n.textContent.trim()),
    vscodeLogoInNav: document.querySelectorAll('.nav-item svg path[fill="#007ACC"]').length,
    activeMarker: css('.nav-item.active', 'position'),
    minIndent: indent.length ? Math.min(...indent) : 0,
    maxIndent: indent.length ? Math.max(...indent) : 0,
    sidebarWidth: Math.round(document.querySelector('.sidebar')?.getBoundingClientRect().width ?? 0),
    firstFolder: document.querySelector('.frow__name')?.textContent?.trim() ?? '',
    bodyBg: css('body', 'background-color'),
    rowRadius: css('.row', 'border-radius'),
  };
})()`);

// Expanding the first closed folder must reveal its children.
const treeToggle = await evaluate(`(async () => {
  const rowsBefore = document.querySelectorAll('.row').length + document.querySelectorAll('.frow').length;
  const target = [...document.querySelectorAll('.frow')].find((el) => !el.classList.contains('is-open'));
  if (!target) return { skipped: true, rowsBefore, rowsAfter: rowsBefore };
  target.click();
  await new Promise(r => setTimeout(r, 200));
  const rowsAfter = document.querySelectorAll('.row').length + document.querySelectorAll('.frow').length;
  target.click();
  await new Promise(r => setTimeout(r, 200));
  const rowsCollapsed = document.querySelectorAll('.row').length + document.querySelectorAll('.frow').length;
  return { skipped: false, rowsBefore, rowsAfter, rowsCollapsed };
})()`, true);

// Ctrl+E must expand every folder, second press collapses again.
const expandKey = await evaluate(`(async () => {
  const count = () => document.querySelectorAll('.row').length + document.querySelectorAll('.frow').length;
  const before = count();
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 'e', ctrlKey: true, bubbles: true }));
  await new Promise(r => setTimeout(r, 220));
  const expanded = count();
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 'e', ctrlKey: true, bubbles: true }));
  await new Promise(r => setTimeout(r, 220));
  return { before, expanded, collapsed: count() };
})()`, true);

// All open tabs must be listed, and the picked one must be the one bookmarked.
const nowPanel = await evaluate(`(async () => {
  await new Promise(r => setTimeout(r, 400));
  const rows = [...document.querySelectorAll('.tabrow')];
  const count = document.querySelector('.now__count')?.textContent?.trim() ?? '';
  // Pick the second tab, then bookmark it.
  rows[1]?.click();
  await new Promise(r => setTimeout(r, 150));
  const save = [...document.querySelectorAll('.btn')].find(b => b.textContent.includes('收藏到 Edge'));
  const disabledForNoUrl = (() => {
    rows[2]?.click();
    return new Promise(r => setTimeout(() => r(save?.disabled ?? false), 120));
  })();
  const disabled = await disabledForNoUrl;
  rows[1]?.click();
  await new Promise(r => setTimeout(r, 120));
  save?.click();
  await new Promise(r => setTimeout(r, 250));
  const calls = (window.__CALLS__ || []).filter(c => c.cmd === 'add_bookmark');
  return {
    count,
    rows: rows.length,
    titles: rows.map(r => r.querySelector('.tabrow__title')?.textContent?.trim() ?? ''),
    activeBadges: rows.filter(r => r.querySelector('.tabrow__active')).length,
    disabledWithoutUrl: disabled,
    addCall: calls[0]?.args ?? null,
    folderOptions: document.querySelectorAll('.now__folder option').length,
  };
})()`, true);

// Duplicate view: sidebar entry must list only duplicated links with a ×N badge.
const dupView = await evaluate(`(async () => {
  const item = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('重复链接'));
  if (!item) return { ok: false, reason: 'no-nav-item' };
  item.click();
  await new Promise(r => setTimeout(r, 300));
  const rows = [...document.querySelectorAll('.row')];
  const pills = rows.map(r => r.querySelector('.pill')?.textContent?.trim() ?? '').filter(Boolean);
  const label = document.querySelector('.workspace__meta')?.textContent ?? '';
  const back = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部书签'));
  back?.click();
  await new Promise(r => setTimeout(r, 250));
  return { ok: true, rows: rows.length, pills: pills.slice(0, 3), label: label.trim().slice(0, 40) };
})()`, true);

// VS Code view: recent workspaces, remote badge, missing badge, open call.
const vscodeView = await evaluate(`(async () => {
  // Earlier blocks leave a query behind; clear it so the list is unfiltered.
  const input = document.querySelector('.search input');
  input.value = '';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await new Promise(r => setTimeout(r, 200));
  const item = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部项目'));
  if (!item) return { ok: false, reason: 'no-nav-item' };
  item.click();
  // Wait for the async vscode scan to land instead of a fixed sleep.
  for (let i = 0; i < 40; i++) {
    if (document.querySelectorAll('.vrow').length >= 4) break;
    await new Promise(r => setTimeout(r, 150));
  }
  await new Promise(r => setTimeout(r, 200));
  const rows = [...document.querySelectorAll('.vrow')];
  const metaAtRead = document.querySelector('.workspace__meta')?.textContent?.replace(/\s+/g, ' ').trim().slice(0, 30) ?? '';
  const result = {
    ok: true,
    rows: rows.length,
    subtitle: document.querySelector('.titlebar__subtitle')?.textContent ?? '',
    activeNavText: document.querySelector('.nav-item.active')?.textContent?.replace(/\s+/g,' ').trim() ?? '',
    allNavLabels: [...document.querySelectorAll('.nav-item')].map(n => n.textContent.replace(/\s+/g,' ').trim()),
    names: rows.map(r => r.querySelector('.vrow__name')?.textContent?.trim() ?? ''),
    remoteTags: document.querySelectorAll('.vtag--remote').length,
    missingTags: document.querySelectorAll('.vtag--missing').length,
    logoTiles: document.querySelectorAll('.vrow__tile svg path[fill="#007ACC"]').length,
    paths: rows.map(r => r.querySelector('.vrow__path')?.textContent?.trim() ?? ''),
    times: rows.map(r => r.querySelector('.vrow__when')?.textContent?.trim() ?? ''),
    segmentedHidden: !document.querySelector('.segmented'),
    tabsPanelHidden: !document.querySelector('.now'),
  };
  rows[0]?.click();
  await new Promise(r => setTimeout(r, 250));
  const calls = (window.__CALLS__ || []).filter(c => c.cmd === 'vscode_open');
  result.openCall = calls[0]?.args ?? null;

  const clickNav = async (label, ms = 260) => {
    const item = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes(label));
    item?.click();
    await new Promise(r => setTimeout(r, ms));
  };
  for (let i = 0; i < 30; i++) {
    const txt = document.querySelector('.vtag--branch')?.textContent ?? '';
    if (txt.includes('●3')) break;
    await new Promise(r => setTimeout(r, 150));
  }
  result.branchTags = [...document.querySelectorAll('.vtag--branch')].map(t => t.textContent.replace(/\s+/g, ' ').trim());
  const termBtn = document.querySelector('.vact[title*="终端"]');
  termBtn?.click();
  await new Promise(r => setTimeout(r, 250));
  const pathCalls = (window.__CALLS__ || []).filter(c => c.cmd === 'open_path');
  result.terminalCall = pathCalls.at(-1)?.args ?? null;

  await clickNav('远程会话');
  result.remoteRows = document.querySelectorAll('.vrow').length;
  await clickNav('工作区文件');
  result.workspaceRows = document.querySelectorAll('.vrow').length;

  const back = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部书签'));
  back?.click();
  await new Promise(r => setTimeout(r, 250));
  return result;
})()`, true);

// Smart input: recognise a Jira key, a path and an SSH alias, and run actions.
const smartInput = await evaluate(`(async () => {
  const input = document.querySelector('.search input');
  const type = async (value) => {
    input.focus();
    input.value = value;
    input.dispatchEvent(new Event('input', { bubbles: true }));
    await new Promise(r => setTimeout(r, 260));
  };
  const card = () => document.querySelector('.act');
  window.__CALLS__ = [];
  const calls = (name) => (window.__CALLS__ || []).filter(c => c.cmd === name);

  await type('PROJ-1672');
  const jira = {
    present: !!card(),
    title: card()?.querySelector('.act__title')?.textContent?.trim() ?? '',
    sub: card()?.querySelector('.act__sub')?.textContent?.trim() ?? '',
  };
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
  await new Promise(r => setTimeout(r, 300));
  jira.opened = calls('open_bookmark').at(-1)?.args?.url ?? '';

  await type('D:/work/demo-project');
  const path = {
    title: card()?.querySelector('.act__title')?.textContent?.trim() ?? '',
    actions: [...document.querySelectorAll('.act__primary, .act__alt')].map(b => b.textContent.trim()),
  };
  [...document.querySelectorAll('.act__alt')].find(b => b.textContent.includes('VS Code'))?.click();
  await new Promise(r => setTimeout(r, 300));
  const pathCall = calls('open_path').at(-1)?.args ?? null;

  await type('demo');
  const ssh = {
    title: card()?.querySelector('.act__title')?.textContent?.trim() ?? '',
    sub: card()?.querySelector('.act__sub')?.textContent?.trim() ?? '',
  };
  [...document.querySelectorAll('.act__primary')].at(-1)?.click();
  await new Promise(r => setTimeout(r, 300));
  const sshCall = calls('ssh_open').at(-1)?.args ?? null;

  const hideCalls = (window.__CALLS__ || []).filter(c => /window\|hide/.test(String(c.cmd))).length;

  await type('rust book');
  const cleared = !card();

  input.value = '';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await new Promise(r => setTimeout(r, 200));
  return { jira, path, pathCall, ssh, sshCall, hideCalls, searchStillWorks: cleared };
})()`, true);

// Theme switch: open the menu, pick dark, verify the document attributes flip.
const themeSwitch = await evaluate(`(async () => {
  const before = {
    palette: document.documentElement.dataset.colorTheme,
    mode: document.documentElement.dataset.theme,
    bg: getComputedStyle(document.body).backgroundColor,
  };
  document.querySelector('.theme__trigger')?.click();
  await new Promise(r => setTimeout(r, 150));
  const darkBtn = [...document.querySelectorAll('.mode')].find(b => b.textContent.includes('深色'));
  darkBtn?.click();
  await new Promise(r => setTimeout(r, 200));
  const afterDark = {
    palette: document.documentElement.dataset.colorTheme,
    mode: document.documentElement.dataset.theme,
    bg: getComputedStyle(document.body).backgroundColor,
  };
  const grayBtn = [...document.querySelectorAll('.swatch')].find(b => b.textContent.includes('暖灰'));
  grayBtn?.click();
  await new Promise(r => setTimeout(r, 200));
  const afterGray = {
    palette: document.documentElement.dataset.colorTheme,
    mode: document.documentElement.dataset.theme,
    bg: getComputedStyle(document.body).backgroundColor,
  };
  return { before, afterDark, afterGray, panelOpen: !!document.querySelector('.theme__panel') };
})()`, true);

const seedTitle = fixture.bookmarks[0].title.replace(/\s+/g, " ").trim();
const query = /^[\x20-\x7e]+$/.test(seedTitle) ? seedTitle.slice(0, 4) : seedTitle.slice(0, 2);

const search = await evaluate(
  `(async () => {
    const input = document.querySelector('.search input');
    input.focus();
    input.value = ${JSON.stringify(query)};
    input.dispatchEvent(new Event('input', { bubbles: true }));
    await new Promise(r => setTimeout(r, 250));
    const rows = [...document.querySelectorAll('.row')];
    return {
      query: ${JSON.stringify(query)},
      count: rows.length,
      first: rows[0]?.querySelector('.row__title')?.textContent?.trim() ?? '',
      marked: document.querySelectorAll('.row__title mark').length,
    };
  })()`,
  true,
);

const openCall = await evaluate(
  `(async () => {
    window.__CALLS__ = [];
    const expected = document.querySelector('.statusbar .row__url')?.textContent?.trim();
    document.querySelector('.row').dispatchEvent(new MouseEvent('click', { bubbles: true }));
    await new Promise(r => setTimeout(r, 250));
    const call = (window.__CALLS__ || []).filter(c => c.cmd === 'open_bookmark')[0] ?? null;
    return { call, expected };
  })()`,
  true,
);

// Shift+Enter must bypass the browser switch and use the default browser.
const shiftEnter = await evaluate(
  `(async () => {
    window.__CALLS__ = [];
    window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', shiftKey: true, bubbles: true }));
    await new Promise(r => setTimeout(r, 250));
    const calls = (window.__CALLS__ || []).filter(c => c.cmd === 'open_bookmark');
    return calls[calls.length - 1]?.args ?? null;
  })()`,
  true,
);

// Quick notes: sidebar group, pinned-first order, row actions, Ctrl+S save.
const notesView = await evaluate(`(async () => {
  const clickNav = async (label, ms = 280) => {
    const item = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes(label));
    if (!item) return false;
    item.click();
    await new Promise(r => setTimeout(r, ms));
    return true;
  };
  const result = {};
  result.groupLabel = [...document.querySelectorAll('.nav-group-label')].map(n => n.textContent.trim());
  result.sidebarCount = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('便签'))?.textContent.replace(/\\s+/g, ' ').trim() ?? '';

  if (!await clickNav('便签')) return { ok: false, reason: 'no-notes-nav' };
  for (let i = 0; i < 30; i++) {
    if (document.querySelectorAll('.nrow').length >= 3) break;
    await new Promise(r => setTimeout(r, 150));
  }
  const rows = [...document.querySelectorAll('.nrow')];
  result.ok = true;
  result.rows = rows.length;
  result.firstText = rows[0]?.querySelector('.nrow__text')?.textContent?.trim() ?? '';
  result.pinnedFirst = rows[0]?.classList.contains('is-pinned') ?? false;
  result.orderTexts = rows.map(r => r.querySelector('.nrow__text')?.textContent?.trim() ?? '');
  result.meta = document.querySelector('.workspace__meta')?.textContent?.replace(/\\s+/g, ' ').trim().slice(0, 40) ?? '';
  result.subtitle = document.querySelector('.titlebar__subtitle')?.textContent ?? '';
  result.whenShown = rows.some(r => (r.querySelector('.nrow__when')?.textContent ?? '').includes('小时前'));
  result.tabsPanelHidden = !document.querySelector('.now');

  // Copy uses the notes_copy command and the browser clipboard.
  rows[0]?.querySelector('.nact[title*="复制"]')?.click();
  await new Promise(r => setTimeout(r, 250));
  result.copyCalled = (window.__CALLS__ || []).some(c => c.cmd === 'notes_copy');

  // Search inside the notes section reuses the fuzzy matcher.
  const input = document.querySelector('.search input');
  input.value = '单测';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await new Promise(r => setTimeout(r, 250));
  result.filteredRows = document.querySelectorAll('.nrow').length;
  input.value = '';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await new Promise(r => setTimeout(r, 200));

  // Ctrl+S with a selected row must NOT save; Esc first, then Ctrl+S saves.
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true }));
  await new Promise(r => setTimeout(r, 150));
  const callsBefore = (window.__CALLS__ || []).filter(c => c.cmd === 'notes_add').length;
  input.value = '由检查脚本保存的便签';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await new Promise(r => setTimeout(r, 200));
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 's', ctrlKey: true, bubbles: true }));
  await new Promise(r => setTimeout(r, 300));
  result.addCalls = (window.__CALLS__ || []).filter(c => c.cmd === 'notes_add').length - callsBefore;
  result.inputCleared = input.value === '';

  // Back to bookmarks; the notes view must not leak state into it.
  const back = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部书签'));
  back?.click();
  await new Promise(r => setTimeout(r, 250));
  result.bookmarkRowsBack = document.querySelectorAll('.row').length;
  return result;
})()`, true);

ws.close();
edge.kill();
server.close();

const problems = [];
if (snapshot.title !== "Lumen") problems.push(`title=${snapshot.title}`);
if (snapshot.folders === 0) problems.push("tree view rendered no folders");
if (snapshot.openFolders === 0) problems.push("no folder expanded by default");
if (snapshot.rows === 0) problems.push("no bookmark rows rendered");
if (snapshot.selected !== 1) problems.push(`selected=${snapshot.selected}`);
if (!snapshot.subtitle.includes(String(fixture.bookmarks.length)))
  problems.push(`subtitle="${snapshot.subtitle}"`);
if (snapshot.nav.length < 5) problems.push(`nav items=${snapshot.nav.length}`);
if (snapshot.navIconCount < 5) problems.push(`nav icons=${snapshot.navIconCount}`);
if (snapshot.navIconMin < 16) problems.push(`nav icon too small=${snapshot.navIconMin}px`);
if (snapshot.sidebarWidth !== 256) problems.push(`sidebar width=${snapshot.sidebarWidth}`);
if (!snapshot.navGroupLabels.includes("书签")) problems.push(`group labels=${snapshot.navGroupLabels}`);
if (!snapshot.navGroupLabels.includes("VSCode")) problems.push(`group labels=${snapshot.navGroupLabels}`);
if (snapshot.activeMarker !== "relative") problems.push("active nav marker missing");
if (snapshot.maxIndent <= snapshot.minIndent) problems.push(`no tree indentation (${snapshot.minIndent}..${snapshot.maxIndent})`);
if (!/^(rgb|oklch)/.test(snapshot.bodyBg ?? "") || snapshot.bodyBg === "rgb(42, 43, 43)")
  problems.push(`bodyBg=${snapshot.bodyBg}`);
if (snapshot.rowRadius !== "10px") problems.push(`rowRadius=${snapshot.rowRadius}`);
if (!treeToggle.skipped) {
  if (treeToggle.rowsAfter <= treeToggle.rowsBefore)
    problems.push(`expand did not add rows (${treeToggle.rowsBefore} -> ${treeToggle.rowsAfter})`);
  if (treeToggle.rowsCollapsed !== treeToggle.rowsBefore)
    problems.push(`collapse did not restore rows (${treeToggle.rowsBefore} -> ${treeToggle.rowsCollapsed})`);
}
if (search.count === 0) problems.push("search returned nothing");
if (search.marked === 0) problems.push("search produced no highlights");
if (!openCall.call) problems.push("click did not invoke open_bookmark");
else if (openCall.call.args?.url !== openCall.expected)
  problems.push(`open url ${openCall.call.args?.url} != statusbar ${openCall.expected}`);
if (shiftEnter?.mode !== "default") problems.push(`Shift+Enter mode=${shiftEnter?.mode}`);
if (!dupView.ok) problems.push(`duplicate view: ${dupView.reason}`);
else {
  if (dupView.rows === 0) problems.push("duplicate view empty");
  if (!dupView.pills.every((p) => p.startsWith("×"))) problems.push(`dup pills=${JSON.stringify(dupView.pills)}`);
  if (!dupView.label.includes("重复")) problems.push(`dup label=${dupView.label}`);
}

if (nowPanel.rows !== 3) problems.push(`tab rows=${nowPanel.rows}`);
if (!nowPanel.count.includes("3 个")) problems.push(`tab count label="${nowPanel.count}"`);
if (nowPanel.activeBadges !== 1) problems.push(`active badges=${nowPanel.activeBadges}`);
if (!nowPanel.titles.includes("第二个页面")) problems.push(`titles=${JSON.stringify(nowPanel.titles)}`);
if (!nowPanel.disabledWithoutUrl) problems.push("bookmark button not disabled for tab without URL");
if (nowPanel.folderOptions < 1) problems.push("no folder options for bookmark target");
if (nowPanel.addCall?.url !== "https://example.org/second")
  problems.push(`bookmarked ${nowPanel.addCall?.url} instead of the picked tab`);

if (!vscodeView.ok) problems.push(`vscode view: ${vscodeView.reason}`);
else {
  if (vscodeView.rows !== 4) problems.push(`vscode rows=${vscodeView.rows}`);
  if (!vscodeView.branchTags.some((t) => t.includes("main"))) problems.push(`branch tags=${JSON.stringify(vscodeView.branchTags)}`);
  if (!vscodeView.branchTags.some((t) => t.includes("●3"))) problems.push(`dirty marker missing in ${JSON.stringify(vscodeView.branchTags)}`);
  if (vscodeView.terminalCall?.mode !== "terminal") problems.push(`terminal action=${JSON.stringify(vscodeView.terminalCall)}`);
  if (vscodeView.remoteRows !== 1) problems.push(`remote sub-view rows=${vscodeView.remoteRows}`);
  if (vscodeView.workspaceRows !== 1) problems.push(`workspace sub-view rows=${vscodeView.workspaceRows}`);
  if (vscodeView.remoteTags !== 1) problems.push(`remote tags=${vscodeView.remoteTags}`);
  if (vscodeView.missingTags !== 1) problems.push(`missing tags=${vscodeView.missingTags}`);
  if (!vscodeView.segmentedHidden) problems.push("browser switch still visible in vscode view");
  if (!vscodeView.tabsPanelHidden) problems.push("browser tab panel still visible in vscode view");
  if (!vscodeView.times.some((t) => t.includes("小时前"))) problems.push(`times=${JSON.stringify(vscodeView.times)}`);
  if (vscodeView.openCall?.uri !== "file:///d%3A/work/demo-project")
    problems.push(`vscode open uri=${vscodeView.openCall?.uri}`);
}

if (!smartInput.jira.present) problems.push("jira key did not produce an action card");
if (smartInput.jira.title.includes("PROJ-1672") === false) problems.push(`jira title=${smartInput.jira.title}`);
if (!smartInput.jira.sub.endsWith("/browse/PROJ-1672")) problems.push(`jira url=${smartInput.jira.sub}`);
if (!smartInput.jira.opened.endsWith("/browse/PROJ-1672")) problems.push(`jira Enter opened=${smartInput.jira.opened}`);
if (!smartInput.path.actions.some((a) => a.includes("资源管理器"))) problems.push(`path actions=${JSON.stringify(smartInput.path.actions)}`);
if (smartInput.pathCall?.mode !== "vscode") problems.push(`path vscode call=${JSON.stringify(smartInput.pathCall)}`);
if (!smartInput.ssh.title.includes("demo")) problems.push(`ssh title=${smartInput.ssh.title}`);
if (smartInput.ssh.sub !== "dev@203.0.113.146") problems.push(`ssh sub=${smartInput.ssh.sub}`);
if (smartInput.sshCall?.mode !== "terminal") problems.push(`ssh call=${JSON.stringify(smartInput.sshCall)}`);
if (smartInput.hideCalls === 0) problems.push("auto-hide did not ask the window to hide");
if (!smartInput.searchStillWorks) problems.push("plain text still shows an action card");

if (themeSwitch.afterDark.mode !== "dark") problems.push(`dark mode not applied (${themeSwitch.afterDark.mode})`);
if (themeSwitch.afterDark.bg === themeSwitch.before.bg) problems.push("dark mode did not change background");
if (themeSwitch.afterGray.palette !== "warm-gray") problems.push(`palette=${themeSwitch.afterGray.palette}`);

if (!expandKey.expanded || expandKey.expanded <= expandKey.before)
  problems.push(`Ctrl+E did not expand (${expandKey.before} -> ${expandKey.expanded})`);
if (!expandKey.collapsed || expandKey.collapsed >= expandKey.expanded)
  problems.push(`Ctrl+E did not collapse (${expandKey.expanded} -> ${expandKey.collapsed})`);

if (!notesView.ok) problems.push(`notes view: ${notesView.reason}`);
else {
  if (!notesView.groupLabel.includes("便签")) problems.push(`notes group=${JSON.stringify(notesView.groupLabel)}`);
  if (!notesView.sidebarCount.includes("3")) problems.push(`notes sidebar count=${notesView.sidebarCount}`);
  if (notesView.rows !== 3) problems.push(`notes rows=${notesView.rows}`);
  if (!notesView.pinnedFirst) problems.push("pinned note is not first");
  if (notesView.firstText !== "置顶的便签：发布前跑 ui_check") problems.push(`first note=${notesView.firstText}`);
  if (!notesView.whenShown) problems.push(`notes times=${JSON.stringify(notesView.orderTexts)}`);
  if (!notesView.tabsPanelHidden) problems.push("browser tab panel still visible in notes view");
  if (!notesView.meta.includes("置顶在前")) problems.push(`notes meta=${notesView.meta}`);
  if (!notesView.subtitle.includes("3 条便签")) problems.push(`notes subtitle=${notesView.subtitle}`);
  if (!notesView.copyCalled) problems.push("note copy did not call notes_copy");
  if (notesView.filteredRows !== 1) problems.push(`notes search filtered=${notesView.filteredRows}`);
  if (notesView.addCalls !== 1) problems.push(`Ctrl+S add calls=${notesView.addCalls}`);
  if (!notesView.inputCleared) problems.push("search box not cleared after note saved");
  if (notesView.bookmarkRowsBack === 0) problems.push("bookmark view empty after returning from notes");
}

console.log(
  JSON.stringify(
    { snapshot, treeToggle, expandKey, nowPanel, themeSwitch, dupView, vscodeView, smartInput, notesView, search, openCall, shiftEnter, problems },
    null,
    2,
  ),
);
console.log(problems.length ? "UI_CHECK_FAILED: " + problems.join("; ") : "UI_CHECK_OK");
process.exit(problems.length ? 1 : 0);
