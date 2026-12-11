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
    if (cmd === "create_bookmark") return Promise.resolve({
      ok: true, message: '已添加到「收藏夹栏」', verified: true, backup: "C:/tmp/backup.json",
    });
    if (cmd === "create_folder" || cmd === "update_bookmark" || cmd === "delete_bookmark" ||
        cmd === "move_bookmark" || cmd === "rename_folder" || cmd === "delete_folder") {
      return Promise.resolve({ ok: true, message: "ok", verified: true, backup: "" });
    }
    if (cmd === "export_bookmarks") return Promise.resolve("C:/tmp/export.html");
    if (cmd === "vscode_recent") {
      const snap = {
      installed: true,
      source: "C:/Users/x/AppData/Roaming/Code",
      entries: [
        { uri: "file:///d%3A/LH/WorkSpace/T81", name: "T81", path: "D:/LH/WorkSpace/T81",
          kind: "folder", remoteHost: "", lastUsedMs: Date.now() - 3_600_000, exists: true,
          gitBranch: "main", gitDirty: 0 },
        { uri: "vscode-remote://ssh-remote%2B10.0.0.5/home/x/ws", name: "ws",
          path: "10.0.0.5:/home/x/ws", kind: "remote:ssh-remote", remoteHost: "10.0.0.5",
          lastUsedMs: Date.now() - 86_400_000, exists: true },
        { uri: "file:///d%3A/gone", name: "gone", path: "D:/gone",
          kind: "folder", remoteHost: "", lastUsedMs: 0, exists: false },
        { uri: "file:///d%3A/LH/ws/team.code-workspace", name: "team",
          path: "D:/LH/ws/team.code-workspace", kind: "workspace", remoteHost: "",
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
        { uri: "file:///d%3A/LH/WorkSpace/T81", gitDirty: 3 },
      ],
    });
    if (cmd === "vscode_open") return Promise.resolve(null);
    if (cmd === "ssh_hosts") return Promise.resolve([
      { alias: "luhui", hostname: "192.170.41.146", user: "luhui" },
      { alias: "board", hostname: "192.170.41.126", user: "" },
    ]);
    if (cmd === "ssh_open" || cmd === "open_path") return Promise.resolve(null);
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
// Bookmark editor: new / edit / move / delete wiring must reach the backend.
const alive = await Promise.race([
  evaluate('document.querySelectorAll(".nav-item").length'),
  new Promise((r) => setTimeout(() => r("timeout"), 4000)),
]);
const crud = await Promise.race([
  evaluate(`(async () => { try {
  const wait = (ms) => new Promise(r => setTimeout(r, ms));
  const back = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部书签'));
  back?.click();
  await wait(200);
  const input = document.querySelector('.search input');
  input.value = '';
  input.dispatchEvent(new Event('input', { bubbles: true }));
  await wait(200);

  const calls = (cmd) => (window.__CALLS__ || []).filter(c => c.cmd === cmd);
  const result = {};

  // New bookmark via header button.
  const newBtn = [...document.querySelectorAll('.linkbtn')].find(b => b.textContent.includes('新建书签'));
  newBtn?.click();
  await wait(150);
  result.dialogOpened = !!document.querySelector('.modal__card');
  const fields = [...document.querySelectorAll('.modal__card input.field__input')];
  if (fields[0]) { fields[0].value = 'UI 新建书签'; fields[0].dispatchEvent(new Event('input', { bubbles: true })); }
  if (fields[1]) { fields[1].value = 'https://ui.example/new'; fields[1].dispatchEvent(new Event('input', { bubbles: true })); }
  await wait(100);
  const addBtn = [...document.querySelectorAll('.modal__actions .btn')].find(b => b.textContent.trim() === '添加');
  addBtn?.click();
  await wait(300);
  result.create = calls('create_bookmark')[0]?.args ?? null;

  // Edit the first bookmark row.
  const row = document.querySelector('.row');
  const editBtn = row?.querySelector('.iconbtn[title="编辑标题或网址"]');
  editBtn?.click();
  await wait(150);
  result.editDialog = !!document.querySelector('.modal__card');
  const editFields = [...document.querySelectorAll('.modal__card input.field__input')];
  if (editFields[1]) { editFields[1].value = 'https://ui.example/edited'; editFields[1].dispatchEvent(new Event('input', { bubbles: true })); }
  await wait(80);
  const saveBtn = [...document.querySelectorAll('.modal__actions .btn')].find(b => b.textContent.trim() === '保存');
  saveBtn?.click();
  await wait(300);
  result.update = calls('update_bookmark')[0]?.args ?? null;

  // Delete a bookmark.
  const delBtn = document.querySelector('.row .iconbtn[title="删除书签"]');
  delBtn?.click();
  await wait(150);
  result.deleteDialog = !!document.querySelector('.modal__card');
  const confirmBtn = [...document.querySelectorAll('.modal__actions .btn')].find(b => b.textContent.trim() === '删除');
  confirmBtn?.click();
  await wait(300);
  result.remove = calls('delete_bookmark')[0]?.args ?? null;

  // Folder dialog: create a sub-folder from the folder row action.
  const folderRow = document.querySelector('.frow');
  const folderAction = folderRow?.querySelector('.iconbtn[title="在此新建子文件夹"]');
  folderAction?.click();
  await wait(150);
  result.folderDialog = !!document.querySelector('.modal__card');
  const folderField = document.querySelector('.modal__card input.field__input');
  if (folderField) { folderField.value = 'UI 子文件夹'; folderField.dispatchEvent(new Event('input', { bubbles: true })); }
  await wait(80);
  const createFolderBtn = [...document.querySelectorAll('.modal__actions .btn')].find(b => b.textContent.trim() === '创建');
  createFolderBtn?.click();
  await wait(300);
  result.createFolder = calls('create_folder')[0]?.args ?? null;

  return result;
} catch (e) { return { error: String(e && e.stack || e) }; } })()`, true),
  new Promise((r) => setTimeout(() => r({ error: "crud block timed out" }), 15000)),
]);

if (crud?.error) problems.push(`crud block threw: ${crud.error}`);
if (alive === "timeout") problems.push("page session dead before crud block");
if (!crud.dialogOpened) problems.push("new-bookmark dialog did not open");
if (crud.create?.url !== "https://ui.example/new") problems.push(`create url=${crud.create?.url}`);
if (crud.create?.title !== "UI 新建书签") problems.push(`create title=${crud.create?.title}`);
if (!crud.editDialog) problems.push("edit-bookmark dialog did not open");
if (crud.update?.url !== "https://ui.example/edited") problems.push(`update url=${crud.update?.url}`);
if (!crud.deleteDialog) problems.push("delete-bookmark dialog did not open");
if (!crud.remove?.id) problems.push("delete did not send a bookmark id");
if (!crud.folderDialog) problems.push("new-subfolder dialog did not open");
if (crud.createFolder?.name !== "UI 子文件夹") problems.push(`create_folder name=${crud.createFolder?.name}`);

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

// All open tabs must be listed in their own sidebar section, and the picked
// one must be the one saved as a bookmark.
const nowPanel = await evaluate(`(async () => {
  const nav = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('打开的页面'));
  if (!nav) return { missingNav: true, rows: 0, titles: [], activeBadges: 0, count: '', disabledWithoutUrl: false, addCall: null, folderOptions: 0 };
  nav.click();
  for (let i = 0; i < 20; i++) {
    if (document.querySelectorAll('.tabcard').length) break;
    await new Promise(r => setTimeout(r, 100));
  }
  await new Promise(r => setTimeout(r, 200));
  const rows = [...document.querySelectorAll('.tabcard')];
  const count = document.querySelector('.tabs__count')?.textContent?.trim() ?? '';
  // Pick the second tab, then bookmark it.
  rows[1]?.click();
  await new Promise(r => setTimeout(r, 150));
  const save = [...document.querySelectorAll('.btn')].find(b => b.textContent.includes('收藏到 Edge'));
  rows[2]?.click();
  const disabled = await new Promise(r => setTimeout(() => r(save?.disabled ?? false), 120));
  rows[1]?.click();
  await new Promise(r => setTimeout(r, 120));
  save?.click();
  await new Promise(r => setTimeout(r, 250));
  const calls = (window.__CALLS__ || []).filter(c => c.cmd === 'create_bookmark' && c.args && String(c.args.url).includes('example.'));
  const result = {
    count,
    rows: rows.length,
    titles: rows.map(r => r.querySelector('.tabcard__title')?.textContent?.trim() ?? ''),
    activeBadges: rows.filter(r => r.querySelector('.tabcard__active')).length,
    disabledWithoutUrl: disabled,
    addCall: calls[0]?.args ?? null,
    folderOptions: document.querySelectorAll('.now__folder option').length,
  };
  // Leave the section so later checks start from the bookmark tree.
  const back = [...document.querySelectorAll('.nav-item')].find(n => n.textContent.includes('全部书签'));
  back?.click();
  await new Promise(r => setTimeout(r, 200));
  return result;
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
    tabsPanelHidden: !document.querySelector('.tabs'),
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

  await type('T81-1672');
  const jira = {
    present: !!card(),
    title: card()?.querySelector('.act__title')?.textContent?.trim() ?? '',
    sub: card()?.querySelector('.act__sub')?.textContent?.trim() ?? '',
  };
  window.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
  await new Promise(r => setTimeout(r, 300));
  jira.opened = calls('open_bookmark').at(-1)?.args?.url ?? '';

  await type('D:/LH/WorkSpace/T81');
  const path = {
    title: card()?.querySelector('.act__title')?.textContent?.trim() ?? '',
    actions: [...document.querySelectorAll('.act__primary, .act__alt')].map(b => b.textContent.trim()),
  };
  [...document.querySelectorAll('.act__alt')].find(b => b.textContent.includes('VS Code'))?.click();
  await new Promise(r => setTimeout(r, 300));
  const pathCall = calls('open_path').at(-1)?.args ?? null;

  await type('luhui');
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

if (nowPanel.missingNav) problems.push("tabs section not found in sidebar");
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
  if (vscodeView.openCall?.uri !== "file:///d%3A/LH/WorkSpace/T81")
    problems.push(`vscode open uri=${vscodeView.openCall?.uri}`);
}

if (!smartInput.jira.present) problems.push("jira key did not produce an action card");
if (smartInput.jira.title.includes("T81-1672") === false) problems.push(`jira title=${smartInput.jira.title}`);
if (!smartInput.jira.sub.endsWith("/browse/T81-1672")) problems.push(`jira url=${smartInput.jira.sub}`);
if (!smartInput.jira.opened.endsWith("/browse/T81-1672")) problems.push(`jira Enter opened=${smartInput.jira.opened}`);
if (!smartInput.path.actions.some((a) => a.includes("资源管理器"))) problems.push(`path actions=${JSON.stringify(smartInput.path.actions)}`);
if (smartInput.pathCall?.mode !== "vscode") problems.push(`path vscode call=${JSON.stringify(smartInput.pathCall)}`);
if (!smartInput.ssh.title.includes("luhui")) problems.push(`ssh title=${smartInput.ssh.title}`);
if (smartInput.ssh.sub !== "luhui@192.170.41.146") problems.push(`ssh sub=${smartInput.ssh.sub}`);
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



console.log(
  JSON.stringify(
    { snapshot, treeToggle, expandKey, nowPanel, themeSwitch, dupView, vscodeView, smartInput, search, openCall, shiftEnter, crud, problems },
    null,
    2,
  ),
);
console.log(problems.length ? "UI_CHECK_FAILED: " + problems.join("; ") : "UI_CHECK_OK");
process.exit(problems.length ? 1 : 0);
