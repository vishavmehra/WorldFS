import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createRedactor } from '../../host/cloud/redact.mjs';
import { runViewers } from '../../host/cloud/viewers.mjs';
import { STUB_ENV_SECRET, STUB_SA, STUB_TOKEN, makeClock, makeWorld, res } from './_helpers.mjs';

async function run(argv, over = {}) {
  const w = makeWorld(), clock = makeClock(), lines = [];
  const file = join(mkdtempSync(join(tmpdir(), 'wfs-viewers-')), 'k.json');   // token.mjs reads the key by path
  writeFileSync(file, JSON.stringify(STUB_SA));
  const env = { ...over.env, WFS_CLOUD_SA_FILE: file };
  if (over.firestore) w.firestore = over.firestore;
  const code = await runViewers(argv, { env, fetch: w.fetch, now: clock.now, out: (l) => lines.push(l), redactor: createRedactor(env, () => {}) });
  return { code, lines, w };
}

test('add writes viewers/<uid> in the worldfs database, with the service account', async () => {
  const r = await run(['add', 'abcDEF123']);
  assert.equal(r.code, 0);
  const c = r.w.cloud()[0];
  assert.equal(c.method, 'PATCH');
  assert.equal(c.url, 'https://firestore.googleapis.com/v1/projects/omnicult-app/databases/worldfs/documents/viewers/abcDEF123');
  assert.equal(c.headers.authorization, `Bearer ${STUB_TOKEN}`);
  assert.match(r.lines[0], /added abcDEF123/);
});

test('remove deletes; list prints the uids', async () => {
  const rm = await run(['remove', 'abcDEF123']);
  assert.equal(rm.w.cloud()[0].method, 'DELETE');
  const ls = await run(['list'], { firestore: () => res(200, { documents: [{ name: 'projects/omnicult-app/databases/worldfs/documents/viewers/u1' }, { name: 'projects/omnicult-app/databases/worldfs/documents/viewers/u2' }] }) });
  assert.deepEqual(ls.lines, ['u1', 'u2']);
  assert.match(ls.w.cloud()[0].url, /documents\/viewers\?pageSize=100$/);
  const none = await run(['list'], { firestore: () => res(200, {}) });
  assert.deepEqual(none.lines, ['(no viewers)']);
});

test('bad input makes no request; a refusal is reported without secrets', async () => {
  for (const argv of [[], ['add'], ['add', '../kalam'], ['add', 'a/b'], ['list', 'x'], ['frobnicate', 'x'], ['add', 'a', 'b']]) {
    const r = await run(argv);
    assert.equal(r.code, 64, JSON.stringify(argv));
    assert.equal(r.w.calls.length, 0);
  }
  const denied = await run(['add', 'abc'], { env: { WFS_X_KEY: STUB_ENV_SECRET }, firestore: () => res(403, { error: { message: `no ${STUB_TOKEN}` } }) });
  assert.equal(denied.code, 2);
  assert.match(denied.lines.at(-1), /failed: HTTP 403/);
  assert.ok(!denied.lines.join('').includes(STUB_TOKEN));
});

test('against the emulator: loopback URL, admin token, no key file needed', async () => {
  const w = makeWorld(), lines = [];
  const code = await runViewers(['add', 'abc123'], { env: { FIRESTORE_EMULATOR_HOST: '127.0.0.1:8080' }, fetch: w.fetch, now: makeClock().now, out: (l) => lines.push(l), redactor: createRedactor({}, () => {}) });
  assert.equal(code, 0);
  assert.equal(w.cloud()[0].url, 'http://127.0.0.1:8080/v1/projects/omnicult-app/databases/worldfs/documents/viewers/abc123');
  assert.equal(w.cloud()[0].headers.authorization, 'Bearer owner');
  assert.equal(w.tokenCalls, 0);
  const bad = await runViewers(['list'], { env: { FIRESTORE_EMULATOR_HOST: 'evil.example:8080' }, fetch: w.fetch, out: (l) => lines.push(l) });
  assert.equal(bad, 2);
  assert.match(lines.at(-1), /loopback/);
});
