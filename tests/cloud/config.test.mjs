import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => readFileSync(join(ROOT, p), 'utf8');
const fb = JSON.parse(read('cloud/firebase.json'));

test('firebase.json names the WorldFS database and site explicitly, has no Storage, never a default', () => {
  assert.equal(fb.firestore.database, 'worldfs');
  assert.equal(fb.firestore.location, 'asia-south1');
  assert.deepEqual(Object.keys(fb).sort(), ['firestore', 'hosting'], 'only Firestore and Hosting are configured');
  assert.equal(fb.hosting.length, 1);
  assert.equal(fb.hosting[0].site, 'worldfs-qnx');
  assert.equal(fb.hosting[0].public, 'build');
  assert.ok(!/\(default\)|kalam|omnicult-app\.web\.app|omnicult-app-assets|storage/i.test(read('cloud/firebase.json')));
  assert.deepEqual(JSON.parse(read('cloud/.firebaserc')), { projects: { default: 'omnicult-app' } });
});

test('hosting headers: a CSP naming only self, the SDK host and Firestore; nothing about sign-in; nosniff, no-referrer; framed by itself only', () => {
  const h = Object.fromEntries(fb.hosting[0].headers[0].headers.map((x) => [x.key, x.value]));
  assert.equal(h['X-Content-Type-Options'], 'nosniff');
  assert.equal(h['Referrer-Policy'], 'no-referrer');
  assert.equal(h['X-Frame-Options'], 'SAMEORIGIN');
  assert.match(h['Permissions-Policy'], /camera=\(\)/);
  const csp = Object.fromEntries(h['Content-Security-Policy'].split(';').map((d) => d.trim().split(/\s+/)).map(([k, ...v]) => [k, v]));
  assert.deepEqual(csp['default-src'], ["'none'"]);
  assert.deepEqual(csp['script-src'], ["'self'", 'https://www.gstatic.com']);
  assert.deepEqual(csp['style-src'], ["'self'"]);
  assert.deepEqual(csp['connect-src'], ["'self'", 'https://firestore.googleapis.com']);
  assert.deepEqual(csp['font-src'], ["'self'"]);
  assert.deepEqual(csp['img-src'], ["'self'", 'blob:']);
  assert.deepEqual(csp['frame-src'], ["'self'"], 'only the own live view is framed');
  assert.deepEqual(csp['frame-ancestors'], ["'self'"], 'only the page itself may frame it');
  assert.deepEqual(csp['base-uri'], ["'none'"]);
  assert.deepEqual(csp['form-action'], ["'none'"]);
  assert.ok(!/unsafe-inline|unsafe-eval|\*|apis\.google|identitytoolkit|securetoken|firebaseapp/.test(h['Content-Security-Policy']), 'no sign-in hosts, no wildcard');
});

test('no Storage rules exist', () => {
  for (const gone of ['cloud/storage.rules', 'cloud/storage-cors.json']) assert.throws(() => read(gone), /ENOENT/, gone);
});

test('no key material in the cloud files', () => {
  const files = [];
  const walk = (d) => readdirSync(join(ROOT, d)).forEach((n) => { const p = `${d}/${n}`; (statSync(join(ROOT, p)).isDirectory() ? (n !== 'build' && walk(p)) : files.push(p)); });
  ['cloud', 'host/cloud', 'tests/cloud'].forEach(walk);
  assert.ok(files.length > 10);
  for (const f of files) {
    const text = read(f);
    assert.ok(!/AIza[0-9A-Za-z_-]{20,}/.test(text), `${f}: looks like a web API key`);
    assert.ok(!/"private_key"\s*:\s*"-----BEGIN/.test(text), `${f}: looks like a key file`);
    assert.ok(!/ya29\.[A-Za-z0-9_-]{20,}/.test(text), `${f}: looks like an access token`);
  }
});
