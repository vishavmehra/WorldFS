#!/usr/bin/env node
// Capture the "last recorded run" that the public page shows when nothing live has arrived for 60 s.
//
//   node host/cloud/capture_recorded.mjs [--port 8765] [--out host/cloud/web/recorded]
//
// It reads the local dashboard bridge (127.0.0.1 only) once, while the bridge is reading a REAL /world (a QNX
// guest or a /world directory), and writes two files: state.json (the bridge's own state, cleaned by the same
// scrubber the cloud mirror uses, with `source` replaced by a dated recorded label) and frame.jpg (the camera
// frame, only while the camera is the simulated one). No value is typed in here: every number and word on the
// page comes from the bridge. It refuses a recorded sequence, a bridge with nothing connected, and any
// camera that is not the simulated one. Run it again to replace the recording. Node built-ins only.
import { mkdirSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { CloudError } from './rest.mjs';
import { localIdentity, makeScrubber, sanitizeState, TUNABLES } from './mirror.mjs';

const HERE = dirname(fileURLToPath(import.meta.url));
export const DEFAULT_OUT = join(HERE, 'web', 'recorded');

// "QEMU on a laptop" is the words for a guest the bridge says runs in QEMU; the label is the bridge's, not ours.
export function whereWords(source) {
  if (source?.kind === 'qnx') return /QEMU/i.test(source.label ?? '') ? 'QEMU on a laptop' : 'QNX on a laptop';
  if (source?.kind === 'directory') return 'a /world directory on a laptop';
  throw new CloudError('the bridge is not reading a /world (no QNX guest and no /world directory): there is nothing to record');
}

// Pure: raw bridge state in, the recording out. `now` is a Date.
export function buildRecording(raw, now, scrub) {
  if (raw?.offline || raw?.source?.kind === 'recorded') throw new CloudError('the bridge is playing a recorded sequence: a recording of a recording is refused');
  if (!raw?.connected) throw new CloudError('the bridge is not connected to a /world: nothing to record');
  const where = whereWords(raw.source);
  const { offline, ...state } = sanitizeState(raw, scrub);                 // the developer-mode flag is false here and is left out of the file
  const day = now.toLocaleDateString('en-CA');                       // the laptop's own date, YYYY-MM-DD
  const frameOk = state.frame?.available === true && state.frame?.source === 'simulated';
  return {
    ...state,
    source: { kind: 'recorded', label: `Recorded ${day}, ${where}`, ...(state.source?.system ? { system: state.source.system } : {}) },
    frame: { available: frameOk, age_s: null, source: 'simulated' },
    recorded_at: now.toISOString(),
    frameOk,
  };
}

async function get(port, path, maxBytes) {
  const r = await fetch(`http://127.0.0.1:${port}${path}`, { signal: AbortSignal.timeout(TUNABLES.HTTP_TIMEOUT_MS) });
  if (!r.ok) throw new CloudError(`bridge ${path}: HTTP ${r.status}`);
  const buf = Buffer.from(await r.arrayBuffer());
  if (buf.length > maxBytes) throw new CloudError(`bridge ${path}: reply over ${maxBytes} B`);
  return buf;
}

export async function capture({ port = 8765, out = DEFAULT_OUT, now = new Date(), log = console.log } = {}) {
  const raw = JSON.parse((await get(port, '/api/state', TUNABLES.MAX_BRIDGE_JSON_BYTES)).toString('utf8'));
  const scrub = makeScrubber(localIdentity(), TUNABLES.MAX_STRING_CHARS);
  const { frameOk, ...rec } = buildRecording(raw, now, scrub);
  mkdirSync(out, { recursive: true });
  const framePath = join(out, 'frame.jpg');
  if (frameOk) {
    const jpg = await get(port, '/api/frame.jpg', TUNABLES.MAX_FRAME_BYTES);
    if (!(jpg.length > 3 && jpg[0] === 0xff && jpg[1] === 0xd8 && jpg[2] === 0xff)) throw new CloudError('the bridge frame is not a JPEG');
    writeFileSync(framePath, jpg);
  } else {
    rmSync(framePath, { force: true });
    rec.frame = { available: false, age_s: null, source: 'simulated' };
  }
  writeFileSync(join(out, 'state.json'), `${JSON.stringify(rec, null, 2)}\n`);
  log(`recorded: ${rec.source.label}; ${rec.tree?.length ?? 0} tree row(s); camera frame ${frameOk ? 'saved' : 'not available'}; written to ${out}`);
  return rec;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const a = process.argv.slice(2);
  const flag = (n) => (a.includes(n) ? a[a.indexOf(n) + 1] : undefined);
  capture({ port: Number(flag('--port') ?? 8765), ...(flag('--out') && { out: resolve(flag('--out')) }) })
    .catch((e) => { console.error(`capture failed: ${e.message}`); process.exitCode = 2; });
}
