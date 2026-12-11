// cloud/firestore.rules, evaluated by a small reader written for this file (no emulator, no Java, no network).
// The reader understands exactly what the rules use: nested `match` blocks with literal, {name} and {name=**} segments,
// and `allow <methods>: if <condition>` where the condition is `true`, `false` or `request.query.limit <= N`.
// Any other condition makes the test fail on purpose, so a rules change cannot slip past it. The real engine is
// checked by tests/cloud/emu/emulator.test.mjs (needs Java 21: `make cloud-emu-test`).
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const RULES = readFileSync(join(ROOT, 'cloud', 'firestore.rules'), 'utf8');

const METHODS = { read: ['get', 'list'], write: ['create', 'update', 'delete'] };
const expand = (m) => (METHODS[m] ?? [m]);

export function parseRules(text) {
  const src = text.replace(/\/\/[^\n]*/g, '');
  const toks = src.match(/match\s+(?:[^{}\s]|\{[^}]*\})+\s*\{|allow\s+[^;]+;|\{|\}/g) ?? [];
  const allows = [];
  const stack = [];                                                   // path segments of the open match blocks
  let opened = 0;
  const kinds = [];                                                   // what each open brace is: 'match' or 'service'
  const head = src.match(/service\s+cloud\.firestore\s*\{/);
  assert.ok(head, 'a cloud.firestore service');
  for (const t of toks) {
    if (t.startsWith('match')) {
      const path = t.slice(5, -1).trim();
      assert.ok(path.startsWith('/'), `match path ${path}`);
      stack.push(path.split('/').filter(Boolean)); kinds.push('match'); opened += 1;
    } else if (t.startsWith('allow')) {
      const m = /^allow\s+([a-z, ]+):\s*if\s+(.+);$/.exec(t);
      assert.ok(m, `an allow line this test can read: ${t}`);
      const cond = m[2].trim();
      let test_;
      if (cond === 'true') test_ = () => true;
      else if (cond === 'false') test_ = () => false;
      else {
        const q = /^request\.query\.limit <= (\d+)$/.exec(cond);
        assert.ok(q, `a condition this test understands: ${cond}`);
        test_ = (ctx) => typeof ctx.limit === 'number' && ctx.limit <= Number(q[1]);
      }
      allows.push({ pattern: stack.flat(), methods: m[1].split(',').map((x) => x.trim()).flatMap(expand), test: test_, cond });
    } else if (t === '}') { if (kinds.pop() === 'match') stack.pop(); }
    else if (t === '{') kinds.push('service');
  }
  return allows;
}

// Does the path (document segments, after /databases/<db>/documents) match the pattern?
function matches(pattern, segs) {
  const pat = pattern.slice(3);                                       // drop databases, {database}, documents
  let i = 0;
  for (const p of pat) {
    if (/^\{[^}=]+=\*\*\}$/.test(p)) return segs.length > i;          // the rest, at least one segment
    if (i >= segs.length) return false;
    if (/^\{[^}=]+\}$/.test(p)) { i += 1; continue; }
    if (p !== segs[i]) return false;
    i += 1;
  }
  return i === segs.length;
}

const rules = parseRules(RULES);
const can = (method, path, ctx = {}) => rules.some((a) => a.methods.includes(method) && matches(a.pattern, path.split('/')) && a.test(ctx));

test('anyone, signed in or not, can get the state, the frame and an event; nothing else', () => {
  for (const p of ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/001', 'worlds/warehouse/events/499']) {
    assert.equal(can('get', p), true, `get ${p}`);
  }
  for (const p of ['worlds/warehouse/state/other', 'worlds/warehouse/frame/old', 'worlds/warehouse', 'worlds/warehouse/secrets/x', 'worlds/other/state/latest',
                   'worlds/warehouse/state/latest/sub/doc', 'viewers/someone', 'viewers', 'kalam/x', 'users/u', 'x']) {
    assert.equal(can('get', p), false, `get ${p}`);
    assert.equal(can('list', p, { limit: 10 }), false, `list ${p}`);
  }
});

test('the events ring can be listed only in small pages, and state and frame cannot be listed at all', () => {
  assert.equal(can('list', 'worlds/warehouse/events/x', { limit: 20 }), true);
  assert.equal(can('list', 'worlds/warehouse/events/x', { limit: 50 }), true);
  assert.equal(can('list', 'worlds/warehouse/events/x', { limit: 51 }), false, 'a stranger cannot pull all 500 events in one query');
  assert.equal(can('list', 'worlds/warehouse/events/x', {}), false, 'a query with no limit is refused');
  assert.equal(can('list', 'worlds/warehouse/state/latest', { limit: 1 }), false);
  assert.equal(can('list', 'worlds/warehouse/frame/latest', { limit: 1 }), false);
});

test('nobody can write anything, anywhere', () => {
  for (const p of ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/001', 'worlds/warehouse/events/new', 'viewers/x', 'x/y', 'worlds/other/state/latest']) {
    for (const m of ['create', 'update', 'delete']) assert.equal(can(m, p, { limit: 1 }), false, `${m} ${p}`);
  }
  assert.ok(rules.every((a) => !a.methods.some((m) => METHODS.write.includes(m)) || a.cond === 'false'), 'every write line says `if false`');
});

test('no sign-in anywhere: no auth lookup, no viewer list, no wildcard world', () => {
  assert.ok(!/request\.auth|viewers|isViewer|exists\(/.test(RULES.replace(/\/\/[^\n]*/g, '')), 'the rules do not look at who is asking');
  assert.ok(!/\/worlds\/\{/.test(RULES), 'the world is pinned, not a wildcard');
  assert.match(RULES, /match \/\{other=\*\*\} \{\s*allow read, write: if false;/, 'everything else is refused for everybody');
  assert.deepEqual(rules.filter((a) => a.cond === 'true').map((a) => a.pattern.slice(3).join('/')),
    ['worlds/warehouse/state/latest', 'worlds/warehouse/frame/latest', 'worlds/warehouse/events/{slot}'], 'exactly three places are open');
});

test('the world the rules open is the world the mirror writes', async () => {
  const { TARGETS } = await import('../../host/cloud/rest.mjs');
  assert.equal(TARGETS.world, 'warehouse');
  assert.ok(RULES.includes(`/worlds/${TARGETS.world}/state/latest`));
});
