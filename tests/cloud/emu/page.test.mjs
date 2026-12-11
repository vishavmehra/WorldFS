// The public page in headless Chrome on localhost. No sign-in, no Java and no network: the page is built in rehearsal
// mode with a stand-in for the Firebase SDK (tests/cloud/emu/stand_in_sdk), which reads the documents this test serves.
// What is rehearsed is the page's own logic: live while the mirror's data is under 60 s old, the recorded run
// (the files that ship with the page) when it is older, missing or refused, the camera in both, and nothing but
// this machine's loopback being contacted. The real SDK against the real rules is rehearsed by emulator.test.mjs
// (needs Java 21).
//
// Run with `make cloud-page-test` (Chrome is needed; set WFS_CHROME if it is not at the usual Windows path).
// Set WFS_SHOT_DIR to a folder to also save screenshots (the landing page, the live view, the recorded view).
import { strict as assert } from 'node:assert';
import { cpSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { after, before, test } from 'node:test';
import { buildWeb } from '../../../host/cloud/build_web.mjs';
import { makeServer } from '../../../host/cloud/serve_local.mjs';
import { bridgeState } from '../_helpers.mjs';
import { launchChrome, waitFor } from './browser.mjs';
import { freePort } from './harness.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const ROOT = resolve(HERE, '..', '..', '..');
const FRAME = readFileSync(join(ROOT, 'host', 'cloud', 'web', 'recorded', 'frame.jpg'));       // a real JPEG
const SHOTS = process.env.WFS_SHOT_DIR;
let chrome, site, tab, base, docs;
const seen = { console: [], hosts: new Set(), failed: [], http: [] };

const liveState = (over = {}, ageMs = 0) => ({
  ...bridgeState({ source: { kind: 'qnx', label: 'live: QNX 8.0 in QEMU', system: 'QNX worldfs 8.0.0 x86pc' },
                   status_text: ['WorldFS 0.1.0   mode: act   stop: clear'], arm: 'idle at home', ...over }),
  mirror: { v: 1, at_ms: Date.now() - ageMs, heartbeat_s: 10 },
});

before(async () => {
  const out = mkdtempSync(join(tmpdir(), 'wfs-page-'));
  buildWeb({ outDir: out, emulator: { firestore: '127.0.0.1:1', sdkBase: './stand-in-sdk/' } });
  mkdirSync(join(out, 'stand-in-sdk'));
  cpSync(join(HERE, 'stand_in_sdk'), join(out, 'stand-in-sdk'), { recursive: true });
  docs = new Map();                                                       // path -> object, or 'denied'
  const files = makeServer({ dir: out }).listeners('request')[0];
  site = createServer((req, res) => {
    const m = /^\/__docs\/(.+)$/.exec(req.url.split('?')[0]);
    if (!m) return files(req, res);
    const d = docs.get(m[1]);
    if (d === 'denied') { res.writeHead(403); return res.end('no'); }
    if (d === undefined) { res.writeHead(404); return res.end('no'); }
    res.writeHead(200, { 'content-type': 'application/json' });
    res.end(JSON.stringify(d));
  });
  const port = await freePort();
  await new Promise((r) => site.listen(port, '127.0.0.1', r));
  base = `http://127.0.0.1:${port}`;
  chrome = await launchChrome();
  tab = await chrome.tab();
  tab.on((e) => {
    if (e.method === 'Runtime.consoleAPICalled') seen.console.push(`${e.params.type}: ${e.params.args.map((a) => a.value ?? a.description ?? '').join(' ')}`.slice(0, 300));
    if (e.method === 'Runtime.exceptionThrown') seen.console.push(`EXCEPTION: ${e.params.exceptionDetails.exception?.description ?? e.params.exceptionDetails.text}`.slice(0, 300));
    if (e.method === 'Log.entryAdded') seen.console.push(`${e.params.entry.level}/${e.params.entry.source}: ${e.params.entry.text}`.slice(0, 300));
    if (e.method === 'Network.requestWillBeSent') { try { seen.hosts.add(new URL(e.params.request.url).origin); } catch { /* data: or blob: */ } }
    if (e.method === 'Network.loadingFailed' && !e.params.canceled) seen.failed.push(`${e.params.errorText} ${e.params.blockedReason ?? ''}`);
    if (e.method === 'Network.responseReceived' && e.params.response.status >= 400) seen.http.push(`${e.params.response.status} ${e.params.response.url}`);
  });
  for (const m of ['Runtime.enable', 'Log.enable', 'Network.enable', 'Page.enable']) await tab.send(m);
}, { timeout: 120000 });

after(async () => { tab?.close(); await chrome?.close(); site?.close(); });

const $ = (expr) => tab.eval(expr);
const src = () => $(`JSON.stringify({ kind: document.getElementById('source').dataset.kind, label: document.getElementById('source-label').textContent })`).then(JSON.parse);
const shot = async (name, width, height, full = false) => {
  if (!SHOTS) return;
  await tab.send('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: 1, mobile: false });
  await new Promise((r) => setTimeout(r, 600));
  const clip = full ? await tab.send('Page.getLayoutMetrics').then((m) => ({ x: 0, y: 0, width, height: Math.ceil(m.cssContentSize.height), scale: 1 })) : undefined;
  const r = await tab.send('Page.captureScreenshot', { format: 'png', captureBeyondViewport: full, ...(clip && { clip }) });
  mkdirSync(SHOTS, { recursive: true });
  writeFileSync(join(SHOTS, name), Buffer.from(r.data, 'base64'));
};

test('fresh data from the mirror shows as live, with the camera, and follows a change', async () => {
  docs.set('worlds/warehouse/state/latest', liveState());
  docs.set('worlds/warehouse/frame/latest', { b64: FRAME.toString('base64'), bytes: FRAME.length, at_ms: Date.now() });
  await tab.send('Page.navigate', { url: `${base}/live.html` });
  await waitFor(async () => (await src()).kind === 'live', 20000, 'the live source chip');
  assert.equal((await src()).label, 'live: QNX 8.0 in QEMU');
  assert.equal(await $(`document.body.classList.contains('recorded')`), false);
  assert.equal(await $(`document.querySelectorAll('#tree li').length > 0`), true, 'the /world tree is drawn');
  assert.match(await $(`document.getElementById('guest-lines').textContent`), /mode: act/, 'the guest\'s own status text');
  await waitFor(() => $(`(() => { const i = document.getElementById('cam'); return !i.hidden && i.naturalWidth > 0; })()`), 20000, 'the camera image from the frame doc');
  await shot('cloud_live_1920.png', 1920, 1080);
  docs.set('worlds/warehouse/state/latest', liveState({ mode: 'plan', arm: 'moving' }));
  await waitFor(() => $(`document.getElementById('mode').textContent === 'plan' || /plan/.test(document.getElementById('mode').textContent)`), 20000, 'a change without a reload');
});

test('data older than 60 seconds is not shown as live: the page shows the last recorded run, labelled, with its camera', async () => {
  docs.set('worlds/warehouse/state/latest', liveState({}, 61000));
  await waitFor(async () => (await src()).kind === 'recorded', 20000, 'the recorded chip');
  const s = await src();
  assert.match(s.label, /^Recorded \d{4}-\d{2}-\d{2}, (QEMU on a laptop|QNX on a laptop|a \/world directory on a laptop)$/);
  assert.equal(await $(`document.body.classList.contains('recorded')`), true);
  assert.match(await $(`document.title`), /recorded, not live/);
  await waitFor(() => $(`(() => { const i = document.getElementById('cam'); return !i.hidden && i.naturalWidth > 0; })()`), 20000, 'the recorded camera image');
  await shot('cloud_recorded_1920.png', 1920, 1080);
  await shot('cloud_recorded_1280.png', 1280, 720);
});

test('a data point just under 60 seconds old is still live; the boundary is the page\'s, not the mirror\'s', async () => {
  docs.set('worlds/warehouse/state/latest', liveState({}, 50000));
  await waitFor(async () => (await src()).kind === 'live', 20000, 'live again at 50 s');
});

test('no document, a refused read and a missing database all fall back to the recorded run', async () => {
  docs.delete('worlds/warehouse/state/latest');
  await waitFor(async () => (await src()).kind === 'recorded', 20000, 'recorded when the document is gone');
  docs.set('worlds/warehouse/state/latest', liveState());
  await waitFor(async () => (await src()).kind === 'live', 20000, 'live again');
  docs.set('worlds/warehouse/state/latest', 'denied');
  await waitFor(async () => (await src()).kind === 'recorded', 20000, 'recorded when the read is refused');
});

test('the landing page: one h1, the film slot, the live view framed from the same site, the recorded run inside it when nothing is live', async () => {
  docs.clear();
  await tab.send('Page.navigate', { url: `${base}/` });
  await waitFor(() => $(`!!document.querySelector('iframe') && !!document.querySelector('iframe').contentDocument.getElementById('source-label')`), 20000, 'the framed live view');
  assert.equal(await $(`document.querySelectorAll('h1').length`), 1);
  assert.match(await $(`document.querySelector('.film').textContent`), /Film coming soon/);
  assert.equal(await $(`new URL(document.querySelector('iframe').src).pathname`), '/live.html');
  await waitFor(() => $(`document.querySelector('iframe').contentDocument.getElementById('source').dataset.kind === 'recorded'`), 20000, 'the recorded run inside the frame');
  assert.equal(await $(`document.querySelectorAll('script').length`), 0, 'the landing page runs no script of its own');
  await shot('cloud_site_1440.png', 1440, 900, true);
  await shot('cloud_site_390.png', 390, 844, true);
});

test('the page only reads: it talks to its own origin, never writes, and logs no errors', async () => {
  const strangers = [...seen.hosts].filter((o) => o !== base);
  assert.deepEqual(strangers, [], `unexpected hosts: ${strangers}`);
  const bad = seen.console.filter((l) => !/Failed to load resource/.test(l) && (/^(error|EXCEPTION)/.test(l) || /^error\//.test(l) || /Content Security Policy|Refused to|violates/i.test(l)));
  assert.deepEqual(bad, [], bad.join(' | '));
  assert.deepEqual(seen.failed, [], 'nothing blocked or failed to load');
  // the only 4xx are the stand-in's own "no such document" answers and the browser asking for a favicon
  assert.deepEqual(seen.http.filter((h) => !/favicon\.ico$|\/__docs\/|\/api\/frame\.jpg/.test(h)), []);
});
