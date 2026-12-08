import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync, statSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const read = (p) => readFileSync(join(ROOT, p), 'utf8');
const fb = JSON.parse(read('cloud/firebase.json'));

test('firebase.json names the WorldFS database, bucket and site explicitly, never a default', () => {
  assert.equal(fb.firestore.database, 'worldfs');
  assert.equal(fb.firestore.location, 'asia-south1');
  assert.equal(fb.storage.length, 1);
  assert.equal(fb.storage[0].bucket, 'omnicult-app-worldfs');
  assert.equal(fb.hosting.length, 1);
  assert.equal(fb.hosting[0].site, 'worldfs-qnx');
  assert.equal(fb.hosting[0].public, 'build');
  assert.ok(!/\(default\)|kalam|omnicult-app\.web\.app|omnicult-app-assets/.test(read('cloud/firebase.json')));
  assert.deepEqual(JSON.parse(read('cloud/.firebaserc')), { projects: { default: 'omnicult-app' } });
});

test('hosting headers: a CSP naming only self and the Google hosts the sign-in needs, nosniff, no-referrer', () => {
  const h = Object.fromEntries(fb.hosting[0].headers[0].headers.map((x) => [x.key, x.value]));
  assert.equal(h['X-Content-Type-Options'], 'nosniff');
  assert.equal(h['Referrer-Policy'], 'no-referrer');
  const csp = Object.fromEntries(h['Content-Security-Policy'].split(';').map((d) => d.trim().split(/\s+/)).map(([k, ...v]) => [k, v]));
  assert.deepEqual(csp['default-src'], ["'none'"]);
  assert.deepEqual(csp['script-src'], ["'self'", 'https://www.gstatic.com', 'https://apis.google.com']);
  assert.deepEqual(csp['connect-src'], ["'self'", 'https://firestore.googleapis.com', 'https://firebasestorage.googleapis.com',
    'https://identitytoolkit.googleapis.com', 'https://securetoken.googleapis.com']);
  assert.deepEqual(csp['frame-src'], ['https://omnicult-app.firebaseapp.com']);
  assert.deepEqual(csp['frame-ancestors'], ["'none'"]);
  assert.ok(!/unsafe-inline|unsafe-eval|\*/.test(h['Content-Security-Policy']));
});

test('rules: reads need a viewer entry (Firestore) or a verified sign-in (Storage); no client writes anywhere', () => {
  const fs = read('cloud/firestore.rules'), st = read('cloud/storage.rules');
  assert.match(fs, /exists\(\/databases\/\$\(database\)\/documents\/viewers\/\$\(request\.auth\.uid\)\)/);
  assert.match(fs, /request\.auth != null/);
  assert.match(fs, /match \/worlds\/\{world\}\/\{document=\*\*\} \{\s*allow read: if isViewer\(\);\s*allow write: if false;/);
  assert.match(fs, /match \/viewers\/\{uid\} \{\s*allow read, write: if false;/);
  assert.match(st, /match \/worlds\/\{world\}\/frames\/\{file\} \{\s*allow read: if request\.auth != null && request\.auth\.token\.email_verified == true;\s*allow write: if false;/);
  for (const [name, text] of [['firestore.rules', fs], ['storage.rules', st]]) {
    assert.ok(!/if\s+true/.test(text), `${name} must not contain "if true"`);
    assert.ok(!/allow\s+[a-z, ]*write\s*:\s*if\s+(?!false)/.test(text), `${name}: a write rule other than "if false"`);
    assert.match(text, /match \/\{other=\*\*\} \{\s*allow read, write: if false;/, `${name} ends with deny-all`);
  }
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
