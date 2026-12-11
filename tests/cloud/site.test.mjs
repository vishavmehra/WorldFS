// The public page as a viewer meets it: what it says, where it links, what it ships as its recorded run, and how that
// recording is made. No network and no browser (the browser rehearsal is tests/cloud/emu/page.test.mjs).
import test from 'node:test';
import assert from 'node:assert/strict';
import { createServer } from 'node:http';
import { existsSync, mkdtempSync, readFileSync, readdirSync, statSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildRecording, capture, whereWords } from '../../host/cloud/capture_recorded.mjs';
import { buildWeb } from '../../host/cloud/build_web.mjs';
import { makeScrubber, localIdentity } from '../../host/cloud/mirror.mjs';
import { bridgeState, JPEG } from './_helpers.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const WEB = join(ROOT, 'host', 'cloud', 'web');
const REPO = 'https://github.com/vishavmehra/WorldFS';
const html = readFileSync(join(WEB, 'index.html'), 'utf8');
const css = readFileSync(join(WEB, 'site.css'), 'utf8');
// What nothing a viewer can read may say. Case-insensitive; the files themselves are checked, not only the text on the screen.
const FORBIDDEN = /demo|fake|mock|dummy|placeholder|lorem|test data/i;

test('the landing page says what the coordinator asked for: the north-star line, one sentence on what it is, and a film slot', () => {
  assert.equal([...html.matchAll(/<h1[ >]/g)].length, 1);
  assert.match(html, /<h1 id="title">Every program that works with files now works with the physical world\.<\/h1>/);
  assert.match(html, /WorldFS makes a physical space appear as a directory tree on QNX 8\.0\./);
  assert.match(html, /<p>Film coming soon<\/p>/);
  assert.match(html, /<h2 id="uses-h">How it uses QNX<\/h2>/);
  assert.match(html, /<iframe src="live\.html" title="[^"]+"/);
  // honest scope is on the page: what is simulated, where timing was measured, that nothing is certified
  for (const must of [/simulated/i, /QEMU on a laptop/, /not hardware timings/, /not certified|certified for safety/]) assert.match(html, must);
});

test('no word a viewer must not meet, in the page, its stylesheet, the page glue or the recorded run', () => {
  const files = [join(WEB, 'index.html'), join(WEB, 'site.css'), join(WEB, 'cloud.js'), join(WEB, 'recorded', 'state.json')];
  for (const f of files) {
    const hit = FORBIDDEN.exec(readFileSync(f, 'utf8'));
    assert.equal(hit, null, `${f}: "${hit?.[0]}"`);
  }
});

test('the build output and the headers say none of those words either (the dashboard code has its own tests)', () => {
  const dir = mkdtempSync(join(tmpdir(), 'wfs-site-'));
  const env = join(dir, 'web.env');
  const lines = [['EXPO_PUBLIC_FIREBASE_API_KEY', 'k1'], ['EXPO_PUBLIC_FIREBASE_AUTH_DOMAIN', 'd'], ['EXPO_PUBLIC_FIREBASE_PROJECT_ID', 'omnicult-app'],
                 ['EXPO_PUBLIC_FIREBASE_APP_ID', 'a'], ['EXPO_PUBLIC_FIREBASE_MESSAGING_SENDER_ID', '1']].map((p) => p.join('=')).join('\n');
  writeFileSync(env, lines);
  const out = buildWeb({ outDir: join(dir, 'out'), envFile: env });
  const walk = (d) => readdirSync(d).flatMap((n) => (statSync(join(d, n)).isDirectory() ? walk(join(d, n)) : [join(d, n)]));
  for (const f of walk(out)) {
    if (/\.(woff2|jpg)$/.test(f)) continue;
    // app.js and common.js hold the developer-only mode's code names (a flag and a file name that stay until they are renamed);
    // no string a viewer reads comes from them on the hosted page, and the dashboard tests pin the visible strings.
    if (/(app|common)\.js$/.test(f) || /style\.css$/.test(f) || /live\.html$/.test(f)) continue;
    const hit = FORBIDDEN.exec(readFileSync(f, 'utf8'));
    assert.equal(hit, null, `${f}: "${hit?.[0]}"`);
  }
  assert.equal(FORBIDDEN.exec(readFileSync(join(ROOT, 'cloud', 'firebase.json'), 'utf8')), null);
});

test('every link goes to the project repository or a page of this site; files named in the repository exist; no script, no inline style or handler', () => {
  const hrefs = [...html.matchAll(/\b(?:href|src)="([^"]+)"/g)].map((m) => m[1]);
  assert.ok(hrefs.length >= 15);
  for (const h of hrefs) {
    if (h.startsWith(REPO)) {
      assert.ok(h === REPO || /^https:\/\/github\.com\/vishavmehra\/WorldFS\/(blob|tree)\/main\/[A-Za-z0-9_./-]+$/.test(h), h);
      const rel = h.replace(`${REPO}/`, '').replace(/^(blob|tree)\/main\//, '');
      if (h !== REPO && !rel.startsWith('diagrams')) assert.ok(existsSync(join(ROOT, rel)), `${h} names a file that is not in the repository`);
    } else assert.ok(['site.css', 'live.html', '#live-h'].includes(h), `unexpected link ${h}`);
  }
  assert.ok(!/<script|\son[a-z]+=|\sstyle=|<link[^>]+href="https?:|@import|url\(\s*["']?https?:/i.test(html + css), 'nothing a strict CSP would block, nothing external');
  assert.match(html, /<html lang="en">/);
  assert.match(html, /<meta name="viewport"/);
  for (const m of html.matchAll(/<img\b[^>]*>/g)) assert.match(m[0], /\salt="/);
});

test('the recorded run is a recording of a real /world, in the shape the page expects, and carries nothing from this machine', () => {
  const rec = JSON.parse(readFileSync(join(WEB, 'recorded', 'state.json'), 'utf8'));
  assert.ok(!('offline' in rec));
  assert.equal(rec.source.kind, 'recorded');
  assert.match(rec.source.label, /^Recorded \d{4}-\d{2}-\d{2}, (QEMU on a laptop|QNX on a laptop|a \/world directory on a laptop)$/);
  assert.deepEqual(Object.keys(rec.source).sort(), ['kind', 'label', 'system']);
  assert.equal(rec.connected, true);
  assert.equal(typeof rec.recorded_at, 'string');
  const frame = readFileSync(join(WEB, 'recorded', 'frame.jpg'));
  assert.ok(frame[0] === 0xff && frame[1] === 0xd8 && frame[2] === 0xff && frame.length < 600 * 1024, 'a JPEG under the mirror\'s frame cap');
  const text = JSON.stringify(rec);
  const { host, user } = localIdentity();
  for (const n of [host, user].filter((x) => x && x.length >= 3)) assert.ok(!new RegExp(`(?<![A-Za-z0-9])${n.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}(?![A-Za-z0-9])`, 'i').test(text), 'this machine\'s names are not in the recording');
  assert.ok(!/[A-Za-z]:\\|\/mnt\/|\/home\/|\/Users\//.test(text), 'no local path');
});

// ---- the capture tool ------------------------------------------------------------------------------------------------
const scrub = makeScrubber({ host: 'STUBHOST-9', user: 'stubuser9' });
const qnxState = (over = {}) => bridgeState({
  source: { kind: 'qnx', label: 'live: QNX 8.0 in QEMU', detail: 'read through wfs-export', system: 'QNX worldfs 8.0.0 x86pc', peer: '127.0.0.1:18766', problem: null },
  status_text: ['WorldFS 0.1.0   mode: act   stop: clear'], ...over });

test('capture: a real QNX state becomes a dated recording; the values are the bridge\'s own', () => {
  const rec = buildRecording(qnxState({ arm: 'idle at home on STUBHOST-9' }), new Date(2026, 11, 11, 9, 0), scrub);
  assert.equal(rec.source.label, 'Recorded 2026-12-11, QEMU on a laptop');
  assert.deepEqual(Object.keys(rec.source), ['kind', 'label', 'system']);
  assert.equal(rec.source.system, 'QNX worldfs 8.0.0 x86pc');
  assert.equal(rec.arm, 'idle at home on <redacted>', 'the same scrubber as the live mirror');
  assert.equal(rec.mode, 'act'); assert.equal(rec.scene_objects, 3); assert.deepEqual(rec.tree, qnxState().tree);
  assert.equal(rec.frameOk, true);
  assert.deepEqual(rec.frame, { available: true, age_s: null, source: 'simulated' });
  assert.equal(rec.recorded_at, new Date(2026, 11, 11, 9, 0).toISOString());
  assert.equal(whereWords({ kind: 'qnx', label: 'QNX guest' }), 'QNX on a laptop');
  assert.equal(whereWords({ kind: 'directory', label: 'x' }), 'a /world directory on a laptop');
});

test('capture refuses what is not a real run: a recorded sequence, nothing connected, no /world, and a camera that is not the simulated one', () => {
  assert.throws(() => buildRecording(qnxState({ offline: true }), new Date(), scrub), /recorded sequence/);
  assert.throws(() => buildRecording(qnxState({ source: { kind: 'recorded', label: 'x' } }), new Date(), scrub), /recorded sequence/);
  assert.throws(() => buildRecording(qnxState({ connected: false }), new Date(), scrub), /not connected/);
  assert.throws(() => buildRecording(qnxState({ source: { kind: 'none', label: 'QNX side not connected' } }), new Date(), scrub), /nothing to record/);
  const real = buildRecording(qnxState({ frame: { available: true, age_s: 0.1, source: 'camera' } }), new Date(), scrub);
  assert.equal(real.frameOk, false, 'a real camera frame is never saved');
  assert.equal(real.frame.available, false);
});

test('capture writes state.json and frame.jpg from a bridge, and removes a stale frame when the camera is not simulated', async () => {
  const jpeg = JPEG(500, 3);
  let state = qnxState();
  const bridge = createServer((req, res) => {
    if (req.url === '/api/state') { res.writeHead(200, { 'content-type': 'application/json' }); res.end(JSON.stringify(state)); }
    else if (req.url === '/api/frame.jpg') { res.writeHead(200, { 'content-type': 'image/jpeg' }); res.end(jpeg); }
    else { res.writeHead(404); res.end(); }
  });
  await new Promise((r) => bridge.listen(0, '127.0.0.1', r));
  const out = mkdtempSync(join(tmpdir(), 'wfs-rec-'));
  const say = [];
  try {
    const rec = await capture({ port: bridge.address().port, out, now: new Date(2026, 11, 11), log: (l) => say.push(l) });
    assert.match(say.join(''), /Recorded 2026-12-11, QEMU on a laptop/);
    assert.deepEqual(JSON.parse(readFileSync(join(out, 'state.json'), 'utf8')), JSON.parse(JSON.stringify(rec)));
    assert.ok(readFileSync(join(out, 'frame.jpg')).equals(jpeg));
    state = qnxState({ frame: { available: true, age_s: 0, source: 'camera' } });
    await capture({ port: bridge.address().port, out, log: () => {} });
    assert.ok(!existsSync(join(out, 'frame.jpg')), 'the earlier frame is removed');
    assert.equal(JSON.parse(readFileSync(join(out, 'state.json'), 'utf8')).frame.available, false);
    state = qnxState({ connected: false });
    await assert.rejects(capture({ port: bridge.address().port, out, log: () => {} }), /not connected/);
  } finally { bridge.close(); }
});
