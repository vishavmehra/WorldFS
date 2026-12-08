// The hosted page, in headless Chrome on localhost, against the LOCAL Firestore and Auth emulators.
// FLAKY-NETWORK: the pinned Firebase JS SDK loads from www.gstatic.com and the sign-in popup helper from
// apis.google.com, so a cold run on a slow connection can time out with no code fault. Passed 5/5 warm.
// Run with `make cloud-page-test` (needs Java 21 for the Firestore emulator via WFS_EMU_JAVA, firebase-tools for
// the Auth emulator, Chrome, and network access to the two hosts above).
// Nothing here talks to the real project: the page is built with --emulator-* so its config names 127.0.0.1.
//   signed out -> sign in (emulator popup) -> not a viewer yet -> owner adds the uid -> reload -> the live
//   world shows -> sign out -> nothing shows
import { strict as assert } from 'node:assert';
import { readFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { mkdtempSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { after, before, test } from 'node:test';
import { createRedactor } from '../../../host/cloud/redact.mjs';
import { createMirror, TUNABLES } from '../../../host/cloud/mirror.mjs';
import { buildWeb } from '../../../host/cloud/build_web.mjs';
import { makeServer } from '../../../host/cloud/serve_local.mjs';
import { runViewers } from '../../../host/cloud/viewers.mjs';
import { bridgeState } from '../_helpers.mjs';
import { launchChrome, waitFor } from './browser.mjs';
import { freePort, startAuthEmulator, startEmulator } from './harness.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const FRAME = readFileSync(join(ROOT, 'host', 'dashboard', 'fake', 'frame_00.jpg'));       // a real JPEG, the dashboard's own placeholder
let fs, auth, chrome, site, bridge, mirror, tab, env, pageUrl;
const seen = { console: [], hosts: new Set(), failed: [], http: [], reqs: [] };

before(async () => {
  // The Auth emulator can take minutes to start on a slow network. WFS_EMU_SERVICES=<json file with {fs, auth}> reuses ones already running.
  const shared = process.env.WFS_EMU_SERVICES ? JSON.parse(readFileSync(process.env.WFS_EMU_SERVICES, 'utf8')) : null;
  [fs, auth] = shared ? [{ host: shared.fs, stop: async () => {} }, { url: shared.auth, stop: async () => {} }] : await Promise.all([startEmulator(), startAuthEmulator()]);
  env = { FIRESTORE_EMULATOR_HOST: fs.host };
  bridge = { state: bridgeState({ arm: 'idle at home', last_event: '09:59:00 ok   mv a -> b' }) };
  bridge.server = createServer((req, res) => {
    if (req.url === '/api/state') { res.writeHead(200, { 'content-type': 'application/json' }); res.end(JSON.stringify(bridge.state)); }
    else if (req.url === '/api/frame.jpg') { res.writeHead(200, { 'content-type': 'image/jpeg' }); res.end(FRAME); }
    else { res.writeHead(404); res.end('no\n'); }
  });
  await new Promise((r) => bridge.server.listen(0, '127.0.0.1', r));
  const clock = { t: Date.now() };
  const redactor = createRedactor(env, () => {});
  mirror = createMirror({ env, config: { ...TUNABLES, port: bridge.server.address().port }, now: () => clock.t, log: redactor.log, redactor, identity: { host: 'x', user: 'x' } });
  mirror.advance = async () => { clock.t += 1000; return mirror.tick(); };
  await mirror.advance();                                                  // state and frame are in the emulator

  const out = mkdtempSync(join(tmpdir(), 'wfs-page-'));
  buildWeb({ outDir: out, emulator: { firestore: fs.host, auth: auth.url } });
  site = makeServer({ dir: out, connect: [`http://${fs.host}`, auth.url] });
  const port = await freePort();
  await new Promise((r) => site.listen(port, '127.0.0.1', r));
  pageUrl = `http://127.0.0.1:${port}/`;
  chrome = await launchChrome();
  tab = await chrome.tab();
  tab.on((e) => {
    if (e.method === 'Runtime.consoleAPICalled') seen.console.push(`${e.params.type}: ${e.params.args.map((a) => a.value ?? a.description ?? '').join(' ')}`.slice(0, 300));
    if (e.method === 'Runtime.exceptionThrown') seen.console.push(`EXCEPTION: ${e.params.exceptionDetails.exception?.description ?? e.params.exceptionDetails.text}`.slice(0, 300));
    if (e.method === 'Log.entryAdded') seen.console.push(`${e.params.entry.level}/${e.params.entry.source}: ${e.params.entry.text}`.slice(0, 300));
    if (e.method === 'Network.requestWillBeSent') { seen.reqs.push(e.params.request.url.slice(0, 100)); try { seen.hosts.add(new URL(e.params.request.url).origin); } catch { /* data: or blob: */ } }
    if (e.method === 'Network.loadingFailed' && !e.params.canceled) seen.failed.push(`${e.params.errorText} ${e.params.blockedReason ?? ''}`);
    if (e.method === 'Network.responseReceived' && e.params.response.status >= 400) seen.http.push(`${e.params.response.status} ${e.params.response.url}`);
  });
  for (const m of ['Runtime.enable', 'Log.enable', 'Network.enable', 'Page.enable']) await tab.send(m);
}, { timeout: 600000 });

after(async () => {
  tab?.close(); await chrome?.close(); site?.close(); bridge?.server.close();
  await Promise.all([fs?.stop(), auth?.stop()]);
});

const bar = () => tab.eval(`(document.getElementById('wfs-cloud') || {}).innerText || ''`);
const uidShown = () => tab.eval(`(document.querySelector('#wfs-cloud code') || {}).textContent || ''`);
const click = (label) => tab.eval(`(() => { const b = [...document.querySelectorAll('#wfs-cloud button')].find((x) => x.textContent === ${JSON.stringify(label)} && !x.hidden); if (!b) return false; b.click(); return true; })()`, true);

test('signed out: the page shows nothing from the world and offers sign-in', async () => {
  await tab.send('Page.navigate', { url: pageUrl });
  await waitFor(async () => /Sign in/.test(await bar()), 60000, 'the sign-in bar');
  assert.match(await bar(), /Sign in to see the live world/);
  assert.equal(await tab.eval(`document.getElementById('conn').hidden`), false, 'app.js shows "no connection"');
  assert.equal(await tab.eval(`document.querySelectorAll('#tree li').length`), 0);
});

test('signed in but not a viewer: refused, the uid is shown for the owner to add', async () => {
  await waitFor(() => click('Sign in with Google'), 20000, 'the sign-in button');
  const popup = await chrome.tabWhere((u) => u.includes('/emulator/auth/handler'), 30000);
  await waitFor(() => popup.eval(`!!document.querySelector('.js-new-account')`), 15000, 'the emulator account page');
  await popup.eval(`document.querySelector('.js-new-account').click()`, true);
  await waitFor(() => popup.eval(`!!document.getElementById('autogen-button')`), 10000, 'the add-account form');
  await popup.eval(`document.getElementById('autogen-button').click()`, true);
  await waitFor(() => popup.eval(`!document.querySelector('#sign-in').disabled`), 10000, 'a valid account');
  await popup.eval(`document.querySelector('#sign-in').click()`, true).catch(() => {});      // the popup closes itself, so this may not answer
  popup.close();
  // The sign-in popup talks to the page through a helper the SDK loads from apis.google.com, so a slow network shows up here.
  await waitFor(async () => /not a viewer yet/.test(await bar()), 180000, 'the not-a-viewer message').catch(async (e) => {
    throw new Error(`${e.message}. Bar: ${JSON.stringify(await bar())}. Failed loads: ${JSON.stringify(seen.failed)}. Last requests: ${JSON.stringify(seen.reqs.slice(-8))}`);
  });
  const uid = await uidShown();
  assert.ok(uid.length >= 8, `uid shown: ${uid}`);
  assert.equal(await tab.eval(`document.getElementById('conn').hidden`), false, 'still no world data');
  assert.equal(await tab.eval(`document.querySelectorAll('#tree li').length`), 0);
  env.uid = uid;
});

test('after the owner adds the uid and the page reloads, the live world shows, camera included', async () => {
  const lines = [];
  assert.equal(await runViewers(['add', env.uid], { env, out: (l) => lines.push(l) }), 0, lines.join('\n'));
  await tab.send('Page.reload');
  await waitFor(async () => /Signed in\. uid:/.test(await bar()), 60000, 'signed-in bar after reload');
  await waitFor(() => tab.eval(`document.getElementById('mode').textContent === 'mode: act'`), 30000, 'the mode from the cloud');
  assert.equal(await tab.eval(`document.getElementById('conn').hidden`), true);
  assert.equal(await tab.eval(`document.querySelectorAll('#tree li').length > 0`), true, 'the /world tree is drawn');
  assert.match(await tab.eval(`document.getElementById('last').textContent`), /09:59:00 ok/);
  await waitFor(() => tab.eval(`(() => { const i = document.getElementById('cam'); return !i.hidden && i.naturalWidth > 0; })()`), 30000, 'the camera image from the frame doc');
  // a change in the world reaches the page without a reload
  bridge.state = bridgeState({ mode: 'plan', arm: 'moving' });
  await mirror.advance();
  await waitFor(() => tab.eval(`document.getElementById('mode').textContent === 'mode: plan'`), 20000, 'a live update');
});

test('the page never writes, only talks to loopback and the pinned SDK host, and logs no errors', async () => {
  // apis.google.com is the Firebase Auth SDK's own popup helper script (the CSP allows it, as it does on the real site)
  const allowed = new Set([new URL(pageUrl).origin, `http://${fs.host}`, auth.url, 'https://www.gstatic.com', 'https://apis.google.com']);
  const strangers = [...seen.hosts].filter((o) => !allowed.has(o));
  assert.deepEqual(strangers, [], `unexpected hosts: ${strangers}`);
  // A bare "Failed to load resource" log line is only the favicon (checked next); anything else is a real error.
  const bad = seen.console.filter((l) => !/Failed to load resource/.test(l) && (/^(error|EXCEPTION)/.test(l) || /^error\//.test(l) || /Content Security Policy|Refused to|violates/i.test(l)));
  assert.deepEqual(bad, [], bad.join('\n'));
  assert.deepEqual(seen.failed, [], 'nothing blocked or failed to load');
  assert.deepEqual(seen.http.filter((h) => !/favicon\.ico$/.test(h)), [], 'the only 4xx is the browser asking for a favicon');
});

test('signing out clears the world from the page', async () => {
  await waitFor(() => click('Sign out'), 10000, 'the sign-out button');
  await waitFor(async () => /Sign in to see the live world/.test(await bar()), 20000, 'the signed-out bar');
  await waitFor(() => tab.eval(`document.getElementById('conn').hidden === false`), 20000, 'app.js dropping to no connection');
  assert.equal(await tab.eval(`document.querySelectorAll('#tree li').length`), 0);
});
