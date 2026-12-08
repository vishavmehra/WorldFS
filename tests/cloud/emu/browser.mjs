// Headless Chrome over the DevTools protocol, with Node built-ins only (global WebSocket and fetch).
// Used by the emulator page rehearsal. Set WFS_CHROME if Chrome is not at the usual Windows path.
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { freePort } from './harness.mjs';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
export const waitFor = async (fn, ms = 15000, what = 'condition') => {
  const end = Date.now() + ms;
  for (;;) {
    let v; try { v = await fn(); } catch { v = null; }
    if (v) return v;
    if (Date.now() > end) throw new Error(`timed out waiting for ${what}`);
    await sleep(150);
  }
};

class Tab {
  constructor(ws) { this.ws = ws; this.id = 0; this.pending = new Map(); this.handlers = []; }
  static async open(wsUrl) {
    const ws = new WebSocket(wsUrl);
    await new Promise((ok, no) => { ws.onopen = ok; ws.onerror = () => no(new Error('cannot attach to the browser tab')); });
    const t = new Tab(ws);
    ws.onmessage = (m) => {
      const e = JSON.parse(m.data);
      if (e.id && t.pending.has(e.id)) { const { ok, no } = t.pending.get(e.id); t.pending.delete(e.id); e.error ? no(new Error(e.error.message)) : ok(e.result); } else if (e.method) t.handlers.forEach((h) => h(e));
    };
    return t;
  }
  send(method, params = {}) { return new Promise((ok, no) => { const id = ++this.id; this.pending.set(id, { ok, no }); this.ws.send(JSON.stringify({ id, method, params })); }); }
  on(h) { this.handlers.push(h); }
  async eval(expression, userGesture = false) {
    const r = await this.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true, userGesture });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text);
    return r.result.value;
  }
  close() { try { this.ws.close(); } catch { /* already closed */ } }
}

export async function launchChrome() {
  const exe = process.env.WFS_CHROME || 'C:/Program Files/Google/Chrome/Application/chrome.exe';
  if (!existsSync(exe)) throw new Error(`Chrome not found at ${exe} (set WFS_CHROME)`);
  const port = await freePort(), profile = mkdtempSync(join(tmpdir(), 'wfs-chrome-'));
  const child = spawn(exe, ['--headless=new', '--disable-gpu', '--no-first-run', '--no-default-browser-check', `--remote-debugging-port=${port}`,
                            `--user-data-dir=${profile}`, 'about:blank'], { stdio: 'ignore' });
  const list = async () => (await (await fetch(`http://127.0.0.1:${port}/json`)).json());
  await waitFor(async () => (await list()).some((t) => t.type === 'page'), 20000, 'Chrome to start');
  return {
    tab: async () => Tab.open((await list()).find((t) => t.type === 'page').webSocketDebuggerUrl),
    tabWhere: async (pred, ms = 15000) => Tab.open((await waitFor(async () => (await list()).find((t) => t.type === 'page' && pred(t.url)), ms, 'a browser window')).webSocketDebuggerUrl),
    close: async () => { child.kill(); await sleep(500); try { rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 300 }); } catch { /* Chrome still releasing the folder */ } },
  };
}
