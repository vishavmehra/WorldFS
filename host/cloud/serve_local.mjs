#!/usr/bin/env node
// Rehearsal server for the hosted page: serves cloud/build on 127.0.0.1 with the same response
// headers firebase.json gives the real site, so the Content-Security-Policy can be checked
// before anything is deployed. Sign-in works from http://localhost:<port> because `localhost`
// is already an authorized domain of the project.
//
//   node host/cloud/serve_local.mjs [port]      (default 5000; build first with build_web.mjs)
import { createServer } from 'node:http';
import { existsSync, readFileSync, statSync } from 'node:fs';
import { dirname, extname, join, resolve, sep } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8' };

export function makeServer({ dir = join(ROOT, 'cloud', 'build'), config = join(ROOT, 'cloud', 'firebase.json') } = {}) {
  const headers = Object.fromEntries(JSON.parse(readFileSync(config, 'utf8')).hosting[0].headers[0].headers.map((h) => [h.key, h.value]));
  const base = resolve(dir) + sep;
  return createServer((req, res) => {
    const path = new URL(req.url, 'http://localhost').pathname;
    const file = resolve(join(dir, path === '/' ? 'index.html' : path));
    if (req.method !== 'GET' || !file.startsWith(base) || !existsSync(file) || !statSync(file).isFile()) {
      res.writeHead(404, { ...headers, 'Content-Type': 'text/plain; charset=utf-8' });
      return res.end('not found\n');
    }
    res.writeHead(200, { ...headers, 'Content-Type': TYPES[extname(file)] ?? 'application/octet-stream' });
    res.end(readFileSync(file));
  });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const port = Number(process.argv[2] ?? 5000);
  makeServer().listen(port, '127.0.0.1', () => console.log(`serving cloud/build on http://localhost:${port}/`));
}
