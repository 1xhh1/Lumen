// Verifies the running app through the WebView2 remote debugging port.
// Usage: node scripts/smoke_dom.mjs [port]

const port = process.argv[2] ?? "9222";
const deadline = Date.now() + 30_000;

async function findPage() {
  while (Date.now() < deadline) {
    try {
      const res = await fetch(`http://127.0.0.1:${port}/json/list`);
      const targets = await res.json();
      // Other WebView2 apps on this machine may answer on shared ports, so only
      // accept our own document.
      const page = targets.find(
        (t) =>
          t.type === "page" &&
          t.webSocketDebuggerUrl &&
          /tauri\.localhost|MangoBook|mangobook/i.test(`${t.url} ${t.title}`),
      );
      if (page) return page;
    } catch {
      // The port opens a moment after the window appears.
    }
    await new Promise((r) => setTimeout(r, 500));
  }
  throw new Error("no page target on debugging port");
}

function evaluate(ws, id, expression) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error(`timeout on ${id}`)), 10_000);
    const onMessage = (event) => {
      const msg = JSON.parse(event.data);
      if (msg.id !== id) return;
      clearTimeout(timer);
      ws.removeEventListener("message", onMessage);
      if (msg.error) reject(new Error(JSON.stringify(msg.error)));
      else resolve(msg.result);
    };
    ws.addEventListener("message", onMessage);
    ws.send(JSON.stringify({ id, method: "Runtime.evaluate", params: { expression, returnByValue: true, awaitPromise: true } }));
  });
}

const page = await findPage();
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((resolve, reject) => {
  ws.addEventListener("open", resolve, { once: true });
  ws.addEventListener("error", reject, { once: true });
});

const script = `(() => {
  const css = (sel, prop) => {
    const el = document.querySelector(sel);
    return el ? getComputedStyle(el)[prop] : null;
  };
  return JSON.stringify({
    title: document.title,
    rows: document.querySelectorAll('.row').length,
    selectedRows: document.querySelectorAll('.row.is-selected').length,
    navLabels: [...document.querySelectorAll('.navitem')].map(n => n.textContent.trim().replace(/\\s+/g, ' ')),
    firstTitles: [...document.querySelectorAll('.row__title')].slice(0, 3).map(n => n.textContent.trim()),
    firstPaths: [...document.querySelectorAll('.row__path')].slice(0, 3).map(n => n.textContent.trim()),
    meta: document.querySelector('.workspace__meta')?.textContent.trim().replace(/\\s+/g, ' '),
    bodyBg: css('body', 'backgroundColor'),
    sidebarBg: css('.sidebar', 'backgroundColor'),
    rowRadius: css('.row', 'borderRadius'),
    inputFont: css('.search input', 'fontSize'),
    hasEmptyState: !!document.querySelector('.empty'),
    emptyText: document.querySelector('.empty__title')?.textContent ?? null,
    toast: document.querySelector('.toast')?.textContent ?? null,
  });
})()`;

const result = await evaluate(ws, 1, script);
const data = JSON.parse(result.result.value);
console.log(JSON.stringify(data, null, 2));
ws.close();

const problems = [];
if (data.rows === 0) problems.push("no bookmark rows rendered");
if (data.selectedRows !== 1) problems.push(`expected 1 selected row, got ${data.selectedRows}`);
if (data.hasEmptyState) problems.push("empty state shown: " + data.emptyText);
if (!/oklch|rgb/.test(String(data.sidebarBg))) problems.push("sidebar background not styled");
console.log(problems.length ? "PROBLEMS: " + problems.join("; ") : "DOM_CHECK_OK");
