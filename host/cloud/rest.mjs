// The only place that knows the WorldFS cloud targets and how to talk to Google's REST APIs.
// The targets are constants on purpose: nothing here can be pointed at another database by an
// environment variable. The project is shared with live apps (database `kalam` and others); a
// typo must not be able to reach them. The one switch, FIRESTORE_EMULATOR_HOST, only accepts a
// loopback address and sends the traffic to a local emulator, never to another cloud server.

export const TARGETS = Object.freeze({
  project: 'omnicult-app',
  database: 'worldfs',
  site: 'worldfs-qnx',
  world: 'warehouse',
});

export class CloudError extends Error {
  constructor(message, status = 0, fatal = false) { super(message); this.name = 'CloudError'; this.status = status; this.fatal = fatal; }
}

const DB = `projects/${TARGETS.project}/databases/${TARGETS.database}`;
const REL = /^[A-Za-z0-9_-]+(\/[A-Za-z0-9_-]+)*$/;

export function docPath(rel) {
  if (!REL.test(rel)) throw new CloudError(`bad document path: ${String(rel).slice(0, 60)}`);
  return `${DB}/documents/${rel}`;
}
const REAL_BASE = 'https://firestore.googleapis.com';
export const docUrl = (rel, base = REAL_BASE) => `${base}/v1/${docPath(rel)}`;
export const commitUrl = (base = REAL_BASE) => `${base}/v1/${DB}/documents:commit`;

// Rehearsal against the local Firestore emulator (the Firebase tools set this variable themselves).
export const isEmulator = (env = process.env) => !!env.FIRESTORE_EMULATOR_HOST;
export function firestoreBase(env = process.env) {
  const host = env.FIRESTORE_EMULATOR_HOST;
  if (!host) return REAL_BASE;
  if (!/^(127\.0\.0\.1|localhost|\[::1\]):\d{1,5}$/.test(host)) throw new CloudError('FIRESTORE_EMULATOR_HOST must be a loopback host:port, for example 127.0.0.1:8080', 0, true);
  return `http://${host}`;
}

// ---- Firestore value encoding ------------------------------------------------------------
export function encodeValue(v, depth = 0) {
  if (depth > 18) throw new CloudError('state is nested too deeply for Firestore');
  if (v === null || v === undefined) return { nullValue: null };
  switch (typeof v) {
    case 'boolean': return { booleanValue: v };
    case 'string': return { stringValue: v };
    case 'number':
      if (!Number.isFinite(v)) return { nullValue: null };
      return Number.isSafeInteger(v) ? { integerValue: String(v) } : { doubleValue: v };
    case 'object':
      if (Array.isArray(v)) {
        // Firestore refuses an array directly inside an array: keep the inner one as JSON text.
        return { arrayValue: { values: v.map((x) => (Array.isArray(x) ? { stringValue: JSON.stringify(x) } : encodeValue(x, depth + 1))) } };
      }
      return { mapValue: { fields: encodeFields(v, depth + 1) } };
    default: throw new CloudError(`cannot encode a ${typeof v}`);
  }
}

export function encodeFields(obj, depth = 0) {
  const fields = {};
  for (const [k, v] of Object.entries(obj)) {
    if (k === '' || /^__.*__$/.test(k)) throw new CloudError(`field name not allowed: ${k.slice(0, 40)}`);
    fields[k] = encodeValue(v, depth);
  }
  return fields;
}

// ---- one HTTP call -------------------------------------------------------------------------
// Never throws: a network failure comes back as status 0, so callers have one shape to handle.
export async function call({ fetch, token, method, url, json, body, contentType, timeoutMs = 10000, maxText = 4000 }) {
  const headers = { authorization: `Bearer ${token}` };
  let payload = body;
  if (json !== undefined) { payload = JSON.stringify(json); headers['content-type'] = 'application/json'; }
  else if (contentType) headers['content-type'] = contentType;
  try {
    const r = await fetch(url, { method, headers, body: payload, signal: AbortSignal.timeout(timeoutMs) });
    const text = (await r.text()).slice(0, maxText);
    const ra = Number(r.headers.get('retry-after'));
    return { ok: r.ok, status: r.status, text, retryAfterMs: ra > 0 ? ra * 1000 : 0 };
  } catch (e) {
    return { ok: false, status: 0, text: '', error: e.name === 'TimeoutError' ? 'timed out' : e.message, retryAfterMs: 0 };
  }
}

// A short, log-safe description of a failed call (callers still pass it through the redactor).
// `redact` runs on the whole text BEFORE it is cut, so a secret split by the cut is still found.
export function errorSummary(res, redact = (s) => s) {
  if (res.status === 0) return `network error: ${redact(String(res.error ?? 'unknown')).slice(0, 200)}`;
  let detail = '';
  try { const j = JSON.parse(res.text); detail = j.error?.message ?? j.error?.status ?? ''; } catch { /* not JSON */ }
  return `HTTP ${res.status}${detail ? `: ${redact(String(detail)).replace(/\s+/g, ' ').slice(0, 160)}` : ''}`;
}
