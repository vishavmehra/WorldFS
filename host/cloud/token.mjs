// Service account key file -> OAuth access token, using Node built-ins only.
// The key is read by path from the environment variable WFS_CLOUD_SA_FILE. Neither the key nor
// a token is ever logged: both are registered with the redactor the moment they are known.
// With FIRESTORE_EMULATOR_HOST set (a local rehearsal) no key is read and the emulator's own
// admin token is used, so a rehearsal cannot touch the real project or the key file.
import { readFileSync } from 'node:fs';
import { createSign } from 'node:crypto';
import { CloudError, isEmulator } from './rest.mjs';

export const SCOPES = ['https://www.googleapis.com/auth/datastore'];   // least privilege: Firestore only
const EMULATOR_ADMIN_TOKEN = 'owner';                                   // what the Firestore emulator treats as admin
const ADMIN_SA_PREFIX = 'firebase-adminsdk-';
const REFRESH_EARLY_MS = 5 * 60 * 1000;       // renew when fewer than five minutes are left
const JWT_LIFETIME_S = 3600;

export function createTokenSource({ env = process.env, fetch = globalThis.fetch, now = Date.now,
                                    readFile = readFileSync, redactor, scopes = SCOPES, timeoutMs = 10000 }) {
  let key = null, cached = null, inflight = null;

  function loadKey() {
    if (key) return key;
    const path = env.WFS_CLOUD_SA_FILE;
    if (!path) throw new CloudError('WFS_CLOUD_SA_FILE is not set: it must hold the path of the service account key file', 0, true);
    let sa;
    try { sa = JSON.parse(readFile(path, 'utf8')); } catch { throw new CloudError('cannot read or parse the key file named by WFS_CLOUD_SA_FILE', 0, true); }
    if (!sa.client_email || !sa.private_key) throw new CloudError('the key file has no client_email or private_key', 0, true);
    redactor?.add(sa.private_key); redactor?.add(sa.private_key_id);
    // The default Firebase Admin SDK account has project-wide rights. The mirror needs only Firestore
    // writes on one database, so it refuses that account unless the owner says, loudly, that they accept it.
    if (String(sa.client_email).startsWith(ADMIN_SA_PREFIX)) {
      if (env.WFS_CLOUD_ALLOW_ADMIN_SA !== '1') {
        throw new CloudError(`the key file is for a ${ADMIN_SA_PREFIX}* account, which can change the whole project. Use a dedicated service account `
          + '(see cloud/MORNING-CLOUD.md), or set WFS_CLOUD_ALLOW_ADMIN_SA=1 to accept that risk', 0, true);
      }
      const warn = redactor ? redactor.log : console.error;
      warn('WARNING: WFS_CLOUD_ALLOW_ADMIN_SA=1 is set, so the mirror is running with a project-wide Firebase Admin SDK key. '
        + 'A leak of this key or a bug here could damage every Firebase resource in the project. Replace it with a dedicated service account.');
    }
    const uri = new URL(sa.token_uri ?? 'https://oauth2.googleapis.com/token');
    // A tampered key file must not be able to send the signed assertion to another host.
    if (uri.protocol !== 'https:' || !uri.hostname.endsWith('.googleapis.com')) throw new CloudError('token_uri in the key file is not a googleapis.com address', 0, true);
    return (key = { email: sa.client_email, pem: sa.private_key, uri: uri.href });
  }

  async function mint() {
    const k = loadKey();
    const iat = Math.floor(now() / 1000);
    const b64 = (o) => Buffer.from(JSON.stringify(o)).toString('base64url');
    const unsigned = `${b64({ alg: 'RS256', typ: 'JWT' })}.${b64({ iss: k.email, scope: scopes.join(' '), aud: k.uri, iat, exp: iat + JWT_LIFETIME_S })}`;
    const assertion = `${unsigned}.${createSign('RSA-SHA256').update(unsigned).sign(k.pem, 'base64url')}`;
    redactor?.add(assertion);
    let r;
    try {
      r = await fetch(k.uri, { method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded' },
        body: new URLSearchParams({ grant_type: 'urn:ietf:params:oauth:grant-type:jwt-bearer', assertion }),
        signal: AbortSignal.timeout(timeoutMs) });
    } catch (e) { throw new CloudError(`token request failed: ${e.message}`, 0); }
    let j = {};
    try { j = await r.json(); } catch { /* keep {} */ }
    if (j.access_token) redactor?.add(j.access_token);
    if (!r.ok || !j.access_token) {
      const said = String(j.error ?? '');                                // redact the whole text, then cut it
      throw new CloudError(`token request failed: HTTP ${r.status} ${(redactor ? redactor.redact(said) : said).slice(0, 60)}`, r.status);
    }
    cached = { value: j.access_token, expiresAt: now() + Number(j.expires_in ?? JWT_LIFETIME_S) * 1000 };
    return cached.value;
  }

  return {
    async get() {
      if (isEmulator(env)) return EMULATOR_ADMIN_TOKEN;
      if (cached && now() < cached.expiresAt - REFRESH_EARLY_MS) return cached.value;
      inflight ??= mint().finally(() => { inflight = null; });
      return inflight;
    },
    invalidate() { cached = null; },
  };
}
