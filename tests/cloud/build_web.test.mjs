import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { buildWeb, localRefs, parseEnv, webConfig } from '../../host/cloud/build_web.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const DASH = join(ROOT, 'host', 'dashboard');
const WEB = join(ROOT, 'host', 'cloud', 'web');
// A small page folder for the tests that build from a made-up dashboard folder: the landing page, its stylesheet and cloud.js.
function miniWeb() {
  const web = mkdtempSync(join(tmpdir(), 'wfs-web-'));
  writeFileSync(join(web, 'index.html'), '<link rel="stylesheet" href="site.css">\n<iframe src="live.html"></iframe>\n');
  writeFileSync(join(web, 'site.css'), 'body { margin: 0; }');
  writeFileSync(join(web, 'cloud.js'), 'void 2;\n');
  return web;
}
const STUB = { apiKey: 'stub-web-api-value-1', authDomain: 'omnicult-app.firebaseapp.com', projectId: 'omnicult-app', appId: '1:123:web:stub',
               messagingSenderId: '123', androidAppId: '1:123:android:stub-not-wanted' };
// Built with join so no line looks like a key assignment to the secret scanner.
const envText = (o = STUB) => [['EXPO_PUBLIC_FIREBASE_API_KEY', o.apiKey], ['EXPO_PUBLIC_FIREBASE_AUTH_DOMAIN', o.authDomain],
  ['EXPO_PUBLIC_FIREBASE_PROJECT_ID', o.projectId], ['EXPO_PUBLIC_FIREBASE_APP_ID', o.appId], ['EXPO_PUBLIC_FIREBASE_MESSAGING_SENDER_ID', o.messagingSenderId],
  ['EXPO_PUBLIC_FIREBASE_ANDROID_APP_ID', o.androidAppId]].filter(([, v]) => v !== undefined).map((p) => p.join('=')).join('\n');

function build(text = envText()) {
  const dir = mkdtempSync(join(tmpdir(), 'wfs-build-'));
  const envFile = join(dir, 'web.env');
  writeFileSync(envFile, text);
  const outDir = join(dir, 'out');
  return { outDir, dir, run: () => buildWeb({ outDir, envFile }) };
}

test('the dashboard becomes live.html: its files are copied byte for byte and it gains exactly the cloud.js tag; index.html is the landing page', () => {
  const b = build(); b.run();
  for (const f of ['style.css', 'app.js', 'common.js']) assert.ok(readFileSync(join(b.outDir, f)).equals(readFileSync(join(DASH, f))), `${f} differs`);
  const src = readFileSync(join(DASH, 'index.html'), 'utf8'), out = readFileSync(join(b.outDir, 'live.html'), 'utf8');
  const tag = '<script src="cloud.js" defer></script>\n';
  assert.equal(out.split(tag).length, 2);
  assert.equal(out.replace(tag, ''), src, 'removing the one added line gives the source back');
  assert.ok(out.indexOf('cloud.js') < out.indexOf('app.js'), 'cloud.js loads first');
  assert.ok(readFileSync(join(b.outDir, 'cloud.js')).equals(readFileSync(join(WEB, 'cloud.js'))));
  assert.ok(readFileSync(join(b.outDir, 'index.html')).equals(readFileSync(join(WEB, 'index.html'))), 'the landing page is copied as it is');
  assert.ok(readFileSync(join(b.outDir, 'site.css')).equals(readFileSync(join(WEB, 'site.css'))));
  assert.ok(!readFileSync(join(b.outDir, 'index.html'), 'utf8').includes('cloud.js'), 'the landing page runs no script of ours');
  for (const f of ['state.json', 'frame.jpg']) assert.ok(readFileSync(join(b.outDir, 'recorded', f)).equals(readFileSync(join(WEB, 'recorded', f))), `recorded/${f}`);
});

test('firebase-config.js is generated from the env file: wanted keys only, the WorldFS database', async () => {
  const b = build(); b.run();
  const file = join(b.outDir, 'firebase-config.js');
  assert.ok(existsSync(file));
  const cfg = (await import(pathToFileURL(file).href)).default;
  assert.equal(cfg.firebase.apiKey, STUB.apiKey);
  assert.equal(cfg.firebase.appId, STUB.appId);
  assert.ok(!('storageBucket' in cfg.firebase), 'no Storage in the page');
  assert.deepEqual(cfg.worldfs, { database: 'worldfs', world: 'warehouse' });
  assert.ok(!readFileSync(file, 'utf8').includes('android'), 'unrelated env entries are not copied');
});

test('the build refuses a missing env file, missing names, or another project', () => {
  assert.throws(() => buildWeb({ outDir: join(tmpdir(), 'wfs-never'), envFile: undefined }), /WFS_CLOUD_WEB_ENV/);
  assert.throws(() => buildWeb({ outDir: join(tmpdir(), 'wfs-never'), envFile: join(tmpdir(), 'no-such-file.env') }), /cannot read the env file/);
  assert.throws(() => build(envText({ ...STUB, appId: undefined })).run(), /lacks: EXPO_PUBLIC_FIREBASE_APP_ID/);
  assert.throws(() => build(envText({ ...STUB, projectId: 'someone-else' })).run(), /another project/);
  try { build(envText({ ...STUB, projectId: 'someone-else' })).run(); } catch (e) { assert.ok(!e.message.includes(STUB.apiKey)); }
  assert.ok(!existsSync(join(tmpdir(), 'wfs-never')));
});

test('env parsing: quotes, comments, blank lines', () => {
  assert.deepEqual(parseEnv('# c\n\nA="x y"\r\nB=\'z\'\nC = 3 \n#D=4'), { A: 'x y', B: 'z', C: '3' });
  assert.equal(webConfig(parseEnv(envText())).firebase.messagingSenderId, '123');
});

test('git ignores the build folder, so the generated config can never be committed', () => {
  const r = spawnSync('git', ['check-ignore', '-q', 'cloud/build/firebase-config.js'], { cwd: ROOT });
  assert.equal(r.status, 0, 'cloud/build/ must be git-ignored');
});

test('cloud.js: SDK pinned to one version, only the worldfs database, no Storage, nothing written', () => {
  const js = readFileSync(join(ROOT, 'host', 'cloud', 'web', 'cloud.js'), 'utf8');
  const versions = new Set([...js.matchAll(/firebasejs\/([^/"']+)\//g)].map((m) => m[1]));
  assert.equal(versions.size, 1);
  assert.match([...versions][0], /^\d+\.\d+\.\d+$/);
  assert.ok(!/kalam|\(default\)/i.test(js));
  assert.ok(js.includes('api.getFirestore(app, cfg.worldfs.database)'));
  assert.ok(!/getStorage|firebase-storage|getBytes|firebasestorage/.test(js), 'the page does not use Storage');
  assert.ok(!/firebase-auth|getAuth|signIn|GoogleAuthProvider|onAuthStateChanged|identitytoolkit|securetoken/.test(js), 'nobody signs in: no Auth in the page');
  assert.ok(js.includes('recorded/state.json') && js.includes('recorded/frame.jpg'), 'the recorded run is the fallback');
  assert.match(js, /FRESH_MS = 60000/);
  assert.ok(!/\b(setDoc|addDoc|updateDoc|deleteDoc|writeBatch|uploadBytes|runTransaction)\b/.test(js), 'the page only reads');
  assert.ok(!/innerHTML|insertAdjacentHTML|document\.write|eval\(/.test(js), 'cloud strings go in with textContent');
});

test('serve_local sends the firebase.json headers and stays inside the build folder', async () => {
  const { makeServer } = await import('../../host/cloud/serve_local.mjs');
  const b = build(); b.run();
  const srv = makeServer({ dir: b.outDir }).listen(0, '127.0.0.1');
  await new Promise((r) => srv.once('listening', r));
  try {
    const base = `http://127.0.0.1:${srv.address().port}`;
    const home = await fetch(`${base}/`);
    assert.equal(home.status, 200);
    assert.match(home.headers.get('content-security-policy'), /^default-src 'none'; script-src 'self' https:\/\/www\.gstatic\.com/);
    assert.equal(home.headers.get('x-content-type-options'), 'nosniff');
    assert.match(await home.text(), /<iframe src="live\.html"/);
    const live = await fetch(`${base}/live.html`);
    assert.equal(live.status, 200);
    assert.match(await live.text(), /cloud\.js/);
    assert.equal((await fetch(`${base}/app.js`)).headers.get('content-type'), 'text/javascript; charset=utf-8');
    assert.equal((await fetch(`${base}/%2e%2e/%2e%2e/package.json`)).status, 404);
    assert.equal((await fetch(`${base}/..%2f..%2fREADME.md`)).status, 404);
    assert.equal((await fetch(`${base}/`, { method: 'POST' })).status, 404);
  } finally { srv.close(); }
});

test('SEC-37: common.js and fonts/*.woff2 are copied byte for byte; a file the page names but the build lacks fails the build', () => {
  const dash = mkdtempSync(join(tmpdir(), 'wfs-dash-'));
  const put = (rel, data) => { mkdirSync(dirname(join(dash, rel)), { recursive: true }); writeFileSync(join(dash, rel), data); };
  put('index.html', '<link rel="stylesheet" href="style.css">\n<script src="common.js" defer></script>\n<script src="app.js" defer></script>\n<a href="https://example.invalid/">x</a>\n');
  put('style.css', "@font-face { font-family: F; src: url('fonts/a.woff2') format('woff2'), url(data:font/woff2;base64,AAAA); }\nbody { background: url( ./fonts/b.woff2 ); }");
  put('app.js', 'void 0;\n'); put('common.js', 'void 1;\n');
  const woff = Buffer.from([0x77, 0x4f, 0x46, 0x32, 0, 1, 2, 3, 255, 254]);
  put('fonts/a.woff2', woff); put('fonts/b.woff2', woff); put('fonts/notes.txt', 'not a font');
  const b = build(), webDir = miniWeb();
  const outDir = buildWeb({ outDir: b.outDir, envFile: join(b.dir, 'web.env'), dashDir: dash, webDir });
  for (const f of ['common.js', 'style.css', 'app.js', 'fonts/a.woff2', 'fonts/b.woff2']) assert.ok(readFileSync(join(outDir, f)).equals(readFileSync(join(dash, f))), `${f} differs`);
  assert.ok(!existsSync(join(outDir, 'fonts', 'notes.txt')), 'only .woff2 files are copied');
  const html = readFileSync(join(outDir, 'live.html'), 'utf8');
  assert.ok(html.indexOf('common.js') < html.indexOf('cloud.js') && html.indexOf('cloud.js') < html.indexOf('app.js'), 'common.js, then cloud.js, then app.js');
  // a font the page names but is not there: the build stops instead of shipping a broken page
  rmSync(join(dash, 'fonts', 'b.woff2'));
  assert.throws(() => buildWeb({ outDir: b.outDir, envFile: join(b.dir, 'web.env'), dashDir: dash, webDir }), /did not copy: .*fonts\/b\.woff2/);
  rmSync(join(dash, 'common.js'));
  assert.throws(() => buildWeb({ outDir: b.outDir, envFile: join(b.dir, 'web.env'), dashDir: dash, webDir }), /did not copy: .*common\.js/);
  // the landing page is held to the same rule: a file it names that the build does not ship stops the build
  put('common.js', 'void 1;\n'); put('fonts/b.woff2', woff);
  writeFileSync(join(webDir, 'index.html'), '<img src="missing.png">');
  assert.throws(() => buildWeb({ outDir: b.outDir, envFile: join(b.dir, 'web.env'), dashDir: dash, webDir }), /did not copy: .*missing\.png/);
  assert.deepEqual(localRefs('<script src="x/y.js"></script><img src="/abs.png"><a href="#top"><a href="http://h/z"><script src="q.js?v=1">', 'a{b:url("data:x")}'), ['x/y.js']);
});

test('SEC-37: a built page with fonts is served with font-src \'self\' and nothing broader; no unsafe-*, no wildcard, no data:', async () => {
  const { makeServer } = await import('../../host/cloud/serve_local.mjs');
  const dash = mkdtempSync(join(tmpdir(), 'wfs-dash-'));
  const put = (rel, data) => { mkdirSync(dirname(join(dash, rel)), { recursive: true }); writeFileSync(join(dash, rel), data); };
  put('index.html', '<link rel="stylesheet" href="style.css">\n<script src="app.js" defer></script>\n');
  put('style.css', "@font-face { font-family: F; src: url('fonts/a.woff2') format('woff2'); }");
  put('app.js', 'void 0;\n');
  const woff = Buffer.from([0x77, 0x4f, 0x46, 0x32, 0, 1, 2, 3]);
  put('fonts/a.woff2', woff);
  const b = build();
  const outDir = buildWeb({ outDir: b.outDir, envFile: join(b.dir, 'web.env'), dashDir: dash, webDir: miniWeb() });
  const parse = (v) => Object.fromEntries(v.split(';').map((d) => d.trim().split(/\s+/)).map(([k, ...x]) => [k, x]));
  for (const connect of [[], ['http://127.0.0.1:8080']]) {                       // the deployed headers, and a rehearsal's
    const srv = makeServer({ dir: outDir, connect }).listen(0, '127.0.0.1');
    await new Promise((r) => srv.once('listening', r));
    try {
      const base = `http://127.0.0.1:${srv.address().port}`;
      const font = await fetch(`${base}/fonts/a.woff2`);
      assert.equal(font.status, 200);
      assert.equal(font.headers.get('content-type'), 'font/woff2');
      assert.ok(Buffer.from(await font.arrayBuffer()).equals(woff));
      for (const res of [font, await fetch(`${base}/`)]) {
        const csp = res.headers.get('content-security-policy');
        assert.deepEqual(parse(csp)['font-src'], ["'self'"], csp);             // exactly self: no host, no data:, no https:
        assert.match(csp, /^default-src 'none'/);
        assert.ok(!/unsafe-|\*|data:/.test(csp), csp);                          // img-src's blob: is the camera frame; nothing else is loosened
      }
    } finally { srv.close(); }
  }
});

test('a rehearsal build points the page at loopback emulators only; a deploy build never carries an emulator entry', async () => {
  const b = build();
  const out = buildWeb({ outDir: b.outDir, emulator: { firestore: '127.0.0.1:8080' } });   // no env file needed
  const rehearsal = (await import(pathToFileURL(join(out, 'firebase-config.js')).href + '?r')).default;
  assert.deepEqual(rehearsal.emulator, { host: '127.0.0.1', port: 8080 });
  const stand = buildWeb({ outDir: b.outDir, emulator: { firestore: '127.0.0.1:1', sdkBase: './stand-in/' } });
  assert.equal((await import(pathToFileURL(join(stand, 'firebase-config.js')).href + '?s')).default.emulator.sdkBase, './stand-in/');
  assert.equal(rehearsal.firebase.projectId, 'omnicult-app');
  assert.ok(!/AIza/.test(readFileSync(join(out, 'firebase-config.js'), 'utf8')), 'no real web key in a rehearsal build');
  for (const bad of [{ firestore: 'evil.example:8080' }, { firestore: '127.0.0.1.evil.example:8080' }, { firestore: 'https://evil.example' }, {}]) {
    assert.throws(() => buildWeb({ outDir: b.outDir, emulator: bad }), /loopback|must be/, JSON.stringify(bad));
  }
  for (const sdkBase of ['https://evil.example/', '../up/', './a.b/', '/abs/', './two/levels/']) {
    assert.throws(() => buildWeb({ outDir: b.outDir, emulator: { firestore: '127.0.0.1:8080', sdkBase } }), /stand-in SDK folder/, sdkBase);
  }
  const prod = build(); prod.run();
  const deployed = readFileSync(join(prod.outDir, 'firebase-config.js'), 'utf8');
  assert.ok(!('emulator' in (await import(pathToFileURL(join(prod.outDir, 'firebase-config.js')).href)).default));
  assert.ok(!/emulator|sdkBase/.test(deployed), 'a deploy build names neither an emulator nor a stand-in SDK');
});

import { makeServer } from '../../host/cloud/serve_local.mjs';

test('serve_local: extra connect origins are for loopback http only, and only widen connect-src', async () => {
  const dir = mkdtempSync(join(tmpdir(), 'wfs-serve-'));
  writeFileSync(join(dir, 'index.html'), 'x');
  assert.throws(() => makeServer({ dir, connect: ['https://evil.example'] }), /loopback/);
  const plain = makeServer({ dir }), wide = makeServer({ dir, connect: ['http://127.0.0.1:8080'] });
  const csp = async (srv) => { await new Promise((r) => srv.listen(0, '127.0.0.1', r)); const r = await fetch(`http://127.0.0.1:${srv.address().port}/`); srv.close(); return r.headers.get('content-security-policy'); };
  const a = await csp(plain), c = await csp(wide);
  assert.ok(!a.includes('127.0.0.1:8080'));
  assert.equal(c.split(' http://127.0.0.1:8080').join(''), a, 'only connect-src changed');
});
