// Unit checks for the smart-input classifier (runs under Node, no browser).
const store = new Map();
globalThis.localStorage = {
  getItem: (k) => (store.has(k) ? store.get(k) : null),
  setItem: (k, v) => store.set(k, String(v)),
  removeItem: (k) => store.delete(k),
};

const { detect, jiraBase, setJiraBase } = await import(
  "file:///D:/LH/WorkSpace/02_Information/inter/mangomark/src/lib/detect.ts"
);

const calls = [];
const ctx = {
  sshHosts: [
    { alias: "luhui", hostname: "192.170.41.146", user: "luhui" },
    { alias: "board", hostname: "192.170.41.126", user: "" },
  ],
  openUrl: async (url, mode) => calls.push({ kind: "url", url, mode }),
  browserMode: "edge",
};

const checks = [];
const check = (name, pass) => checks.push([name, pass]);

check("jira key", detect("T81-1672", ctx)?.kind === "jira");
check("jira key lower", detect("s5-423", ctx)?.subtitle.endsWith("S5-423"));
check("jira url uses base", (() => {
  setJiraBase("http://jira.local/browse/");
  return detect("ABC-7", ctx)?.subtitle === "http://jira.local/browse/ABC-7";
})());
check("jira base normalises slash", jiraBase().endsWith("/"));

check("https url", detect("https://example.com/x", ctx)?.kind === "url");
check("bare host", detect("doc.rust-lang.org/book", ctx)?.subtitle === "https://doc.rust-lang.org/book");
check("intranet ip -> http", detect("192.170.41.200:8004/pages/x", ctx)?.subtitle === "http://192.170.41.200:8004/pages/x");

check("windows path", detect("D:\\LH\\WorkSpace\\T81", ctx)?.kind === "path");
check("forward path", detect("D:/LH/WorkSpace", ctx)?.kind === "path");
check("quoted path", detect('"D:/LH/WorkSpace"', ctx)?.kind === "path");
check("path has 3 actions", detect("D:/LH/WorkSpace", ctx)?.actions.length === 3);

check("ssh alias", detect("luhui", ctx)?.kind === "ssh");
check("ssh by hostname", detect("192.170.41.126", ctx)?.kind === "ssh");
check("ssh prefix", detect("ssh luhui", ctx)?.title.includes("luhui"));

check("plain word is not detected", detect("jira", ctx) === null);
check("spaces are search", detect("rust book", ctx) === null);
check("too short", detect("ab", ctx) === null);

// Primary action plumbing: Jira should call openUrl with the browser mode.
const jira = detect("T81-1672", ctx);
await jira.actions[0].run();
check("jira primary opens url", calls.at(-1)?.url.endsWith("/browse/T81-1672"));
check("jira respects browser mode", calls.at(-1)?.mode === "edge");

let ok = true;
for (const [name, pass] of checks) {
  console.log(`${pass ? "PASS" : "FAIL"}  ${name}`);
  ok &&= pass;
}
console.log(ok ? "DETECT_OK" : "DETECT_FAILED");
process.exit(ok ? 0 : 1);
