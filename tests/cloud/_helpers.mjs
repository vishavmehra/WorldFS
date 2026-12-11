// Shared fixtures for the cloud tests. No network: every fetch goes to a stub router.
import { generateKeyPairSync } from 'node:crypto';
import { createRedactor } from '../../host/cloud/redact.mjs';
import { createTokenSource } from '../../host/cloud/token.mjs';
import { TUNABLES, createMirror } from '../../host/cloud/mirror.mjs';

const { privateKey } = generateKeyPairSync('rsa', { modulusLength: 2048, privateKeyEncoding: { type: 'pkcs8', format: 'pem' }, publicKeyEncoding: { type: 'spki', format: 'pem' } });
export const STUB_SA = { client_email: 'mirror@example.invalid', private_key: privateKey, private_key_id: 'stub-private-key-id-0001',
                         token_uri: 'https://oauth2.googleapis.com/token' };
export const STUB_TOKEN = 'stub-token-abcdef0123456789';           // no real token shape, so only registration can hide it
export const STUB_ENV_SECRET = 'stub-key-value-0123456789';
export const EMULATOR_BASE = 'http://127.0.0.1:8080/';
export const JPEG = (n = 40, fill = 1) => Buffer.concat([Buffer.from([0xff, 0xd8, 0xff, 0xe0]), Buffer.alloc(n, fill)]);

export function makeClock(start = 1_800_000_000_000) {
  let t = start;
  return { now: () => t, advance: (ms) => { t += ms; } };
}

export function bridgeState(over = {}) {
  return { offline: false, connected: true, clock: '10:00:00', mode: 'act', stop: 'clear', scene_age_s: 0.1, stale: false,
           stale_limit_s: 2, scene_objects: 3, arm: 'idle at home', loop: { hz: 1000, worst_us: 41, overruns: 0 }, queue: 0,
           tree: [{ path: 'shelf', name: 'shelf', depth: 0, kind: 'place', mass: null, state: null },
                  { path: 'shelf/gear', name: 'gear', depth: 1, kind: 'object', mass: '310 g', state: 'visible' }],
           last_event: '09:59:00 ok   mv a -> b   1.0 s   by tester', event: '09:59:30 appear shelf/gear', banner: null,
           processes: [{ name: 'tree', state: 'healthy' }], frame: { available: true, age_s: 0.1, source: 'simulated' }, ...over };
}

const res = (status, body = '', headers = {}) => new Response(typeof body === 'string' || Buffer.isBuffer(body) ? body : JSON.stringify(body), { status, headers });

// A router for everything the mirror can call. `w` is mutable: tests change w.state etc between ticks.
export function makeWorld() {
  const w = { state: bridgeState(), frame: null, calls: [], tokenCalls: 0, tokenReply: null, firestore: () => res(200, {}) };
  w.fetch = async (url, init = {}) => {
    const u = String(url);
    const body = init.body instanceof URLSearchParams ? init.body.toString() : init.body;
    w.calls.push({ method: init.method ?? 'GET', url: u, headers: init.headers ?? {}, body });
    if (u.startsWith(EMULATOR_BASE)) return w.firestore(w.calls.at(-1));
    if (u.startsWith('http://127.0.0.1:')) {
      if (u.endsWith('/api/state')) return w.state instanceof Response ? w.state : res(200, w.state);
      if (u.endsWith('/api/frame.jpg')) return w.frame ? res(200, w.frame, { 'content-type': 'image/jpeg' }) : res(404, 'no frame\n');
    }
    if (u === STUB_SA.token_uri) { w.tokenCalls += 1; return w.tokenReply?.() ?? res(200, { access_token: STUB_TOKEN, expires_in: 3600 }); }
    if (u.startsWith('https://firestore.googleapis.com/')) return w.firestore(w.calls.at(-1));
    throw new Error(`unexpected request to ${u}`);
  };
  w.cloud = () => w.calls.filter((c) => (c.url.startsWith(EMULATOR_BASE) || !c.url.startsWith('http://127.0.0.1:')) && c.url !== STUB_SA.token_uri);
  w.patches = () => w.cloud().filter((c) => c.method === 'PATCH' && c.url.includes('/documents/worlds/warehouse/state/latest'));
  w.framePatches = () => w.cloud().filter((c) => c.method === 'PATCH' && c.url.includes('/documents/worlds/warehouse/frame/latest'));
  w.commits = () => w.cloud().filter((c) => c.url.endsWith(':commit'));
  return w;
}
export { res };

export function newMirror({ config = {}, env = {}, dryRun = false, identity = { host: 'STUBHOST-9', user: 'stubuser9' } } = {}) {
  const w = makeWorld(), clock = makeClock(), logs = [];
  const fullEnv = { WFS_CLOUD_SA_FILE: 'stub/path/key.json', ...env };
  const redactor = createRedactor(fullEnv, (line) => logs.push(line));
  const tokenSource = createTokenSource({ env: fullEnv, fetch: w.fetch, now: clock.now, readFile: () => JSON.stringify(STUB_SA), redactor });
  const mirror = createMirror({ env: fullEnv, config: { ...TUNABLES, port: 8765, ...config }, now: clock.now, fetch: w.fetch, log: redactor.log,
                                redactor, tokenSource, identity, dryRun });
  return { w, clock, logs, mirror, redactor, tokenSource, env: fullEnv };
}

// Advance the stub clock then run one tick.
export async function tickAt(m, ms = 1000) { m.clock.advance(ms); return m.mirror.tick(); }
