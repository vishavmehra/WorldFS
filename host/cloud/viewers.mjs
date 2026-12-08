#!/usr/bin/env node
// Admin-only management of the viewer list that the Firestore rules check.
//
//   node host/cloud/viewers.mjs add <uid>      let this signed-in user read the hosted page
//   node host/cloud/viewers.mjs remove <uid>
//   node host/cloud/viewers.mjs list
//
// The hosted page shows the signed-in uid; the owner runs `add` once after a first sign-in.
// Writes only to documents `viewers/<uid>` in database `worldfs`, with the service account
// named by WFS_CLOUD_SA_FILE (or a local emulator when FIRESTORE_EMULATOR_HOST is set). A signed-in
// user cannot do any of this: the rules deny client writes.
import { pathToFileURL } from 'node:url';
import { createRedactor } from './redact.mjs';
import { createTokenSource } from './token.mjs';
import { CloudError, TARGETS, call, docUrl, encodeFields, errorSummary, firestoreBase } from './rest.mjs';

const UID = /^[A-Za-z0-9_-]{1,128}$/;
const USAGE = 'usage: node host/cloud/viewers.mjs add <uid> | remove <uid> | list';

export async function runViewers(argv, { env = process.env, fetch = globalThis.fetch, now = Date.now,
                                          out = console.log, redactor = createRedactor(env) } = {}) {
  const [cmd, uid, ...extra] = argv;
  const needsUid = cmd === 'add' || cmd === 'remove';
  if (!['add', 'remove', 'list'].includes(cmd) || extra.length || (needsUid && !uid) || (!needsUid && uid)) {
    out(USAGE); return 64;
  }
  if (needsUid && !UID.test(uid)) { out('uid must be 1 to 128 letters, digits, - or _ (copy it from the hosted page)'); return 64; }
  let base;
  try { base = firestoreBase(env); } catch (e) { out(`failed: ${e.message}`); return 2; }
  const tokens = createTokenSource({ env, fetch, now, redactor });
  const go = async (req) => {
    const res = await call({ fetch, token: await tokens.get(), ...req });
    if (!res.ok) throw new CloudError(errorSummary(res, redactor.redact), res.status);
    return res;
  };
  try {
    if (cmd === 'add') {
      await go({ method: 'PATCH', url: docUrl(`viewers/${uid}`, base), json: { fields: encodeFields({ added_at: new Date(now()).toISOString() }) } });
      out(`added ${uid} to the viewers of ${TARGETS.database}`);
    } else if (cmd === 'remove') {
      await go({ method: 'DELETE', url: docUrl(`viewers/${uid}`, base) });
      out(`removed ${uid} from the viewers of ${TARGETS.database}`);
    } else {
      let page = '', n = 0;
      do {
        const res = await go({ method: 'GET', maxText: 1e6,
          url: `${docUrl('viewers', base)}?pageSize=100${page ? `&pageToken=${encodeURIComponent(page)}` : ''}` });
        const j = JSON.parse(res.text || '{}');
        for (const d of j.documents ?? []) { out(d.name.split('/').pop()); n += 1; }
        page = j.nextPageToken ?? '';
      } while (page && n < 1000);
      if (n === 0) out('(no viewers)');
    }
    return 0;
  } catch (e) {
    out(redactor.redact(`failed: ${e.message}`));
    return 2;
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  runViewers(process.argv.slice(2)).then((code) => { process.exitCode = code; });
}
