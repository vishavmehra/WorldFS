#!/usr/bin/env node
// Deploy-time build of the public page into cloud/build/ (git-ignored).
//
//   WFS_CLOUD_WEB_ENV=<path of the env file holding EXPO_PUBLIC_FIREBASE_*> node host/cloud/build_web.mjs [--out DIR]
//
// The site is two pages. index.html is the landing page (host/cloud/web/index.html and site.css). It holds a frame
// onto live.html, which is the dashboard: style.css, app.js, common.js and fonts/*.woff2 are copied byte for byte
// (the page cannot load without them) and the dashboard's index.html becomes live.html with exactly one added
// line, the <script> tag for cloud.js, placed before app.js (nothing else can make the page load it). The last
// recorded run (host/cloud/web/recorded/, made by capture_recorded.mjs) is copied as it is. firebase-config.js is
// generated here from the env file and never committed.
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { CloudError, TARGETS, firestoreBase } from './rest.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
const ROOT = resolve(HERE, '..', '..');
const APP_TAG = '<script src="app.js" defer></script>';
const CLOUD_TAG = '<script src="cloud.js" defer></script>';
// Names in the env file -> keys the Firebase web SDK wants. Only these are copied out.
const WEB_KEYS = { apiKey: 'EXPO_PUBLIC_FIREBASE_API_KEY', authDomain: 'EXPO_PUBLIC_FIREBASE_AUTH_DOMAIN',
                   projectId: 'EXPO_PUBLIC_FIREBASE_PROJECT_ID', appId: 'EXPO_PUBLIC_FIREBASE_APP_ID',
                   messagingSenderId: 'EXPO_PUBLIC_FIREBASE_MESSAGING_SENDER_ID' };

export function parseEnv(text) {
  const out = {};
  for (const line of text.split(/\r?\n/)) {
    const m = /^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.*?)\s*$/.exec(line);
    if (m && !line.trimStart().startsWith('#')) out[m[1]] = m[2].replace(/^(["'])(.*)\1$/, '$2');
  }
  return out;
}

export function webConfig(env) {
  const missing = Object.values(WEB_KEYS).filter((n) => !env[n]);
  if (missing.length) throw new CloudError(`env file lacks: ${missing.join(', ')}`);
  const firebase = Object.fromEntries(Object.entries(WEB_KEYS).map(([k, n]) => [k, env[n]]));
  if (firebase.projectId !== TARGETS.project) throw new CloudError(`the env file is for another project (expected ${TARGETS.project})`);
  return { firebase, worldfs: { database: TARGETS.database, world: TARGETS.world } };
}

// Relative files the page names: src/href in index.html and url(...) in style.css (a leading ./ is ignored).
export function localRefs(html, css) {
  const found = new Set();
  const local = (raw) => {
    const r = raw.trim();
    if (r && !/^([a-z][a-z0-9+.-]*:|\/|#)/i.test(r) && !r.includes('?')) found.add(r.replace(/^\.\//, ''));
  };
  for (const m of html.matchAll(/\b(?:src|href)="([^"]*)"/g)) local(m[1]);
  for (const m of css.matchAll(/url\(\s*['"]?([^)'"]*)['"]?\s*\)/g)) local(m[1]);
  return [...found];
}

// A rehearsal build points the page at LOCAL emulators (Firestore host:port, Auth url), both loopback only.
// It carries no real web config and cannot be deployed to talk to the real project: the config names 127.0.0.1.
// `sdkBase` (optional) names a folder next to the page that stands in for the Firebase SDK, so the page's own logic can be
// rehearsed with no Java and no network. It is a plain relative folder name, and cloud.js only honours it beside `emulator`.
export function emulatorConfig({ firestore, sdkBase }) {
  if (!firestore) throw new CloudError('the Firestore emulator address must be a loopback host:port, for example 127.0.0.1:8080');
  const host = firestoreBase({ FIRESTORE_EMULATOR_HOST: firestore }).replace('http://', '');     // throws unless loopback host:port
  if (sdkBase !== undefined && !/^\.\/[A-Za-z0-9_-]+\/$/.test(sdkBase)) throw new CloudError('the stand-in SDK folder must look like ./name/ (relative, no dots)');
  const i = host.lastIndexOf(':');
  return { host: host.slice(0, i), port: Number(host.slice(i + 1)), ...(sdkBase && { sdkBase }) };
}
const EMULATOR_WEB = { apiKey: 'emulator-only-not-a-real-key', authDomain: 'localhost', projectId: TARGETS.project, appId: '1:0:web:emulator', messagingSenderId: '0' };

export function buildWeb({ outDir = join(ROOT, 'cloud', 'build'), envFile, dashDir = join(ROOT, 'host', 'dashboard'),
                           webDir = join(HERE, 'web'), emulator } = {}) {
  let config, sdkBase;
  if (emulator) {
    const e = emulatorConfig(emulator);
    sdkBase = e.sdkBase;
    config = { firebase: { ...EMULATOR_WEB }, worldfs: { database: TARGETS.database, world: TARGETS.world }, emulator: e };
  } else {
    if (!envFile) throw new CloudError('WFS_CLOUD_WEB_ENV (or --env-file) must name the env file with the web config');
    let envText;
    try { envText = readFileSync(envFile, 'utf8'); } catch { throw new CloudError('cannot read the env file named for the web config'); }
    config = webConfig(parseEnv(envText));
  }
  const html = readFileSync(join(dashDir, 'index.html'), 'utf8');
  if (html.split(APP_TAG).length !== 2) throw new CloudError(`index.html must contain ${APP_TAG} exactly once`);
  const landing = readFileSync(join(webDir, 'index.html'), 'utf8');
  const siteCss = readFileSync(join(webDir, 'site.css'), 'utf8');
  const recDir = join(webDir, 'recorded');
  const recorded = existsSync(recDir) ? readdirSync(recDir).filter((n) => n === 'state.json' || n === 'frame.jpg').map((n) => `recorded/${n}`) : [];
  // What the build copies. A page that names a file outside this list would load broken on the real site,
  // so the build stops here, before writing anything. The Content-Security-Policy stays the dashboard's own:
  // nothing is loosened to make a file load.
  const copy = ['style.css', 'app.js'];
  if (existsSync(join(dashDir, 'common.js'))) copy.push('common.js');
  if (existsSync(join(dashDir, 'fonts'))) copy.push(...readdirSync(join(dashDir, 'fonts')).filter((n) => n.endsWith('.woff2')).map((n) => `fonts/${n}`));
  const planned = new Set([...copy, ...recorded, 'index.html', 'live.html', 'site.css', 'cloud.js', 'firebase-config.js']);
  const missing = [...localRefs(html, readFileSync(join(dashDir, 'style.css'), 'utf8')), ...localRefs(landing, siteCss)].filter((r) => !planned.has(r));
  if (missing.length) throw new CloudError(`the page refers to files the build did not copy: ${missing.join(', ')}`);
  mkdirSync(outDir, { recursive: true });
  writeFileSync(join(outDir, 'live.html'), html.replace(APP_TAG, CLOUD_TAG + '\n' + APP_TAG));
  writeFileSync(join(outDir, 'index.html'), landing);
  copyFileSync(join(webDir, 'site.css'), join(outDir, 'site.css'));
  for (const rel of recorded) {
    mkdirSync(dirname(join(outDir, rel)), { recursive: true });
    copyFileSync(join(webDir, rel), join(outDir, rel));
  }
  for (const rel of copy) {
    mkdirSync(dirname(join(outDir, rel)), { recursive: true });
    copyFileSync(join(dashDir, rel), join(outDir, rel));
  }
  copyFileSync(join(webDir, 'cloud.js'), join(outDir, 'cloud.js'));
  writeFileSync(join(outDir, 'firebase-config.js'), `// generated by build_web.mjs; not committed\nexport default ${JSON.stringify(config, null, 2)};\n`);
  return outDir;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const a = process.argv.slice(2);
  const flag = (n) => (a.includes(n) ? a[a.indexOf(n) + 1] : undefined);
  try {
    const emulator = flag('--emulator-firestore') ? { firestore: flag('--emulator-firestore'), sdkBase: flag('--stand-in-sdk') } : undefined;
    const out = buildWeb({ envFile: flag('--env-file') ?? process.env.WFS_CLOUD_WEB_ENV, emulator, ...(flag('--out') && { outDir: resolve(flag('--out')) }) });
    console.log(`built ${out}${existsSync(join(out, 'firebase-config.js')) ? '' : ' (config missing)'}`);
    if (!existsSync(join(out, 'recorded', 'state.json'))) console.log('note: no recorded run in the build (run host/cloud/capture_recorded.mjs); offline, the page will say nothing is connected');
  } catch (e) { console.error(`build failed: ${e.message}`); process.exitCode = 2; }
}
