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
  assert.equal(claims.scope, 'https://www.googleapis.com/auth/datastore', 'Firestore only, no Storage scope');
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

const ADMIN_SA = { ...FAKE_SA, client_email: 'firebase-adminsdk-fbsvc@omnicult-app.iam.gserviceaccount.com' };

test('SEC-33: a firebase-adminsdk-* key is refused unless WFS_CLOUD_ALLOW_ADMIN_SA=1, and the override warns loudly', async () => {
  const readFile = () => JSON.stringify(ADMIN_SA);
  for (const env of [{}, { WFS_CLOUD_ALLOW_ADMIN_SA: '0' }, { WFS_CLOUD_ALLOW_ADMIN_SA: 'true' }, { WFS_CLOUD_ALLOW_ADMIN_SA: '' }]) {
    const s = source({ readFile, env: { WFS_CLOUD_SA_FILE: 'k.json', ...env } });
    await assert.rejects(s.ts.get(), (e) => e.fatal === true && /firebase-adminsdk-\* account/.test(e.message) && /MORNING-CLOUD\.md/.test(e.message) && /WFS_CLOUD_ALLOW_ADMIN_SA=1/.test(e.message), JSON.stringify(env));
    assert.equal(s.w.tokenCalls, 0, 'no token is requested with a refused key');
  }
  const ok = source({ readFile, env: { WFS_CLOUD_SA_FILE: 'k.json', WFS_CLOUD_ALLOW_ADMIN_SA: '1' } });
  assert.equal(await ok.ts.get(), FAKE_TOKEN);
  await ok.ts.get();
  assert.equal(ok.logs.filter((l) => /^WARNING: WFS_CLOUD_ALLOW_ADMIN_SA=1/.test(l) && /project-wide/.test(l)).length, 1, 'one loud warning');
  assert.ok(!ok.logs.join('\n').includes(ADMIN_SA.private_key.split('\n')[1]));
  // a dedicated account needs no override and no warning
  const dedicated = source();
  await dedicated.ts.get();
  assert.equal(dedicated.logs.length, 0);
});

test('SEC-34: the token error is redacted first and cut second, so a secret split by the cut is still hidden', async () => {
  const secret = 'S3cretValue-0123456789-abcdefghij-KLMNOPQRST-uvwxyz';        // longer than the 60 character cut
  const logs = [], redactor = createRedactor({ WFS_FAKE_API_KEY: secret }, (l) => logs.push(l));
  const s = source({ redactor });
  s.w.tokenReply = () => res(400, { error: `pad pad pad pad pad pad pad pad pad pad ${secret} tail` });   // the secret straddles character 60
  await assert.rejects(s.ts.get(), (e) => {
    redactor.log(e.message);
    return !e.message.includes('S3cretValue') && !e.message.includes('uvwxyz') && !e.message.includes('abcdefghij') && /HTTP 400/.test(e.message);
  });
  assert.ok(!logs.join('\n').includes('S3cretValue'));
  // a token-shaped value in the error is hidden even without being registered
  const t = source({ redactor: createRedactor({}, () => {}) });
  t.w.tokenReply = () => res(400, { error: `${'x'.repeat(40)} ${['ya29', 'a0AbCdEfGhIjKlMnOpQrStUvWx'].join('.')}` });   // joined so no line looks like a real token
  await assert.rejects(t.ts.get(), (e) => !/ya29\./.test(e.message));
});
