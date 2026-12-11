import test from 'node:test';
import assert from 'node:assert/strict';
import { TUNABLES, createLimiter, makeScrubber, sanitizeState, stableKey } from '../../host/cloud/mirror.mjs';
import { STUB_ENV_SECRET, STUB_SA, STUB_TOKEN, JPEG, bridgeState, newMirror, res, tickAt } from './_helpers.mjs';

const stateDoc = (call) => JSON.parse(call.body).fields;
const eventIds = (m) => m.w.commits().flatMap((c) => JSON.parse(c.body).writes.map((x) => x.update.name.split('/').pop()));

test('first tick writes the state doc, to the worldfs database only', async () => {
  const m = newMirror();
  await m.mirror.tick();
  assert.equal(m.w.patches().length, 1);
  assert.equal(m.w.patches()[0].url, 'https://firestore.googleapis.com/v1/projects/omnicult-app/databases/worldfs/documents/worlds/warehouse/state/latest');
  const f = stateDoc(m.w.patches()[0]);
  assert.equal(f.mode.stringValue, 'act');
  assert.equal(f.mirror.mapValue.fields.v.integerValue, '1');
  assert.equal(m.w.patches()[0].headers.authorization, `Bearer ${STUB_TOKEN}`);
});

test('change detection: no write while only clock and ages move; write on a real change and on the heartbeat', async () => {
  const m = newMirror();
  await m.mirror.tick();
  m.w.state = bridgeState({ clock: '10:00:01', scene_age_s: 0.9, frame: { available: true, age_s: 0.7, source: 'simulated' } });
  await tickAt(m);
  await tickAt(m);
  assert.equal(m.w.patches().length, 1, 'volatile fields alone must not cause a write');
  m.w.state = bridgeState({ arm: 'moving shelf/gear -> orders/1042' });
  await tickAt(m);
  assert.equal(m.w.patches().length, 2);
  await tickAt(m, (TUNABLES.HEARTBEAT_S + 1) * 1000);
  assert.equal(m.w.patches().length, 3, 'an unchanged state is rewritten at the heartbeat');
});

test('stableKey ignores exactly the volatile fields', () => {
  const a = bridgeState(), b = bridgeState({ clock: 'x', scene_age_s: 9, frame: { available: true, age_s: 5, source: 'simulated' } });
  assert.equal(stableKey(a), stableKey(b));
  assert.notEqual(stableKey(a), stableKey(bridgeState({ stale: true })));
});

test('rate limiter: two writes per sliding second', () => {
  const l = createLimiter(2);
  assert.equal(l.room(0), 2);
  l.take(0); l.take(10);
  assert.equal(l.room(500), 0);
  assert.equal(l.room(1005), 1, 'the first write has left the window');
  assert.equal(l.room(1011), 2);
});

test('rate limit in use: a burst of queued events drains at the budget, never over two writes per tick', async () => {
  const m = newMirror();
  await m.mirror.tick();                                       // baseline + first state write
  m.w.firestore = () => res(503, { error: { message: 'busy' } });
  m.w.state = bridgeState({ event: '10:00:01 e1' });
  await tickAt(m);                                             // fails, backs off 2 s, e1 queued
  for (const n of [2, 3, 4, 5]) { m.w.state = bridgeState({ event: `10:00:0${n} e${n}` }); await tickAt(m, 400); }
  m.w.firestore = () => res(200, {});
  const perTick = [], start = m.w.cloud().length;
  let seen = start;
  await tickAt(m, 600);                                        // back-off over
  for (let i = 0; i < 6; i += 1) {
    const mark = m.w.cloud().length;
    if (i) await tickAt(m, 1000);
    let n = 0;
    for (const c of m.w.cloud().slice(mark)) n += c.url.endsWith(':commit') ? JSON.parse(c.body).writes.length : 1;
    perTick.push(n); seen = m.w.cloud().length;
  }
  assert.ok(perTick.every((n) => n <= 2), `writes per tick: ${perTick}`);
  const ok = m.w.commits().flatMap((c) => JSON.parse(c.body).writes.map((x) => x.update.fields.line.stringValue));
  assert.deepEqual(ok, ['10:00:01 e1', '10:00:02 e2', '10:00:03 e3', '10:00:04 e4', '10:00:05 e5'], 'nothing lost, in order');
});

test('limiter bounds a single tick to the write budget', async () => {
  const m = newMirror({ config: { MAX_WRITES_PER_S: 2 } });
  await m.mirror.tick();
  m.w.frame = JPEG(); m.clock.advance(5000);
  m.w.state = bridgeState({ event: '10:00:09 x', arm: 'moving' });
  m.mirror.state.queue.push(...[1, 2, 3, 4].map((i) => ({ src: 'event', line: `q${i}`, at_ms: 0 })));
  const before = m.w.cloud().length;
  await m.mirror.tick();
  let n = 0;
  for (const c of m.w.cloud().slice(before)) n += c.url.endsWith(':commit') ? JSON.parse(c.body).writes.length : 1;
  assert.ok(n <= 2, `a tick wrote ${n} docs/objects`);
});

test('size cap: a state doc over MAX_DOC_BYTES is not written, and the mirror says so once', async () => {
  const m = newMirror({ config: { MAX_DOC_BYTES: 1500 } });
  m.w.state = bridgeState({ tree: Array.from({ length: 60 }, (_, i) => ({ path: `p${i}`, name: `n${i}`, depth: 0, kind: 'object', mass: '1 g', state: 'visible' })) });
  await m.mirror.tick(); await tickAt(m);
  assert.equal(m.w.patches().length, 0);
  assert.equal(m.logs.filter((l) => /over the 1500 B cap/.test(l)).length, 1);
  m.w.state = bridgeState();
  await tickAt(m);
  assert.equal(m.w.patches().length, 1, 'a small state is written again');
  assert.equal(TUNABLES.MAX_DOC_BYTES, 900 * 1024);
});

test('backoff: 429 honours Retry-After; 5xx doubles the wait; success resets', async () => {
  const m = newMirror();
  m.w.firestore = () => res(429, { error: { message: 'slow down' } }, { 'retry-after': '3' });
  await m.mirror.tick();
  assert.equal(m.w.patches().length, 1);
  await tickAt(m, 1000); await tickAt(m, 1000);
  assert.equal(m.w.patches().length, 1, 'still waiting');
  m.w.firestore = () => res(503, {});
  await tickAt(m, 1000);                                       // 3 s after the 429
  assert.equal(m.w.patches().length, 2);
  assert.equal(m.mirror.state.backoffUntil - m.clock.now(), 4000, 'second failure waits 4 s');
  m.w.firestore = () => res(200, {});
  await tickAt(m, 4000);
  assert.equal(m.w.patches().length, 3);
  assert.equal(m.mirror.state.failures, 0);
  assert.ok(m.logs.some((l) => /state write: HTTP 429/.test(l) && /waiting 3 s/.test(l)));
});

test('a 403 stops the mirror with a clear message and nothing more is sent', async () => {
  const m = newMirror();
  m.w.firestore = () => res(403, { error: { message: 'Missing or insufficient permissions.', status: 'PERMISSION_DENIED' } });
  await m.mirror.tick();
  assert.ok(m.mirror.stopped());
  const sent = m.w.calls.length;
  await tickAt(m); await tickAt(m);
  assert.equal(m.w.calls.length, sent);
  const line = m.logs.find((l) => /mirror stopped/.test(l));
  assert.match(line, /HTTP 403/); assert.match(line, /Nothing more will be written/);
});

test('a 401 refreshes the token once, then stops', async () => {
  const m = newMirror();
  m.w.firestore = () => res(401, { error: { message: 'bad token' } });
  await m.mirror.tick();
  assert.equal(m.mirror.stopped(), null);
  await tickAt(m);
  assert.equal(m.w.tokenCalls, 2, 'the cached token was dropped after the first 401');
  assert.ok(m.mirror.stopped());
  assert.match(m.logs.at(-1), /rejected twice/);
});

test('a missing key file stops at once with a clear message', async () => {
  const m = newMirror({ env: {} });
  m.tokenSource.get = async () => { throw Object.assign(new Error('WFS_CLOUD_SA_FILE is not set: it must hold the path of the service account key file'), { fatal: true, status: 0 }); };
  await m.mirror.tick();
  assert.ok(m.mirror.stopped());
  assert.match(m.logs.at(-1), /WFS_CLOUD_SA_FILE is not set/);
});

test('events: first look is a baseline; then one doc per new line, ids rise and stay unique', async () => {
  const m = newMirror();
  await m.mirror.tick();
  assert.equal(m.w.commits().length, 0, 'the line already showing at start is not an event');
  m.w.state = bridgeState({ event: '10:00:05 moved shelf/gear -> orders/1042' });
  await tickAt(m, 10);
  m.w.state = bridgeState({ event: '10:00:05 moved shelf/gear -> orders/1042', last_event: '10:00:06 ok   mv shelf/gear -> orders/1042   8.2 s   by tester' });
  await tickAt(m, 10);
  m.w.state = bridgeState({ event: '10:00:09 stop set by lead', last_event: '10:00:06 ok   mv shelf/gear -> orders/1042   8.2 s   by tester' });
  for (let i = 0; i < 4; i += 1) await tickAt(m, 1000);          // the budget is two writes a second, so give it time
  const docs = m.w.commits().flatMap((c) => JSON.parse(c.body).writes.map((x) => x.update));
  assert.equal(docs.length, 3);
  const ids = docs.map((d) => d.name.split('/').pop());
  const seqs = docs.map((d) => Number(d.fields.seq.integerValue));
  assert.ok(ids.every((id) => /^\d{3}$/.test(id)), `ring slots are three digits: ${ids}`);
  assert.equal(new Set(ids).size, 3);
  assert.ok(seqs.every((s, i) => i === 0 || s > seqs[i - 1]), 'seq rises, so a reader can order the ring');
  assert.deepEqual(ids, seqs.map((s) => String(s % 500).padStart(3, '0')));
  assert.deepEqual(docs.map((d) => d.fields.src.stringValue), ['event', 'audit', 'event']);
  assert.ok(docs[0].name.includes('/databases/worldfs/documents/worlds/warehouse/events/'));
});

test('SEC-36: event docs form a ring, so no more than MAX_EVENT_DOCS ever exist', async () => {
  assert.equal(TUNABLES.MAX_EVENT_DOCS, 500);
  const m = newMirror({ config: { MAX_EVENT_DOCS: 4 } });
  await m.mirror.tick();
  for (let n = 1; n <= 12; n += 1) { m.w.state = bridgeState({ event: `10:00:${String(n).padStart(2, '0')} e${n}` }); await tickAt(m, 1000); }
  const writes = m.w.commits().flatMap((c) => JSON.parse(c.body).writes.map((x) => x.update));
  assert.equal(writes.length, 12, 'every event was written');
  const slots = new Set(writes.map((w) => w.name.split('/').pop()));
  assert.ok(slots.size <= 4, `slots used: ${[...slots]}`);
  assert.ok([...slots].every((s) => /^[0-3]$/.test(s)));
  for (const w of writes) assert.equal(w.name.split('/').pop(), String(Number(w.fields.seq.integerValue) % 4));
});

test('event seq keeps rising across a restart', async () => {
  const seqOf = (m) => m.w.commits().flatMap((c) => JSON.parse(c.body).writes.map((x) => Number(x.update.fields.seq.integerValue)));
  const a = newMirror(); await a.mirror.tick();
  a.w.state = bridgeState({ event: '10:00:01 e1' }); await tickAt(a, 10); await tickAt(a, 1000);
  const b = newMirror(); b.clock.advance(60_000);               // a fresh process a minute later
  await b.mirror.tick(); b.w.state = bridgeState({ event: '10:00:09 e2' }); await tickAt(b, 10); await tickAt(b, 1000);
  assert.ok(seqOf(b)[0] > seqOf(a)[0]);
  assert.equal(eventIds(a).length, 1);
});

test('camera frame: written as a base64 doc at the period, only when it changed, JPEG only, size capped', async () => {
  const m = newMirror({ config: { MAX_FRAME_BYTES: 5000 } });
  const jpg = JPEG(40, 1);
  m.w.frame = jpg;
  await m.mirror.tick();
  assert.equal(m.w.framePatches().length, 1);
  const fp = m.w.framePatches()[0];
  assert.equal(fp.url, 'https://firestore.googleapis.com/v1/projects/omnicult-app/databases/worldfs/documents/worlds/warehouse/frame/latest');
  const f = stateDoc(fp);
  assert.ok(Buffer.from(f.b64.stringValue, 'base64').equals(jpg), 'the doc holds the JPEG bytes');
  assert.equal(f.bytes.integerValue, String(jpg.length));
  await tickAt(m, 1000); await tickAt(m, 1000);
  assert.equal(m.w.framePatches().length, 1, 'not before the period');
  await tickAt(m, 3100);
  assert.equal(m.w.framePatches().length, 1, 'same bytes are not written again');
  m.w.frame = JPEG(40, 2); await tickAt(m, 5000);
  assert.equal(m.w.framePatches().length, 2);
  m.w.frame = Buffer.from('<html>not a jpeg</html>'); await tickAt(m, 5000);
  assert.equal(m.w.framePatches().length, 2);
  m.w.frame = JPEG(9000); await tickAt(m, 5000);
  assert.equal(m.w.framePatches().length, 2);
  assert.equal(m.logs.filter((l) => /over the 5000 B cap: not sent/.test(l)).length, 1, 'one log line');
  assert.equal(TUNABLES.MAX_FRAME_BYTES, 600 * 1024);
});

test('SEC-31: a frame is sent only while the same poll says frame.source is "simulated"; anything else fails closed', async () => {
  for (const frame of [{ available: true, age_s: 0.1 }, { available: true, age_s: 0.1, source: 'camera' }, { available: true, age_s: 0.1, source: 'Simulated' },
                       { available: true, age_s: 0.1, source: null }, { available: true, age_s: 0.1, source: ['simulated'] }, null]) {
    const m = newMirror();
    m.w.frame = JPEG(40, 3);
    m.w.state = bridgeState({ frame });
    await m.mirror.tick(); await tickAt(m, 6000); await tickAt(m, 6000);
    assert.equal(m.w.framePatches().length, 0, `no frame leaves for ${JSON.stringify(frame)}`);
    assert.ok(!m.w.calls.some((c) => c.url.endsWith('/api/frame.jpg')), 'the frame is not even fetched');
    assert.equal(m.logs.filter((l) => /camera frame not sent: .*frame\.source is "simulated"/.test(l)).length, 1, 'one log line, not one per poll');
  }
  assert.equal(bridgeState().frame.source, 'simulated');
});

test('SEC-31: a frame waiting to be retried is dropped the moment the source stops being simulated', async () => {
  const m = newMirror();
  m.w.frame = JPEG(40, 4);
  m.w.firestore = () => res(503, { error: { message: 'busy' } });
  await m.mirror.tick();                                        // the state write fails; the frame was fetched and is pending
  assert.ok(m.mirror.state.pendingFrame, 'a simulated frame is waiting for a retry');
  m.w.firestore = () => res(200, {});
  m.w.state = bridgeState({ frame: { available: true, age_s: 0.1, source: 'camera' } });
  await tickAt(m, 5000); await tickAt(m, 5000);
  assert.equal(m.mirror.state.pendingFrame, null);
  assert.equal(m.w.framePatches().length, 0, 'the camera frame never went out');
});

test('a frame whose base64 would not fit one doc is skipped even if the JPEG cap allows it', async () => {
  const m = newMirror({ config: { MAX_FRAME_BYTES: 1_000_000, MAX_DOC_BYTES: 20_000 } });
  m.w.frame = JPEG(30_000);
  await m.mirror.tick();
  assert.equal(m.w.framePatches().length, 0);
  assert.ok(m.logs.some((l) => /too big for one doc/.test(l)));
});

test('emulator rehearsal: FIRESTORE_EMULATOR_HOST sends everything to the loopback emulator, with no key and no token call', async () => {
  const m = newMirror({ env: { FIRESTORE_EMULATOR_HOST: '127.0.0.1:8080', WFS_CLOUD_SA_FILE: undefined } });
  m.w.frame = JPEG();
  await m.mirror.tick();
  const cloud = m.w.cloud();
  assert.ok(cloud.length >= 2);
  for (const c of cloud) {
    assert.ok(c.url.startsWith('http://127.0.0.1:8080/v1/projects/omnicult-app/databases/worldfs/documents'), c.url);
    assert.equal(c.headers.authorization, 'Bearer owner');
  }
  assert.equal(m.w.tokenCalls, 0);
  assert.ok(!m.w.calls.some((c) => c.url.includes('googleapis.com')));
});

test('FIRESTORE_EMULATOR_HOST must be a loopback address', () => {
  for (const host of ['example.com:8080', '10.0.0.5:8080', '127.0.0.1', 'localhost:80/x', 'firestore.googleapis.com:443']) {
    assert.throws(() => newMirror({ env: { FIRESTORE_EMULATOR_HOST: host } }), /loopback/, host);
  }
});

test('dry run sends nothing to the cloud and needs no key', async () => {
  const m = newMirror({ dryRun: true, env: {} });
  m.w.frame = JPEG();
  m.w.state = bridgeState({ event: '10:00:01 x' });
  await m.mirror.tick(); m.w.state = bridgeState({ event: '10:00:02 y' }); await tickAt(m, 1000);
  assert.equal(m.w.cloud().length, 0);
  assert.equal(m.w.tokenCalls, 0);
  assert.ok(m.logs.some((l) => /dry-run: would PATCH worlds\/warehouse\/state\/latest \(\d+ B\)/.test(l)));
  assert.ok(m.logs.some((l) => /dry-run: would PATCH worlds\/warehouse\/frame\/latest \(\d+ B\)/.test(l)));
  assert.ok(m.logs.some((l) => /dry-run: would commit 1 event doc/.test(l)));
});

test('redaction: a stub key in the environment and a stub token in a reply never reach a log line', async () => {
  const m = newMirror({ env: { WFS_STUB_API_KEY: STUB_ENV_SECRET } });
  m.w.firestore = () => res(500, { error: { message: `denied for ${STUB_TOKEN} and ${STUB_ENV_SECRET}` } });
  await m.mirror.tick();                                        // logs the error, backs off
  m.w.firestore = () => res(200, {});
  m.w.tokenReply = () => res(400, { error: `bad ${STUB_SA.private_key.slice(0, 60)} ${STUB_SA.private_key_id}` });
  m.tokenSource.invalidate(); await tickAt(m, 5000);            // token endpoint now fails too
  const all = m.logs.join('\n');
  assert.ok(m.logs.length >= 2);
  for (const secret of [STUB_TOKEN, STUB_ENV_SECRET, STUB_SA.private_key_id, STUB_SA.private_key.split('\n')[1], 'stub/path/key.json']) {
    assert.ok(!all.includes(secret), `a log line contains ${secret.slice(0, 12)}...`);
  }
  assert.ok(all.includes('<redacted>'));
});

test('payload: only bridge fields; this machine\'s names and paths outside /world are removed; unknown fields dropped', async () => {
  const m = newMirror({ env: { WFS_STUB_API_KEY: STUB_ENV_SECRET } });
  m.w.state = bridgeState({ last_event: '09:59:00 ok mv a -> b by stubuser9 on STUBHOST-9', arm: 'log at C:\\Users\\stubuser9\\x.txt and /home/stubuser9/y and /world/shelf/gear',
                            secret_extra: STUB_ENV_SECRET, hostname: 'STUBHOST-9' });
  await m.mirror.tick();
  const body = m.w.patches()[0].body;
  for (const bad of ['stubuser9', 'STUBHOST-9', 'C:\\\\Users', '/home/', STUB_ENV_SECRET, 'secret_extra', 'hostname']) assert.ok(!body.includes(bad), `payload contains ${bad}`);
  assert.ok(body.includes('/world/shelf/gear'), 'paths under /world are kept');
  assert.ok(m.logs.some((l) => /ignoring a bridge field this mirror does not know: secret_extra/.test(l)));
});

test('the source and the guest status text are mirrored; of the source only kind, label and system leave the machine', async () => {
  const m = newMirror();
  m.w.state = bridgeState({
    source: { kind: 'qnx', label: 'live: QNX 8.0 in QEMU', detail: 'read through wfs-export', system: 'QNX worldfs 8.0.0 2026/10/30-09:10:05EDT x86pc',
              peer: '127.0.0.1:18766', problem: 'connection refused by 10.0.0.7', extra: 'x' },
    status_text: ['WorldFS 0.1.0   mode: act   stop: clear', 'queue   0 waiting'], timing: { p99_us: 41 }, measured: 'QEMU' });
  await m.mirror.tick();
  const body = JSON.parse(m.w.patches()[0].body);
  const f = body.fields;
  assert.deepEqual(Object.keys(f.source.mapValue.fields).sort(), ['kind', 'label', 'system']);
  assert.equal(f.source.mapValue.fields.label.stringValue, 'live: QNX 8.0 in QEMU');
  assert.equal(f.status_text.arrayValue.values.length, 2);
  assert.ok(f.timing && f.measured, 'the timing and its origin go too');
  for (const bad of ['18766', 'refused', '10.0.0.7', 'read through']) assert.ok(!m.w.patches()[0].body.includes(bad), `payload contains ${bad}`);
  assert.ok(!m.logs.some((l) => /ignoring a bridge field/.test(l)), m.logs.join(' | '));
});

test('scrubber leaves ordinary text alone', () => {
  const scrub = makeScrubber({ host: 'STUBHOST-9', user: 'stubuser9' });
  for (const s of ['10:39:02 ok   mv bench/apple -> inbox   5.4 s   by lead', 'mass 3.1 kg / limit 3.0 kg', 'shelf/gear', 'and/or 1/2']) assert.equal(scrub(s), s);
  assert.equal(scrub('/etc/passwd and /worldwide'), '<path> and <path>');
});

test('SEC-35: only /world/<clean> survives; UNC, backslash, drive, doubled-slash and .. paths are removed, in values and in keys', () => {
  const scrub = makeScrubber({ host: 'STUBHOST-9', user: 'stubuser9' });
  const keep = ['mv /world/shelf/gear /world/orders/1042/ ok', 'refused: /world/shelf/gear.', '/world', '/world/', '(/world/a_b-c.d/e)', 'x=/world/shelf'];
  for (const s of keep) assert.equal(scrub(s), s, s);
  const gone = {
    '\\\\fileserver\\share\\desk.jpg': '<path>', 'see \\\\fileserver\\share ok': 'see <path> ok', '//fileserver/share/x': '<path>',
    'C:\\Users\\stubuser9\\a.txt': '<path>', 'C:/Users/x': '<path>', 'dir\\sub': '<path>', '/home/u/x': '<path>', '/worldly/x': '<path>',
    '/world/../etc/passwd': '<path>', '/world/./x': '<path>', '/world//x': '<path>', '../../etc/passwd': '<path>', 'a/../b': '<path>',
    'file:///etc/passwd': '<path>', 'http://evil.example/x': '<path>', 'path=/etc/shadow': 'path=<path>', 'gone: /tmp/x.': 'gone: <path>.',
  };
  for (const [from, to] of Object.entries(gone)) assert.equal(scrub(from), to, from);
  assert.deepEqual(scrub({ '\\\\srv\\share': { 'C:\\k': '/tmp/x', ok: 'shelf/gear' }, 'bye STUBHOST-9': [{ '/x/y': 2 }] }),
                   { '<path>': { '<path>': '<path>', ok: 'shelf/gear' }, 'bye <redacted>': [{ '<path>': 2 }] });
  assert.deepEqual(Object.keys(scrub({ '/etc/shadow': 1, 'C:\\k': 2, name: 3 })), ['<path>', 'name']);
});

test('sanitizeState rejects a non-object', () => {
  assert.throws(() => sanitizeState([], (x) => x), /not an object/);
});

test('a bridge that is down writes nothing and says so once', async () => {
  const m = newMirror();
  m.w.state = res(500, 'down');
  await m.mirror.tick(); await tickAt(m); await tickAt(m);
  assert.equal(m.w.cloud().length, 0);
  assert.equal(m.logs.filter((l) => /bridge not reachable/.test(l)).length, 1);
  m.w.state = bridgeState(); await tickAt(m);
  assert.ok(m.logs.some((l) => /bridge is back/.test(l)));
  assert.equal(m.w.patches().length, 1);
});
