#!/usr/bin/env node
// One-way, read-only cloud mirror of the WorldFS dashboard. Host side only.
//
//   node host/cloud/mirror.mjs [--dry-run] [--once]
//
// It polls the local dashboard bridge (127.0.0.1 only) and copies what it says into Firestore,
// database `worldfs`: the state, the event lines and, every few seconds, one camera frame (as a
// base64 doc, so the same viewer rule guards it). The files under /world stay the only source
// of truth; nothing is read back from the cloud and nothing on the QNX side knows this exists
// (decision D-101). Node built-ins only.
// Needs WFS_CLOUD_SA_FILE (path of the service account key) unless --dry-run. With
// FIRESTORE_EMULATOR_HOST set it talks to a local Firestore emulator instead and needs no key.
import { createHash } from 'node:crypto';
import os from 'node:os';
import { pathToFileURL } from 'node:url';
import { createRedactor } from './redact.mjs';
import { createTokenSource } from './token.mjs';
import { TARGETS, CloudError, call, commitUrl, docPath, docUrl, encodeFields, errorSummary, firestoreBase, isEmulator } from './rest.mjs';

// ---- tunables: host side, so they live here and not in qnx/common/config.h -----------------
export const TUNABLES = Object.freeze({
  POLL_S: 1,                       // bridge poll period (1 Hz)
  MAX_WRITES_PER_S: 2,             // sliding one-second cap over every Firestore write (state, each event, frame)
  MAX_DOC_BYTES: 900 * 1024,       // do not write a state doc larger than this; Firestore's own limit is 1 MiB
  MAX_FRAME_BYTES: 600 * 1024,     // largest camera JPEG sent; base64 adds a third, and the frame doc must stay under MAX_DOC_BYTES
  MAX_BRIDGE_JSON_BYTES: 2 * 1024 * 1024, // ignore a bridge reply larger than this
  FRAME_PERIOD_S: 5,               // send a camera frame this often (env WFS_CLOUD_FRAME_PERIOD_S)
  HEARTBEAT_S: 10,                 // rewrite an unchanged state doc this often so viewers can tell quiet from dead
  MAX_EVENT_QUEUE: 200,            // event lines waiting for a write; the oldest are dropped past this
  MAX_EVENT_DOCS: 500,             // event docs form a ring of this size (id = seq mod this), so no more than this many ever exist
  MAX_STRING_CHARS: 400,           // longest string sent in any field
  BACKOFF_BASE_S: 2,               // first wait after a 429 or 5xx; doubles each failure
  BACKOFF_MAX_S: 60,               // longest wait
  HTTP_TIMEOUT_MS: 5000,           // bridge and cloud calls
});

const WORLD = `worlds/${TARGETS.world}`;
const STATE_DOC = `${WORLD}/state/latest`;
const FRAME_DOC = `${WORLD}/frame/latest`;
// The fields the bridge sends today (bridge.py Dashboard.state). Anything else is dropped.
// `source` says what the page is reading (live QNX guest, recorded, none) and `status_text` is the guest's own
// status text; both are cleaned text from the bridge and pass the same scrubber as everything else.
const ALLOWED = ['offline', 'source', 'status_text', 'connected', 'clock', 'mode', 'stop', 'scene_age_s', 'stale', 'stale_limit_s',
  'scene_objects', 'arm', 'loop', 'queue', 'tree', 'last_event', 'event', 'banner', 'log', 'note', 'timing', 'why', 'lost_s',
  'measured', 'move_s', 'processes', 'frame'];
// Of `source` only what the page shows leaves the machine: the kind, the label and the guest's own system line.
// The peer address and the connection problem text stay here.
const SOURCE_KEEP = ['kind', 'label', 'system'];
// These change every poll without the world changing, so they do not count as a change.
const VOLATILE = [['clock'], ['scene_age_s'], ['frame', 'age_s'], ['banner', 'age_s']];

export function configFromEnv(env = process.env) {
  const num = (name, dflt, min, max) => {
    if (env[name] === undefined || env[name] === '') return dflt;
    const n = Number(env[name]);
    if (!Number.isFinite(n) || n < min || n > max) throw new CloudError(`${name} must be a number from ${min} to ${max}`);
    return n;
  };
  return { ...TUNABLES, port: Math.trunc(num('WFS_DASH_PORT', 8765, 1, 65535)),
           FRAME_PERIOD_S: num('WFS_CLOUD_FRAME_PERIOD_S', TUNABLES.FRAME_PERIOD_S, 1, 3600) };
}

// ---- pure helpers (tested directly) ------------------------------------------------------------
export function createLimiter(maxPerS) {
  let stamps = [];
  const live = (t) => (stamps = stamps.filter((s) => s > t - 1000));
  return { room: (t) => Math.max(0, maxPerS - live(t).length), take: (t) => { live(t).push(t); } };
}

export function localIdentity() {
  let user = '';
  try { user = os.userInfo().username; } catch { /* no passwd entry: nothing to hide */ }
  return { host: os.hostname(), user };
}

// Strings from the bridge are already clean text. This removes what must not leave the machine:
// the local host and user names, and any absolute path that is not under /world.
// A path-like token is anything that holds a backslash (Windows and UNC paths), starts with a drive
// letter, holds a doubled slash (UNC, URLs) or a ".." segment, or starts with a slash. Only
// /world and clean names under it pass; every other one becomes <path>. Relative names such as
// shelf/gear are the tree's own and stay.
const WORLD_PATH = /^\/world(?:\/(?!\.{1,2}(?:\/|$))[\w.@+-]+)*\/?$/;
const PATH_TOKEN = /[^\s"'<>|()[\]=,;]+/g;
function cleanPathToken(tok) {
  const core = tok.replace(/[.:!?]+$/, '');                           // sentence punctuation is not part of the path
  const pathLike = core.includes('\\') || /^[A-Za-z]:[\\/]/.test(core) || core.includes('//')
    || (core.includes('/') && /(^|\/)\.\.(\/|$)/.test(core))
    || (core.startsWith('/') && core.length > 1 && !WORLD_PATH.test(core));
  return pathLike ? `<path>${tok.slice(core.length)}` : tok;
}

export function makeScrubber({ host = '', user = '' } = {}, maxChars = TUNABLES.MAX_STRING_CHARS) {
  const esc = (s) => s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const names = [host, user].filter((n) => n && n.length >= 3).map((n) => new RegExp(`(?<![A-Za-z0-9])${esc(n)}(?![A-Za-z0-9])`, 'gi'));
  const str = (s) => {
    let out = s.slice(0, maxChars).replace(PATH_TOKEN, cleanPathToken);
    for (const re of names) out = out.replace(re, '<redacted>');
    return out;
  };
  const walk = (v, depth) => {
    if (typeof v === 'string') return str(v);
    if (v === null || typeof v !== 'object') return v;
    if (depth > 6) return null;
    if (Array.isArray(v)) return v.map((x) => walk(x, depth + 1));
    return Object.fromEntries(Object.entries(v).map(([k, x]) => [str(k), walk(x, depth + 1)]));   // keys are text too
  };
  return (v) => walk(v, 0);
}

export function sanitizeState(raw, scrub, onUnknown = () => {}) {
  if (raw === null || typeof raw !== 'object' || Array.isArray(raw)) throw new CloudError('bridge state is not an object');
  const out = {};
  for (const k of Object.keys(raw)) {
    if (!ALLOWED.includes(k)) { onUnknown(k); continue; }
    const v = k === 'source' && raw[k] && typeof raw[k] === 'object' && !Array.isArray(raw[k])
      ? Object.fromEntries(SOURCE_KEEP.filter((f) => f in raw[k]).map((f) => [f, raw[k][f]])) : raw[k];
    out[k] = scrub(v);
  }
  return out;
}

export function stableKey(state) {
  const copy = structuredClone(state);
  for (const path of VOLATILE) {
    let o = copy;
    for (const p of path.slice(0, -1)) o = o?.[p];
    if (o && typeof o === 'object') delete o[path.at(-1)];
  }
  return JSON.stringify(copy);
}

const isJpeg = (b) => b.length > 3 && b[0] === 0xff && b[1] === 0xd8 && b[2] === 0xff;

// ---- the mirror -----------------------------------------------------------------------------------
export function createMirror(o = {}) {
  const env = o.env ?? process.env;
  const cfg = o.config ?? configFromEnv(env);
  const now = o.now ?? Date.now;
  const fetchFn = o.fetch ?? globalThis.fetch;
  const redactor = o.redactor ?? createRedactor(env);
  const log = o.log ?? redactor.log;
  const dryRun = !!o.dryRun;
  const tokens = dryRun ? null : (o.tokenSource ?? createTokenSource({ env, fetch: fetchFn, now, redactor }));
  const scrub = makeScrubber(o.identity ?? localIdentity(), cfg.MAX_STRING_CHARS);
  const limiter = createLimiter(cfg.MAX_WRITES_PER_S);
  const base = firestoreBase(env);                                   // the real API, or a loopback emulator
  const st = { lastKey: null, lastStateAt: -Infinity, seq: 0, queue: [], event: undefined, audit: undefined,
               pendingFrame: null, frameDueAt: 0, frameHash: null, failures: 0,
               backoffUntil: 0, got401: false, stopped: null, bridgeUp: null, tooBig: false, said: new Set() };
  const done = (msg) => { if (!dryRun) log(msg); };                  // a dry run already said "would ..."
  const once = (key, msg) => { if (!st.said.has(key)) { st.said.add(key); log(msg); } };

  function stop(reason) {
    st.stopped = reason;
    log(`mirror stopped: ${reason}. Nothing more will be written until it is started again.`);
  }

  async function bridgeGet(path, maxBytes) {
    try {
      const r = await fetchFn(`http://127.0.0.1:${cfg.port}${path}`, { signal: AbortSignal.timeout(cfg.HTTP_TIMEOUT_MS) });
      if (r.status === 404) return { status: 404 };
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      const buf = Buffer.from(await r.arrayBuffer());
      if (st.bridgeUp === false) log('bridge is back');
      st.bridgeUp = true;
      return buf.length > maxBytes ? { status: 413 } : { status: 200, buf };
    } catch (e) {
      if (st.bridgeUp !== false) log(`bridge not reachable on port ${cfg.port}: ${e.message}`);
      st.bridgeUp = false;
      return null;
    }
  }

  // One cloud write. In dry-run nothing is sent: it says what it would send and pretends success.
  async function send(label, size, req) {
    limiter.take(now());
    if (dryRun) { log(`dry-run: would ${label} (${size} B)`); return { ok: true, status: 200, text: '', retryAfterMs: 0 }; }
    let token;
    try { token = await tokens.get(); } catch (e) { return { ok: false, status: e.status ?? 0, text: '', error: e.message, retryAfterMs: 0, fromToken: true, fatal: !!e.fatal }; }
    return call({ fetch: fetchFn, token, timeoutMs: cfg.HTTP_TIMEOUT_MS, ...req });
  }

  // Decide what a result means. 'ok' | 'retry' (try again later) | 'stop'.
  function outcome(res, what) {
    if (res.ok) { st.failures = 0; st.got401 = false; return 'ok'; }
    const s = res.status, why = res.error && res.fromToken ? res.error : errorSummary(res, redactor.redact);
    if (res.fromToken && (res.fatal || [400, 401, 403].includes(s))) { stop(`${what}: ${why}${res.fatal ? '' : '. The service account key was rejected'}`); return 'stop'; }
    if (s === 401 && !st.got401) { st.got401 = true; tokens?.invalidate(); log(`${what}: HTTP 401, fetching a fresh token and trying again`); return 'retry'; }
    if (s === 401) { stop(`${what}: ${why}. The access token was rejected twice`); return 'stop'; }
    if (s === 403) { stop(`${what}: ${why}. The service account is not allowed to do this, or a rule denies it`); return 'stop'; }
    if (s === 404) { stop(`${what}: ${why}. The database does not exist yet; the mirror creates nothing`); return 'stop'; }
    st.failures += 1;
    const wait = Math.max(res.retryAfterMs, Math.min(cfg.BACKOFF_MAX_S, cfg.BACKOFF_BASE_S * 2 ** (st.failures - 1)) * 1000);
    st.backoffUntil = now() + wait;
    log(`${what}: ${why}; waiting ${Math.round(wait / 100) / 10} s before the next write`);
    return 'retry';
  }

  function collectEvents(state, t) {
    const lines = [['event', state.event], ['audit', state.last_event]];
    for (const [src, line] of lines) {
      const prev = st[src];
      st[src] = line;
      if (prev === undefined || !line || line === prev) continue;       // first look is only a baseline
      st.queue.push({ src, line, at_ms: t });
    }
    if (st.queue.length > cfg.MAX_EVENT_QUEUE) {
      const drop = st.queue.length - cfg.MAX_EVENT_QUEUE;
      st.queue.splice(0, drop);
      log(`event queue is full: dropped the ${drop} oldest line(s)`);
    }
  }

  // A frame leaves this machine only while the state from the same poll says it is a simulated camera
  // (frame.source === 'simulated'). A missing or any other value fails closed: real desk frames never go.
  async function fetchFrame(t, state) {
    if (state.frame?.source !== 'simulated') {
      st.pendingFrame = null;                                           // one fetched earlier must not go out now
      once('framesrc', `camera frame not sent: the bridge state does not say frame.source is "simulated" (it says ${JSON.stringify(state.frame?.source ?? null)}). Real-camera frames never leave this machine`);
      return;
    }
    const r = await bridgeGet('/api/frame.jpg', cfg.MAX_FRAME_BYTES);
    st.frameDueAt = t + cfg.FRAME_PERIOD_S * 1000;
    if (r?.status === 413) once('bigframe', `camera frame is over the ${cfg.MAX_FRAME_BYTES} B cap: not sent`);
    if (!r || r.status !== 200) return;
    if (!isJpeg(r.buf)) { once('notjpeg', 'bridge frame is not a JPEG: not sent'); return; }
    const b64 = r.buf.toString('base64');
    if (b64.length > cfg.MAX_DOC_BYTES - 1024) { once('bigframe', `camera frame is too big for one doc (${b64.length} B as base64): not sent`); return; }
    const hash = createHash('sha256').update(r.buf).digest('hex');
    if (hash !== st.frameHash) st.pendingFrame = { b64, bytes: r.buf.length, hash };
  }

  async function writeFrame(t) {
    const f = st.pendingFrame;
    const size = f.b64.length;
    const res = await send(`PATCH ${FRAME_DOC}`, size,
      { method: 'PATCH', url: docUrl(FRAME_DOC, base), json: { fields: encodeFields({ b64: f.b64, bytes: f.bytes, at_ms: t }) } });
    const r = outcome(res, 'frame write');
    if (r === 'ok') { st.pendingFrame = null; st.frameHash = f.hash; done(`frame written (${f.bytes} B)`); }
    return r;
  }

  async function writeEvents(n, t) {
    const batch = st.queue.slice(0, n);
    const writes = batch.map((e) => {
      st.seq = Math.max(st.seq + 1, Math.floor(t / 1000));              // rises across restarts too
      const slot = String(st.seq % cfg.MAX_EVENT_DOCS).padStart(String(cfg.MAX_EVENT_DOCS - 1).length, '0');   // a ring: the oldest doc is overwritten
      return { update: { name: docPath(`${WORLD}/events/${slot}`),
                         fields: encodeFields({ seq: st.seq, src: e.src, line: e.line, at_ms: e.at_ms }) } };
    });
    const size = Buffer.byteLength(JSON.stringify(writes));
    for (let i = 1; i < writes.length; i += 1) limiter.take(now());       // the first is counted in send()
    const res = await send(`commit ${batch.length} event doc(s) under ${WORLD}/events`, size,
      { method: 'POST', url: commitUrl(base), json: { writes } });
    const r = outcome(res, 'event write');
    if (r === 'ok') { st.queue.splice(0, batch.length); done(`${batch.length} event(s) written`); }
    return r;
  }

  async function writeState(doc, key, t, size) {
    const res = await send(`PATCH ${STATE_DOC}`, size, { method: 'PATCH', url: docUrl(STATE_DOC, base), json: { fields: encodeFields(doc) } });
    const r = outcome(res, 'state write');
    if (r === 'ok') { st.lastKey = key; st.lastStateAt = t; done(`state written (${size} B)`); }
    return r;
  }

  // One pass: read the bridge, then write what changed, within the write budget.
  async function tick() {
    if (st.stopped) return { stopped: st.stopped };
    const t = now();
    const sres = await bridgeGet('/api/state', cfg.MAX_BRIDGE_JSON_BYTES);
    if (sres?.status === 413) once('bigstate', `bridge reply is over the ${cfg.MAX_BRIDGE_JSON_BYTES} B cap: ignored`);
    if (!sres || sres.status !== 200) return { bridge: false };
    let state;
    try {
      state = sanitizeState(JSON.parse(sres.buf.toString('utf8')), scrub, (k) => once(`unk:${k}`, `ignoring a bridge field this mirror does not know: ${k.slice(0, 40)}`));
    } catch (e) { once('badstate', `bridge state not usable: ${e.message}`); return { bridge: false }; }
    collectEvents(state, t);
    if (t < st.backoffUntil) return { backoff: true };
    if (state.frame?.source !== 'simulated') st.pendingFrame = null;
    if (!st.pendingFrame && t >= st.frameDueAt) await fetchFrame(t, state);

    const key = stableKey(state);
    const doc = { ...state, mirror: { v: 1, at_ms: t, heartbeat_s: cfg.HEARTBEAT_S } };
    const size = Buffer.byteLength(JSON.stringify(doc));
    let wantState = key !== st.lastKey || t - st.lastStateAt >= cfg.HEARTBEAT_S * 1000;
    if (wantState && size > cfg.MAX_DOC_BYTES) {
      if (!st.tooBig) log(`state doc is ${size} B, over the ${cfg.MAX_DOC_BYTES} B cap: not written`);
      st.tooBig = true;
      wantState = false;
    } else if (size <= cfg.MAX_DOC_BYTES) st.tooBig = false;

    // Budget, most important first: the state, then the frame, then queued events.
    let room = limiter.room(t);
    const doState = wantState && room > 0;
    if (doState) room -= 1;
    const doFrame = !!st.pendingFrame && room > 0;
    if (doFrame) room -= 1;
    const nEvents = Math.min(room, st.queue.length);
    if (doState && (await writeState(doc, key, t, size)) !== 'ok') return { failed: true };
    if (doFrame && (await writeFrame(t)) !== 'ok') return { failed: true };
    if (nEvents > 0 && (await writeEvents(nEvents, t)) !== 'ok') return { failed: true };
    return { state: doState, frame: doFrame, events: nEvents };
  }

  async function run({ once: single = false, signal } = {}) {
    const sleep = o.sleep ?? ((ms) => new Promise((resolve) => { const id = setTimeout(resolve, ms); signal?.addEventListener('abort', () => { clearTimeout(id); resolve(); }, { once: true }); }));
    while (!st.stopped && !signal?.aborted) {
      const t0 = now();
      try { await tick(); } catch (e) { once(`tick:${e.message}`, `poll failed, will try again: ${e.message}`); }
      if (single) break;
      await sleep(Math.max(0, cfg.POLL_S * 1000 - (now() - t0)));
    }
  }

  return { tick, run, stopped: () => st.stopped, state: st };
}

// ---- command line --------------------------------------------------------------------------------
export async function main(argv = process.argv.slice(2), env = process.env) {
  const known = new Set(['--dry-run', '--once', '--help']);
  const bad = argv.filter((a) => !known.has(a));
  if (bad.length || argv.includes('--help')) {
    console.error('usage: node host/cloud/mirror.mjs [--dry-run] [--once]\n  --dry-run  print what would be written; write nothing, need no key\n  --once     one poll, then exit');
    return bad.length ? 64 : 0;
  }
  const redactor = createRedactor(env);
  let m;
  try { m = createMirror({ env, redactor, dryRun: argv.includes('--dry-run') }); } catch (e) { redactor.log(`cannot start: ${e.message}`); return 64; }
  const ac = new AbortController();
  for (const sig of ['SIGINT', 'SIGTERM']) process.on(sig, () => ac.abort());
  redactor.log(`mirroring http://127.0.0.1:${configFromEnv(env).port} to ${isEmulator(env) ? `the LOCAL EMULATOR at ${env.FIRESTORE_EMULATOR_HOST} (nothing reaches the cloud)` : `${TARGETS.project} / database ${TARGETS.database}`}${argv.includes('--dry-run') ? ' (dry run)' : ''}`);
  await m.run({ once: argv.includes('--once'), signal: ac.signal });
  return m.stopped() ? 2 : 0;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  main().then((code) => { process.exitCode = code; });
}
