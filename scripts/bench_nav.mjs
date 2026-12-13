// Measures sidebar click latency: click -> paint, per nav item, plus the cost
// of the pieces that run inside the handler.
// Usage: node scripts/bench_nav.mjs <fixture.json>

import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { existsSync, mkdtempSync } from "node:fs";
import { createServer as createNetServer } from "node:net";
import { spawn } from "node:child_process";
import { tmpdir } from "node:os";
import { join, extname, resolve } from "node:path";

const DIST = resolve(import.meta.dirname, "..", "dist");
const FIXTURE = process.argv[2];
const EDGE = [
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "C:/Program Files/Microsoft/Edge/Application/msedge.exe",
].find((p) => existsSync(p));

const fixture = JSON.parse(await readFile(FIXTURE, "utf8"));
const vscode = {
  installed: true,
  source: "stub",
  entries: Array.from({ length: 102 }, (_, i) => ({
    uri: `file:///d%3A/proj/p${i}`,
    name: `project-${i}`,
    path: `D:\\proj\\p${i}`,
    kind: i % 13 === 0 ? "remote:ssh-remote" : i % 17 === 0 ? "workspace" : "folder",
    remoteHost: i % 13 === 0 ? "203.0.113.5" : "",
    lastUsedMs: Date.now() - i * 60_000,
    exists: true,
  })),
};

const MIME = { ".html": "text/html; charset=utf-8", ".js": "text/javascript", ".css": "text/css", ".png": "image/png", ".ico": "image/x-icon" };
const freePort = () =>
  new Promise((res) => {
    const s = createNetServer();
    s.listen(0, "127.0.0.1", () => {
      const { port } = s.address();
      s.close(() => res(port));
    });
  });

const webPort = await freePort();
const cdpPort = await freePort();
const server = createServer(async (req, res) => {
  const p = resolve(DIST, "." + (req.url.split("?")[0] === "/" ? "/index.html" : req.url.split("?")[0]));
  try {
    const body = await readFile(p);
    res.writeHead(200, { "content-type": MIME[extname(p)] ?? "application/octet-stream" });
    res.end(body);
  } catch {
    res.writeHead(404).end();
  }
});
await new Promise((r) => server.listen(webPort, "127.0.0.1", r));

const edge = spawn(
  EDGE,
  ["--headless=new", ...(process.env.BENCH_GPU ? [] : ["--disable-gpu"]), "--no-first-run",
   `--user-data-dir=${mkdtempSync(join(tmpdir(), "lumen-bench-"))}`,
   `--remote-debugging-port=${cdpPort}`, "--window-size=1060,720", "about:blank"],
  { stdio: "ignore" },
);

const page = await (async () => {
  const deadline = Date.now() + 30_000;
  while (Date.now() < deadline) {
    try {
      const list = await (await fetch(`http://127.0.0.1:${cdpPort}/json/list`)).json();
      const found = list.find((t) => t.type === "page" && t.webSocketDebuggerUrl);
      if (found) return found;
    } catch {}
    await new Promise((r) => setTimeout(r, 300));
  }
  throw new Error("no page target");
})();

const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((res, rej) => {
  ws.addEventListener("open", res, { once: true });
  ws.addEventListener("error", rej, { once: true });
});
let id = 1;
const pending = new Map();
ws.addEventListener("message", (e) => {
  const m = JSON.parse(e.data);
  if (m.id && pending.has(m.id)) {
    const { resolve: done, reject } = pending.get(m.id);
    pending.delete(m.id);
    m.error ? reject(new Error(JSON.stringify(m.error))) : done(m.result);
  }
});
const send = (method, params = {}) => {
  const myId = id++;
  ws.send(JSON.stringify({ id: myId, method, params }));
  return new Promise((done, reject) => pending.set(myId, { resolve: done, reject }));
};
const evaluate = async (expression, awaitPromise = false) => {
  const r = await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise });
  if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? "exception");
  return r.result.value;
};

await send("Page.enable");
await send("Runtime.enable");
await send("Page.addScriptToEvaluateOnNewDocument", {
  source: `
window.__TAURI_INTERNALS__ = {
  metadata: { currentWindow: { label: "main" }, currentWebview: { label: "main" } },
  transformCallback: (cb) => cb,
  convertFileSrc: (p) => p,
  invoke: (cmd, args) => {
    window.__CALLS__ = window.__CALLS__ || [];
    window.__CALLS__.push({ cmd, args, at: performance.now() });
    if (cmd === "scan_bookmarks") return Promise.resolve(${JSON.stringify(fixture)});
    if (cmd === "vscode_recent") return Promise.resolve(${JSON.stringify(vscode)});
    if (cmd === "edge_running") return Promise.resolve(true);
    if (cmd === "edge_tabs") return Promise.resolve({ ok: true, reason: "", tabs: [], profileLabel: "" });
    return Promise.resolve(null);
  },
};`,
});
await send("Page.navigate", { url: `http://127.0.0.1:${webPort}/` });

// wait for first render
for (let i = 0; i < 60; i++) {
  if (await evaluate('document.querySelectorAll(".nav-item").length > 0')) break;
  await new Promise((r) => setTimeout(r, 250));
}
await new Promise((r) => setTimeout(r, 1200));

const result = await evaluate(`(async () => {
  const frame = () => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
  // Baseline: the harness itself waits two frames, so measure that first.
  const base = [];
  for (let i = 0; i < 6; i++) {
    const t = performance.now();
    await frame();
    base.push(performance.now() - t);
  }
  const med = (xs) => xs.slice().sort((a, b) => a - b)[Math.floor(xs.length / 2)];
  const baseline = +med(base).toFixed(1);
  const items = [...document.querySelectorAll('.nav-item')];
  const rowsNow = () => document.querySelectorAll('.row, .frow, .vrow').length;
  const out = [];

  for (const item of items) {
    const label = item.textContent.replace(/\\s+/g, ' ').trim();
    const samples = [];
    const handlerCosts = [];
    for (let round = 0; round < 5; round++) {
      await frame();
      const before = rowsNow();
      const t0 = performance.now();
      item.click();
      const tHandler = performance.now() - t0;      // synchronous handler cost
      await frame();                                 // wait for paint
      const tPaint = performance.now() - t0;
      handlerCosts.push(tHandler);
      samples.push({ paint: tPaint, rows: rowsNow(), before });
    }
    out.push({
      label,
      paintMedian: +(med(samples.map(s => s.paint)) - baseline).toFixed(1),
      paintMax: +(Math.max(...samples.map(s => s.paint)) - baseline).toFixed(1),
      handlerMedian: +med(handlerCosts).toFixed(1),
      rows: samples[samples.length - 1].rows,
    });
  }

  // Cost of the polling refresh landing while the user clicks.
  const all = items[0];
  await frame();
  const t0 = performance.now();
  all.click();
  const handler = performance.now() - t0;
  await frame();
  return { baseline, items: out, clickHandler: +handler.toFixed(1), totalNav: items.length };
})()`, true);

ws.close();
edge.kill();
server.close();

const slow = result.items.filter((i) => i.paintMedian > 50);
console.log(JSON.stringify(result, null, 1));
console.log(`baseline(wait2frames)=${result.baseline}ms  gpu=${process.env.BENCH_GPU ? "on" : "off"}`);
console.log(slow.length ? `SLOW: ${slow.map((s) => `${s.label}=${s.paintMedian}ms`).join(", ")}` : "ALL_FAST");
