// Rehearsal against the LOCAL Firestore emulator only. Run with `make cloud-emu-test` (needs Java 21).
//   1. the real cloud/firestore.rules, driven over the emulator's REST API: anyone reads three things, nobody writes, the rest is closed
//   2. the real mirror, end to end, against a local stand-in for the bridge, read back with no sign-in at all
// Every request goes to 127.0.0.1. Nothing here can reach the cloud, and no key file is read.
// tests/cloud/rules.test.mjs checks the same rules text with a small evaluator and needs no Java; this file is the
// check against the emulator's own rules engine, so the two agree or one of them is wrong.
import { strict as assert } from 'node:assert';
import { createServer } from 'node:http';
import { after, before, test } from 'node:test';
import { createRedactor } from '../../../host/cloud/redact.mjs';
import { createMirror, TUNABLES } from '../../../host/cloud/mirror.mjs';
import { encodeFields } from '../../../host/cloud/rest.mjs';
import { bridgeState, JPEG } from '../_helpers.mjs';
import { ADMIN, PROJECT, clientToken, startEmulator } from './harness.mjs';

let emu, bridge, env, urls = [];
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

test('rules: anyone reads state, frame and events; nobody writes; everything else is closed', async () => {
  await seed('worlds/warehouse/state/latest', { mode: 'act' });
  await seed('worlds/warehouse/frame/latest', { b64: 'AAAA', bytes: 3 });
  await seed('worlds/warehouse/events/001', { line: 'e1' });
  await seed('other/x', { a: 1 });
  await seed('worlds/warehouse/secret/s', { a: 1 });
  await seed('worlds/other/state/latest', { mode: 'elsewhere' });

  const signedIn = clientToken('some-user');                              // a signed-in user gets nothing more than a stranger
  for (const [who, tok] of [['a stranger with no token', null], ['a signed-in user', signedIn]]) {
    for (const rel of ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/001']) {
      const r = await rest('GET', rel, tok);
      assert.equal(r.status, 200, `${who} reads ${rel}: ${r.text.slice(0, 200)}`);
    }
    // a list of the events is allowed only as a small page
    const small = await rest('GET', 'worlds/warehouse/events?pageSize=10', tok);
    assert.equal(small.status, 200, `${who} lists ten events: ${small.text.slice(0, 200)}`);
    assert.equal(small.json.documents.length, 1);
    denied(await rest('GET', 'worlds/warehouse/events?pageSize=500', tok), `${who} lists 500 events`);
    denied(await rest('GET', 'worlds/warehouse/events', tok), `${who} lists events with no limit`);

    // nothing else can be read, not even a sibling of what is public
    for (const rel of ['other/x', 'worlds/warehouse/secret/s', 'worlds/other/state/latest', 'worlds/warehouse', 'viewers/x']) {
      denied(await rest('GET', rel, tok), `${who} reads ${rel}`);
    }
    denied(await rest('GET', 'worlds', tok), `${who} lists worlds`);
    denied(await rest('GET', 'worlds/warehouse/state', tok), `${who} lists the state collection`);
    denied(await rest('GET', 'worlds/warehouse/frame', tok), `${who} lists the frame collection`);

    // nobody can write: not the public documents, not a new one, not elsewhere
    denied(await rest('PATCH', 'worlds/warehouse/state/latest', tok, { fields: encodeFields({ mode: 'hacked' }) }), `${who} overwrites state`);
    denied(await rest('PATCH', 'worlds/warehouse/frame/latest', tok, { fields: encodeFields({ b64: 'ZZZZ' }) }), `${who} overwrites frame`);
    denied(await rest('POST', 'worlds/warehouse/events?documentId=099', tok, { fields: encodeFields({ line: 'forged' }) }), `${who} creates an event`);
    denied(await rest('PATCH', 'worlds/warehouse/events/001', tok, { fields: encodeFields({ line: 'forged' }) }), `${who} edits an event`);
    denied(await rest('DELETE', 'worlds/warehouse/state/latest', tok), `${who} deletes state`);
    denied(await rest('PATCH', 'other/y', tok, { fields: encodeFields({ a: 1 }) }), `${who} writes an unrelated collection`);
    denied(await rest('PATCH', 'worlds/warehouse/secret/t', tok, { fields: encodeFields({ a: 1 }) }), `${who} writes a new collection under worlds/warehouse`);
    const batch = await fetch(`http://${emu.host}/v1/projects/${PROJECT}/databases/worldfs/documents:commit`, {
      method: 'POST', headers: { 'content-type': 'application/json', ...(tok ? { authorization: `Bearer ${tok}` } : {}) },
      body: JSON.stringify({ writes: [{ update: { name: `projects/${PROJECT}/databases/worldfs/documents/worlds/warehouse/state/latest`, fields: encodeFields({ mode: 'batch' }) } }] }) });
    assert.equal(batch.status, 403, `${who} batch write`);
  }

  // and none of those attempts changed anything
  assert.equal((await rest('GET', 'worlds/warehouse/state/latest', ADMIN)).json.fields.mode.stringValue, 'act');
  assert.equal((await rest('GET', 'worlds/warehouse/events/099', ADMIN)).status, 404);
  assert.equal((await rest('GET', 'other/y', ADMIN)).status, 404);
});

test('mirror end to end: state, frame and events land in the emulator, scrubbed, and a stranger with no sign-in can read them', async () => {
  const clock = { t: Date.now() };
  const lines = [];
  const redactor = createRedactor(env, (l) => lines.push(l));
  const m = createMirror({ env, config: { ...TUNABLES, port: bridge.port }, now: () => clock.t, fetch: spy, log: redactor.log, redactor,
                           identity: { host: 'MYBOX', user: 'meuser' } });
  const tick = async (ms = 1000) => { clock.t += ms; return m.tick(); };

  await tick();                                                          // baseline: state and frame
  const st = await rest('GET', 'worlds/warehouse/state/latest', null);
  assert.equal(st.status, 200, st.text.slice(0, 300));
  assert.equal(st.json.fields.mode.stringValue, 'act');
  assert.equal(st.json.fields.mirror.mapValue.fields.v.integerValue, '1');
  assert.ok(!/MYBOX|meuser/.test(st.text), 'host and user names are scrubbed out of the state doc');
  const fr = await rest('GET', 'worlds/warehouse/frame/latest', null);
  assert.equal(fr.status, 200);
  assert.ok(Buffer.from(fr.json.fields.b64.stringValue, 'base64').equals(bridge.frame), 'the frame doc holds the camera JPEG, byte for byte');
  assert.equal(fr.json.fields.bytes.integerValue, String(bridge.frame.length));

  bridge.state = bridgeState({ event: '10:00:05 appear shelf/gear2', last_event: '10:00:04 ok   mv gear -> tote   by meuser' });
  await tick();
  const ev = await rest('GET', 'worlds/warehouse/events?pageSize=50', null);
  assert.equal(ev.status, 200);
  assert.ok(ev.json.documents.some((d) => d.fields.line.stringValue === '10:00:05 appear shelf/gear2'), 'the new event is a doc');
  assert.ok(!/meuser/.test(ev.text));

  const before = (await rest('GET', 'worlds/warehouse/state/latest', null)).json.fields.mirror.mapValue.fields.at_ms.integerValue;
  await tick(11_000);                                                    // quiet bridge: the heartbeat still rewrites the state
  const after = (await rest('GET', 'worlds/warehouse/state/latest', null)).json.fields.mirror.mapValue.fields.at_ms.integerValue;
  assert.ok(Number(after) > Number(before), 'heartbeat advanced mirror.at_ms');

  const off = urls.find((u) => !u.startsWith('http://127.0.0.1:'));
  assert.ok(urls.length > 0 && !off, `every request stayed on loopback (bridge or emulator): ${off}`);
  assert.ok(urls.some((u) => u.startsWith(`http://${emu.host}/v1/projects/`)), 'and the Firestore calls went to the emulator');
  assert.ok(!lines.some((l) => /error|failed|stopped/i.test(l)), lines.join('\n'));
});
