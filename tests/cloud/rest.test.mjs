import test from 'node:test';
import assert from 'node:assert/strict';
import { TARGETS, call, commitUrl, docPath, docUrl, encodeFields, errorSummary, firestoreBase, isEmulator } from '../../host/cloud/rest.mjs';
import { createRedactor } from '../../host/cloud/redact.mjs';
import { res } from './_helpers.mjs';

test('every URL names the WorldFS database, never another; there is no Storage target at all', () => {
  const urls = [docUrl('worlds/warehouse/state/latest'), docUrl('viewers/abc'), commitUrl(), docPath('x')];
  for (const u of urls) {
    assert.ok(/databases\/worldfs\//.test(u), u);
    assert.ok(!/kalam|\(default\)|omnicult-app-assets|storage/.test(u), u);
  }
  assert.deepEqual({ ...TARGETS }, { project: 'omnicult-app', database: 'worldfs', site: 'worldfs-qnx', world: 'warehouse' });
  assert.throws(() => { TARGETS.database = 'kalam'; }, TypeError);
});

test('document paths are checked', () => {
  for (const bad of ['', '../kalam', 'a/../b', 'a b', '/a', 'a//b', 'a/b?x=1']) assert.throws(() => docPath(bad), /bad document path/, bad);
});

test('Firestore encoding: integers, doubles, nulls, maps, arrays, nested arrays', () => {
  const f = encodeFields({ i: 3, d: 1.5, big: 2 ** 60, s: 'x', b: false, n: null, nan: NaN, m: { k: 'v' }, a: [1, 'z'], aa: [[1, 2]] });
  assert.deepEqual(f.i, { integerValue: '3' });
  assert.deepEqual(f.d, { doubleValue: 1.5 });
  assert.deepEqual(f.big, { doubleValue: 2 ** 60 });
  assert.deepEqual(f.n, { nullValue: null });
  assert.deepEqual(f.nan, { nullValue: null });
  assert.deepEqual(f.m, { mapValue: { fields: { k: { stringValue: 'v' } } } });
  assert.deepEqual(f.a, { arrayValue: { values: [{ integerValue: '1' }, { stringValue: 'z' }] } });
  assert.deepEqual(f.aa.arrayValue.values, [{ stringValue: '[1,2]' }]);
  assert.throws(() => encodeFields({ __x__: 1 }), /not allowed/);
  assert.throws(() => encodeFields({ '': 1 }), /not allowed/);
});

test('call never throws: a network failure is status 0; Retry-After is read', async () => {
  const boom = async () => { throw new Error('socket closed'); };
  const r = await call({ fetch: boom, token: 't', method: 'GET', url: 'https://firestore.googleapis.com/x' });
  assert.equal(r.status, 0);
  assert.match(errorSummary(r), /network error: socket closed/);
  const slow = await call({ fetch: async () => res(429, { error: { message: 'quota' } }, { 'retry-after': '7' }), token: 't', method: 'GET', url: 'u' });
  assert.equal(slow.retryAfterMs, 7000);
  assert.equal(errorSummary(slow), 'HTTP 429: quota');
});

test('redactor hides secret-named env values and token shapes', () => {
  const r = createRedactor({ MY_SECRET_THING: 'abcdefgh12345', SHORT_KEY: 'abc', PATHISH: 'visible-value' }, () => {});
  assert.equal(r.redact('x abcdefgh12345 y abc visible-value'), 'x <redacted> y abc visible-value');
  assert.equal(r.redact('Authorization: Bearer ya29.abcDEF-123_x'), 'Authorization: Bearer <redacted>');
});

test('the emulator switch accepts loopback only', () => {
  assert.equal(firestoreBase({}), 'https://firestore.googleapis.com');
  assert.equal(firestoreBase({ FIRESTORE_EMULATOR_HOST: 'localhost:8080' }), 'http://localhost:8080');
  assert.equal(firestoreBase({ FIRESTORE_EMULATOR_HOST: '[::1]:9000' }), 'http://[::1]:9000');
  assert.equal(isEmulator({ FIRESTORE_EMULATOR_HOST: '127.0.0.1:8080' }), true);
  assert.equal(docUrl('viewers/a', 'http://127.0.0.1:8080'), 'http://127.0.0.1:8080/v1/projects/omnicult-app/databases/worldfs/documents/viewers/a');
  for (const bad of ['evil.example:8080', '127.0.0.1.evil.example:8080', '127.0.0.1:8080/x', 'http://127.0.0.1:8080']) {
    assert.throws(() => firestoreBase({ FIRESTORE_EMULATOR_HOST: bad }), /loopback/, bad);
  }
});

test('SEC-34: errorSummary redacts the whole text before cutting it', () => {
  const secret = 'S3cretValue-0123456789-abcdefghij-KLMNOPQRST-uvwxyz-ABCDEFGHIJ-0123456789-zzzzzzzzzz';
  const redact = createRedactor({ WFS_STUB_API_KEY: secret }, () => {}).redact;
  const body = JSON.stringify({ error: { message: `${'pad '.repeat(36)}${secret} tail` } });          // the secret straddles character 160
  const plain = errorSummary({ status: 500, text: body });
  assert.ok(plain.includes('S3cretValue') || plain.includes('pad'), 'sanity: without the redactor the text is just cut');
  const safe = errorSummary({ status: 500, text: body }, redact);
  assert.ok(!safe.includes('S3cretValue') && !safe.includes('zzzz') && !safe.includes('ABCDEFGHIJ'), safe);
  assert.ok(safe.startsWith('HTTP 500: '));
  const net = errorSummary({ status: 0, error: `fetch failed ${secret}` }, redact);
  assert.ok(!net.includes('S3cretValue') && !net.includes('zzzz'), net);
});

test('SEC-34: a JWT header alone is a secret shape', () => {
  const r = createRedactor({}, () => {});
  const header = Buffer.from(JSON.stringify({ alg: 'RS256', typ: 'JWT' })).toString('base64url');
  const claims = Buffer.from(JSON.stringify({ iss: 'mirror@example.invalid', scope: 'datastore' })).toString('base64url');   // a token cut before its signature
  assert.ok(header.startsWith('eyJ') && claims.startsWith('eyJ'));
  for (const text of [`assertion ${header}`, `cut token ${header}.${claims}`, `${header}`]) assert.ok(!r.redact(text).includes('eyJ'), text);
  assert.equal(r.redact('plain words eyJ short'), 'plain words eyJ short');
});
