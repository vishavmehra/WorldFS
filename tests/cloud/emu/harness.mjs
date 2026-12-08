// Starts the Firestore emulator (the jar firebase-tools already cached, run directly) on a free
// loopback port, loaded with the real cloud/firestore.rules. Nothing here can reach the cloud:
// the emulator listens on 127.0.0.1 and the project name is only a namespace inside it.
//
// Needs Java 21 or newer (the cached jar is class-file version 65). Point WFS_EMU_JAVA at a
// java binary if the one on PATH is older, and WFS_EMU_JAR at the jar if it is not in the
// firebase-tools cache.
import { spawn, spawnSync } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:net';
import { homedir, tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

export const PROJECT = 'omnicult-app';                    // same paths as the real project; only the emulator sees them
const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '../../..');
export const RULES = join(ROOT, 'cloud', 'firestore.rules');

export function javaMajor(java) {
  const r = spawnSync(java, ['-version'], { encoding: 'utf8' });
  const m = /version "(\d+)(?:\.(\d+))?/.exec(`${r.stderr ?? ''}${r.stdout ?? ''}`);
  return m ? (m[1] === '1' ? Number(m[2]) : Number(m[1])) : 0;
}

export function freePort() {
  return new Promise((ok, no) => {
    const s = createServer();
    s.once('error', no);
    s.listen(0, '127.0.0.1', () => { const { port } = s.address(); s.close(() => ok(port)); });
  });
}

export async function startEmulator() {
  const java = process.env.WFS_EMU_JAVA || 'java';
  const jar = process.env.WFS_EMU_JAR || join(homedir(), '.cache', 'firebase', 'emulators', 'cloud-firestore-emulator-v1.22.0.jar');
  if (!existsSync(jar)) throw new Error(`Firestore emulator jar not found at ${jar} (set WFS_EMU_JAR)`);
  const major = javaMajor(java);
  if (major < 21) throw new Error(`the Firestore emulator needs Java 21 or newer; ${java} is ${major || 'not runnable'} (set WFS_EMU_JAVA)`);
  const port = await freePort();
  const out = [];
  const child = spawn(java, ['-Duser.language=en', '-jar', jar, '--host', '127.0.0.1', '--port', String(port), '--rules', RULES,
                             '--project_id', PROJECT, '--database-edition', 'standard'], { stdio: ['ignore', 'pipe', 'pipe'] });
  child.stdout.on('data', (d) => out.push(String(d)));
  child.stderr.on('data', (d) => out.push(String(d)));
  let exited = false;
  child.once('exit', () => { exited = true; });
  const host = `127.0.0.1:${port}`;
  for (let i = 0; i < 240; i += 1) {
    if (exited) throw new Error(`emulator exited early:\n${out.join('').slice(-1500)}`);
    try { const r = await fetch(`http://${host}/`); if (r.ok) break; } catch { /* not up yet */ }
    await new Promise((r) => setTimeout(r, 250));
    if (i === 239) { child.kill(); throw new Error(`emulator did not start in 60 s:\n${out.join('').slice(-1500)}`); }
  }
  return { host, port, output: () => out.join(''), stop: () => new Promise((r) => { if (exited) return r(); child.once('exit', r); child.kill(); }) };
}

// Client tokens for the rules tests. The emulator reads the claims and does not check a signature,
// so these are unsigned (alg none). They are never valid anywhere else.
const b64u = (o) => Buffer.from(JSON.stringify(o)).toString('base64url');
export function clientToken(uid, provider = 'google.com') {
  const iat = Math.floor(Date.now() / 1000);
  return `${b64u({ alg: 'none', typ: 'JWT' })}.${b64u({ iss: `https://securetoken.google.com/${PROJECT}`, aud: PROJECT, sub: uid, user_id: uid,
    auth_time: iat, iat, exp: iat + 3600, firebase: { identities: {}, sign_in_provider: provider } })}.`;
}
export const ADMIN = 'owner';                              // the emulator's own bypass-the-rules token

// The Auth emulator is part of firebase-tools (plain Node, no Java). It is only needed by the page rehearsal.
// Set WFS_FIREBASE_JS if firebase-tools is not under %APPDATA%/npm.
export async function startAuthEmulator() {
  const js = process.env.WFS_FIREBASE_JS || join(process.env.APPDATA ?? homedir(), 'npm', 'node_modules', 'firebase-tools', 'lib', 'bin', 'firebase.js');
  if (!existsSync(js)) throw new Error(`firebase-tools not found at ${js} (set WFS_FIREBASE_JS)`);
  const dir = mkdtempSync(join(tmpdir(), 'wfs-authemu-'));
  const [port, hub, logging] = [await freePort(), await freePort(), await freePort()];
  const at = (p) => ({ host: '127.0.0.1', port: p });
  writeFileSync(join(dir, 'firebase.json'), JSON.stringify({ emulators: { auth: at(port), ui: { enabled: false }, hub: at(hub), logging: at(logging) } }));
  const out = [];
  const child = spawn(process.execPath, [js, 'emulators:start', '--only', 'auth', '--project', 'demo-worldfs'], { cwd: dir, stdio: ['ignore', 'pipe', 'pipe'] });
  child.stdout.on('data', (d) => out.push(String(d)));
  child.stderr.on('data', (d) => out.push(String(d)));
  let exited = false;
  child.once('exit', () => { exited = true; });
  for (let i = 0; ; i += 1) {
    if (exited) throw new Error(`Auth emulator exited early:\n${out.join('').slice(-1500)}`);
    try { if ((await (await fetch(`http://127.0.0.1:${port}/`)).json()).authEmulator?.ready) break; } catch { /* not up yet */ }
    if (i > 1600) { child.kill(); throw new Error(`Auth emulator did not start in 400 s:\n${out.join('').slice(-1500)}`); }
    await new Promise((r) => setTimeout(r, 250));
  }
  return { url: `http://127.0.0.1:${port}`, stop: () => new Promise((r) => { child.once('exit', () => { try { rmSync(dir, { recursive: true, force: true }); } catch { /* ignore */ } r(); }); if (exited) r(); else child.kill(); }) };
}
