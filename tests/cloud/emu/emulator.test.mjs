// Rehearsal against the LOCAL Firestore emulator only. Run with `make cloud-emu-test`.
//   1. the real cloud/firestore.rules, driven over the emulator's REST API with unsigned tokens
//   2. the real mirror and viewers.mjs, end to end, against a stub local bridge
// Every request goes to 127.0.0.1. Nothing here can reach the cloud, and no key file is read.
import { strict as assert } from 'node:assert';
import { createServer } from 'node:http';
import { after, before, test } from 'node:test';
import { createRedactor } from '../../../host/cloud/redact.mjs';
import { createMirror, TUNABLES } from '../../../host/cloud/mirror.mjs';
import { encodeFields } from '../../../host/cloud/rest.mjs';
import { runViewers } from '../../../host/cloud/viewers.mjs';
import { bridgeState, JPEG } from '../_helpers.mjs';
import { ADMIN, PROJECT, clientToken, startEmulator } from './harness.mjs';

let emu, bridge, env, urls = [];
const V = 'viewer-uid-1', N = 'plain-user-2', ANON = 'anon-user-3';
const doc = (rel, host = emu.host) => `http://${host}/v1/projects/${PROJECT}/databases/worldfs/documents/${rel}`;
const spy = async (url, init) => { urls.push(String(url)); return fetch(url, init); };   // proves every call stayed on loopback

async function rest(method, rel, token, body) {
  const r = await fetch(doc(rel), { method, headers: { ...(token ? { authorization: `Bearer ${token}` } : {}), 'content-type': 'application/json' },
                                    body: body === undefined ? undefined : JSON.stringify(body) });
  const text = await r.text();
  let json = null; try { json = JSON.parse(text); } catch { /* not json */ }
  return { status: r.status, json, text };
}
const denied = (r, what) => { assert.equal(r.status, 403, `${what}: ${r.text.slice(0, 200)}`); assert.equal(r.json?.error?.status, 'PERMISSION_DENIED', what); };
const seed = (rel, f) => rest('PATCH', rel, ADMIN, { fields: encodeFields(f) });

before(async () => {
  emu = await startEmulator();
  env = { FIRESTORE_EMULATOR_HOST: emu.host };
  bridge = { state: bridgeState({ arm: 'idle at home on MYBOX by meuser', last_event: '09:00:00 ok   mv a -> b   by meuser' }), frame: JPEG(300, 7) };
  bridge.server = createServer((req, res) => {
    if (req.url === '/api/state') { res.writeHead(200, { 'content-type': 'application/json' }); res.end(JSON.stringify(bridge.state)); }
    else if (req.url === '/api/frame.jpg') { res.writeHead(200, { 'content-type': 'image/jpeg' }); res.end(bridge.frame); }
    else { res.writeHead(404); res.end('no\n'); }
  });
  await new Promise((r) => bridge.server.listen(0, '127.0.0.1', r));
  bridge.port = bridge.server.address().port;
});
after(async () => { bridge?.server.close(); await emu?.stop(); });

test('rules: only a listed viewer can read; nobody can write; viewers/ is invisible to clients', async () => {
  await seed('worlds/warehouse/state/latest', { mode: 'act' });
  await seed('worlds/warehouse/frame/latest', { b64: 'AAAA', bytes: 3 });
  await seed('worlds/warehouse/events/001', { line: 'e1' });
  const added = [];
  assert.equal(await runViewers(['add', V], { env, fetch: spy, out: (l) => added.push(l) }), 0, added.join('\n'));

  const viewer = clientToken(V), plain = clientToken(N), anonUser = clientToken(ANON, 'anonymous');
  // a viewer can read the state, the frame and the events
  for (const rel of ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/001']) {
    const r = await rest('GET', rel, viewer);
    assert.equal(r.status, 200, `viewer reads ${rel}: ${r.text.slice(0, 200)}`);
  }
  const list = await rest('GET', 'worlds/warehouse/events', viewer);
  assert.equal(list.status, 200); assert.equal(list.json.documents.length, 1);

  // a signed-in non-viewer is refused, whatever sign-in method they used; so is a user with no token at all
  for (const rel of ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/001', 'worlds/warehouse/events']) {
    denied(await rest('GET', rel, plain), `non-viewer reads ${rel}`);
    denied(await rest('GET', rel, anonUser), `anonymous-sign-in user reads ${rel}`);
    denied(await rest('GET', rel, null), `no token reads ${rel}`);
  }

  // nobody, viewer or not, can read viewers/
  for (const [who, tok] of [['viewer', viewer], ['non-viewer', plain], ['anonymous-sign-in', anonUser], ['no token', null]]) {
    denied(await rest('GET', `viewers/${V}`, tok), `${who} reads viewers/${V}`);
    denied(await rest('GET', `viewers/${N}`, tok), `${who} reads viewers/${N}`);
    denied(await rest('GET', 'viewers', tok), `${who} lists viewers`);
  }

  // nobody can write anything: not the state, not the frame, not an event, not the viewer list, not elsewhere
  for (const [who, tok] of [['viewer', viewer], ['non-viewer', plain], ['no token', null]]) {
    denied(await rest('PATCH', 'worlds/warehouse/state/latest', tok, { fields: encodeFields({ mode: 'hacked' }) }), `${who} overwrites state`);
    denied(await rest('PATCH', 'worlds/warehouse/frame/latest', tok, { fields: encodeFields({ b64: 'ZZZZ' }) }), `${who} overwrites frame`);
    denied(await rest('POST', 'worlds/warehouse/events?documentId=099', tok, { fields: encodeFields({ line: 'stub' }) }), `${who} creates an event`);
    denied(await rest('DELETE', 'worlds/warehouse/state/latest', tok), `${who} deletes state`);
    denied(await rest('PATCH', `viewers/${N}`, tok, { fields: encodeFields({ added_at: 'now' }) }), `${who} adds itself as a viewer`);
    denied(await rest('PATCH', `viewers/${V}`, tok, { fields: encodeFields({ added_at: 'x' }) }), `${who} edits a viewer`);
    denied(await rest('DELETE', `viewers/${V}`, tok), `${who} removes a viewer`);
    denied(await rest('PATCH', 'other/x', tok, { fields: encodeFields({ a: 1 }) }), `${who} writes an unrelated collection`);
    const batch = await fetch(`http://${emu.host}/v1/projects/${PROJECT}/databases/worldfs/documents:commit`, {
      method: 'POST', headers: { 'content-type': 'application/json', ...(tok ? { authorization: `Bearer ${tok}` } : {}) },
      body: JSON.stringify({ writes: [{ update: { name: `projects/${PROJECT}/databases/worldfs/documents/worlds/warehouse/state/latest`, fields: encodeFields({ mode: 'batch' }) } }] }) });
    assert.equal(batch.status, 403, `${who} batch write`);
  }
  // even a viewer reads nothing outside worlds/
  denied(await rest('GET', 'other/x', viewer), 'viewer reads an unrelated collection');

  // and none of those attempts changed anything
  const after = await rest('GET', 'worlds/warehouse/state/latest', ADMIN);
  assert.equal(after.json.fields.mode.stringValue, 'act');
  assert.equal((await rest('GET', `viewers/${N}`, ADMIN)).status, 404, 'nobody added themselves');
  assert.equal((await rest('GET', 'worlds/warehouse/events/099', ADMIN)).status, 404);
  assert.equal((await rest('GET', `viewers/${V}`, ADMIN)).status, 200);
});

test('viewers.mjs: add, list and remove take effect on the next read', async () => {
  const out = [];
  const run = (argv) => runViewers(argv, { env, fetch: spy, out: (l) => out.push(l) });
  assert.equal(await run(['add', 'late-viewer']), 0);
  assert.equal((await rest('GET', 'worlds/warehouse/state/latest', clientToken('late-viewer'))).status, 200);
  assert.equal(await run(['list']), 0);
  assert.match(out.join('\n'), /late-viewer/);
  assert.equal(await run(['remove', 'late-viewer']), 0);
  denied(await rest('GET', 'worlds/warehouse/state/latest', clientToken('late-viewer')), 'a removed viewer');
});

test('mirror end to end: state, frame and events land in the emulator, scrubbed, and a viewer can read them', async () => {
  const clock = { t: Date.now() };
  const lines = [];
  const redactor = createRedactor(env, (l) => lines.push(l));
  const m = createMirror({ env, config: { ...TUNABLES, port: bridge.port }, now: () => clock.t, fetch: spy, log: redactor.log, redactor,
                           identity: { host: 'MYBOX', user: 'meuser' } });
  const tick = async (ms = 1000) => { clock.t += ms; return m.tick(); };

  await tick();                                                          // baseline: state and frame
  const viewer = clientToken(V);
  const st = await rest('GET', 'worlds/warehouse/state/latest', viewer);
  assert.equal(st.status, 200, st.text.slice(0, 300));
  assert.equal(st.json.fields.mode.stringValue, 'act');
  assert.equal(st.json.fields.mirror.mapValue.fields.v.integerValue, '1');
  assert.ok(!/MYBOX|meuser/.test(st.text), 'host and user names are scrubbed out of the state doc');
  const fr = await rest('GET', 'worlds/warehouse/frame/latest', viewer);
  assert.equal(fr.status, 200);
  assert.ok(Buffer.from(fr.json.fields.b64.stringValue, 'base64').equals(bridge.frame), 'the frame doc holds the camera JPEG, byte for byte');
  assert.equal(fr.json.fields.bytes.integerValue, String(bridge.frame.length));

  bridge.state = bridgeState({ event: '10:00:05 appear shelf/gear2', last_event: '10:00:04 ok   mv gear -> tote   by meuser' });
  await tick();
  const ev = await rest('GET', 'worlds/warehouse/events', viewer);
  assert.equal(ev.status, 200);
  assert.ok(ev.json.documents.some((d) => d.fields.line.stringValue === '10:00:05 appear shelf/gear2'), 'the new event is a doc');
  assert.ok(!/meuser/.test(ev.text));

  const before = (await rest('GET', 'worlds/warehouse/state/latest', viewer)).json.fields.mirror.mapValue.fields.at_ms.integerValue;
  await tick(11_000);                                                    // quiet bridge: the heartbeat still rewrites the state
  const after = (await rest('GET', 'worlds/warehouse/state/latest', viewer)).json.fields.mirror.mapValue.fields.at_ms.integerValue;
  assert.ok(Number(after) > Number(before), 'heartbeat advanced mirror.at_ms');

  const off = urls.find((u) => !u.startsWith('http://127.0.0.1:'));
  assert.ok(urls.length > 0 && !off, `every request stayed on loopback (bridge or emulator): ${off}`);
  assert.ok(urls.some((u) => u.startsWith(`http://${emu.host}/v1/projects/`)), 'and the Firestore calls went to the emulator');
  assert.ok(!lines.some((l) => /error|failed|stopped/i.test(l)), lines.join('\n'));
});
