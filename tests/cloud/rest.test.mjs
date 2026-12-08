import test from 'node:test';
import assert from 'node:assert/strict';
import { TARGETS, call, commitUrl, docPath, docUrl, encodeFields, errorSummary, uploadUrl } from '../../host/cloud/rest.mjs';
import { createRedactor } from '../../host/cloud/redact.mjs';
import { res } from './_helpers.mjs';

test('every URL names the WorldFS database and bucket, never another', () => {
  const urls = [docUrl('worlds/demo/state/latest'), docUrl('viewers/abc'), commitUrl(), uploadUrl('worlds/demo/frames/latest.jpg'), docPath('x')];
  for (const u of urls) {
    assert.ok(/databases\/worldfs\/|omnicult-app-worldfs/.test(u), u);
    assert.ok(!/kalam|\(default\)|omnicult-app-assets/.test(u), u);
  }
  assert.deepEqual({ ...TARGETS }, { project: 'omnicult-app', database: 'worldfs', bucket: 'omnicult-app-worldfs', site: 'worldfs-qnx', world: 'demo' });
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
