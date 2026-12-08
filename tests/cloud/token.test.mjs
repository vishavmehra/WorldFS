import test from 'node:test';
import assert from 'node:assert/strict';
import { createRedactor } from '../../host/cloud/redact.mjs';
import { createTokenSource } from '../../host/cloud/token.mjs';
import { FAKE_SA, FAKE_TOKEN, makeClock, makeWorld, res } from './_helpers.mjs';

function source(over = {}) {
  const w = makeWorld(), clock = makeClock(), logs = [];
  const redactor = createRedactor({}, (l) => logs.push(l));
  const ts = createTokenSource({ env: { WFS_CLOUD_SA_FILE: 'k.json' }, fetch: w.fetch, now: clock.now, readFile: () => JSON.stringify(FAKE_SA), redactor, ...over });
  return { w, clock, logs, ts };
}

test('mints a signed JWT grant and returns the access token', async () => {
  const s = source();
  assert.equal(await s.ts.get(), FAKE_TOKEN);
  const body = new URLSearchParams(s.w.calls[0].body);
  assert.equal(body.get('grant_type'), 'urn:ietf:params:oauth:grant-type:jwt-bearer');
  const [h, p, sig] = body.get('assertion').split('.');
  assert.equal(JSON.parse(Buffer.from(h, 'base64url')).alg, 'RS256');
  const claims = JSON.parse(Buffer.from(p, 'base64url'));
  assert.equal(claims.iss, FAKE_SA.client_email);
  assert.equal(claims.scope, 'https://www.googleapis.com/auth/datastore https://www.googleapis.com/auth/devstorage.read_write');
  assert.ok(sig.length > 100);
});

test('cached until five minutes before expiry, then renewed', async () => {
  const s = source();
  await s.ts.get();
  s.clock.advance(54 * 60 * 1000);                         // 6 minutes left
  await s.ts.get();
  assert.equal(s.w.tokenCalls, 1);
  s.clock.advance(61 * 1000);                              // 4 minutes 59 s left
  await s.ts.get();
  assert.equal(s.w.tokenCalls, 2);
});

test('concurrent callers share one request; invalidate forces a new one', async () => {
  const s = source();
  await Promise.all([s.ts.get(), s.ts.get(), s.ts.get()]);
  assert.equal(s.w.tokenCalls, 1);
  s.ts.invalidate();
  await s.ts.get();
  assert.equal(s.w.tokenCalls, 2);
});

test('clear failures: no env var, bad file, foreign token_uri, rejected grant', async () => {
  await assert.rejects(source({ env: {} }).ts.get(), /WFS_CLOUD_SA_FILE is not set/);
  await assert.rejects(source({ readFile: () => '{nope' }).ts.get(), /cannot read or parse the key file/);
  await assert.rejects(source({ readFile: () => JSON.stringify({ ...FAKE_SA, token_uri: 'https://evil.example/token' }) }).ts.get(), /not a googleapis.com address/);
  await assert.rejects(source({ readFile: () => JSON.stringify({ ...FAKE_SA, token_uri: 'http://oauth2.googleapis.com/token' }) }).ts.get(), /not a googleapis.com address/);
  const s = source();
  s.w.tokenReply = () => res(400, { error: 'invalid_grant' });
  await assert.rejects(s.ts.get(), (e) => e.status === 400 && /HTTP 400 invalid_grant/.test(e.message));
});

test('the token and the key are registered for redaction as soon as they are known', async () => {
  const logs = [], redactor = createRedactor({}, (l) => logs.push(l));
  const s = source({ redactor });
  const t = await s.ts.get();
  redactor.log(`token ${t} key ${FAKE_SA.private_key} id ${FAKE_SA.private_key_id}`);
  assert.ok(!logs[0].includes(FAKE_TOKEN) && !logs[0].includes(FAKE_SA.private_key_id) && !logs[0].includes(FAKE_SA.private_key.split('\n')[1]));
});
