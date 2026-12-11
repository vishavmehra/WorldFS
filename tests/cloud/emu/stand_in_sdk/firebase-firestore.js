// A stand-in for the Firebase SDK's Firestore module, for the page rehearsal only. It reads documents the test
// serves under ./__docs/<path> and calls onSnapshot the way the real listener does: once at the start and then
// whenever the document changes. A 404 is a document that does not exist and a 403 is a refused read.
export function getFirestore(app, name) { return { app, name }; }
export function doc(db, ...path) { return { db, path: path.join('/') }; }
export function onSnapshot(ref, next, error) {
  let last = null, stopped = false;
  const poll = async () => {
    if (stopped) return;
    try {
      const r = await fetch(`./__docs/${ref.path}`, { cache: 'no-store' });
      if (r.status === 403) { if (last !== 'denied') { last = 'denied'; error?.({ code: 'permission-denied' }); } }
      else {
        const body = r.status === 404 ? 'null' : await r.text();
        if (body !== last) { last = body; const v = JSON.parse(body); next({ exists: () => v !== null, data: () => v }); }
      }
    } catch (e) { error?.(e); }
    setTimeout(poll, 150);
  };
  poll();
  return () => { stopped = true; };
}
