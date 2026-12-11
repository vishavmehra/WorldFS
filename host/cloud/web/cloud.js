/* WorldFS hosted page glue. Read only: it signs the viewer in, then answers the two requests
   app.js makes (fetch "api/state" and the camera <img> at "api/frame.jpg") from the two mirrored
   Firestore documents, state and frame. app.js is the same file the local dashboard runs.
   It never writes to the cloud. Every string from the cloud goes in with textContent. */
"use strict";
(function () {
  var SDK = "https://www.gstatic.com/firebasejs/13.4.0/";   // pinned: change on purpose, not by accident
  var realFetch = window.fetch.bind(window);
  var cfg = null, auth = null, db = null, api = null;
  var user = null, data = null, lastSnapAt = 0, denied = false, note = "Loading sign-in...";
  var frameUrl = null, frameBlob = null, unsubs = [], ui = {};

  // ---- what app.js sees -------------------------------------------------------------------------
  var OFFLINE = { offline: false, connected: false, clock: "", mode: null, stop: null, scene_age_s: null,
                  stale: false, stale_limit_s: 2, scene_objects: null, arm: null, loop: null, queue: null,
                  tree: [], last_event: null, event: null, banner: null, processes: [],
                  frame: { available: false, age_s: null } };

  function offlineAfterMs(m) { return Math.max(45000, 4000 * ((m && m.heartbeat_s) || 10)); }

  function currentState() {
    if (!data) { return OFFLINE; }
    var m = data.mirror || {}, limit = offlineAfterMs(m);
    // Two checks: the page's own clock against the mirror's stamp, and silence from the listener.
    // The second does not depend on the two clocks agreeing.
    if (Date.now() - (m.at_ms || 0) > limit || Date.now() - lastSnapAt > limit) { return OFFLINE; }
    var s = Object.assign({}, data);
    delete s.mirror;
    s.frame = { available: !!(data.frame && data.frame.available && frameUrl), age_s: null };
    return s;
  }

  function reply(body, type, status) {
    return new Response(body, { status: status || 200, headers: { "Content-Type": type, "Cache-Control": "no-store" } });
  }

  window.fetch = function (input, init) {
    var url = typeof input === "string" ? input : (input && input.url) || "";
    var path = url.split("?")[0];
    if (/(^|\/)api\/state$/.test(path)) { return Promise.resolve(reply(JSON.stringify(currentState()), "application/json")); }
    if (/(^|\/)api\/frame\.jpg$/.test(path)) {
      return Promise.resolve(frameBlob ? reply(frameBlob, "image/jpeg") : reply("no frame\n", "text/plain", 404));
    }
    return realFetch(input, init);
  };

  // app.js loads the camera as an <img>, which fetch() cannot intercept: hand it the blob URL.
  var srcDesc = Object.getOwnPropertyDescriptor(HTMLImageElement.prototype, "src");
  Object.defineProperty(HTMLImageElement.prototype, "src", {
    configurable: true, enumerable: srcDesc.enumerable, get: srcDesc.get,
    set: function (v) { srcDesc.set.call(this, frameUrl && /(^|\/)api\/frame\.jpg(\?|$)/.test(String(v)) ? frameUrl : v); }
  });

  // ---- the small sign-in bar ----------------------------------------------------------------------
  function el(tag, s) { var e = document.createElement(tag); if (s !== undefined) { e.textContent = s; } return e; }

  function buildBar() {
    var bar = el("div");
    bar.id = "wfs-cloud";
    bar.setAttribute("role", "status");
    Object.assign(bar.style, { position: "fixed", right: "8px", bottom: "8px", zIndex: "5", maxWidth: "min(560px, 96vw)",
      padding: "8px 12px", background: "var(--panel)", color: "var(--text)", border: "1px solid var(--line)",
      borderRadius: "var(--radius)", font: "13px/1.4 var(--font)", display: "flex", flexWrap: "wrap", gap: "8px", alignItems: "center" });
    ui.msg = el("span");
    ui.uid = el("code");
    ui.uid.style.userSelect = "all";
    ui.in = el("button", "Sign in with Google");
    ui.out = el("button", "Sign out");
    [ui.in, ui.out].forEach(function (b) {
      Object.assign(b.style, { font: "inherit", color: "var(--text)", background: "var(--bg)", border: "1px solid var(--line)",
        borderRadius: "var(--radius)", padding: "4px 10px", cursor: "pointer" });
    });
    ui.in.onclick = function () {
      if (!api) { return; }
      api.signInWithPopup(auth, new api.GoogleAuthProvider()).catch(function (e) { setNote("Sign-in failed (" + ((e && e.code) || "error") + ")."); });
    };
    ui.out.onclick = function () { if (api) { api.signOut(auth); } };
    bar.append(ui.msg, ui.uid, ui.in, ui.out);
    document.body.append(bar);
    paint();
  }

  function setNote(s) { note = s; paint(); }

  function paint() {
    if (!ui.msg) { return; }
    var msg = note;
    if (user) {
      msg = denied ? "Signed in, but this account is not a viewer yet. Ask the owner to run: node host/cloud/viewers.mjs add <uid>  uid:"
                   : "Signed in. uid:";
    }
    ui.msg.textContent = msg;
    ui.uid.textContent = user ? user.uid : "";
    ui.uid.hidden = !user;
    ui.in.hidden = !!user || !api;
    ui.out.hidden = !user;
  }

  // ---- cloud ---------------------------------------------------------------------------------------
  function setFrame(b64) {
    var old = frameUrl, bin = atob(b64), bytes = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i += 1) { bytes[i] = bin.charCodeAt(i); }
    frameBlob = new Blob([bytes], { type: "image/jpeg" });
    frameUrl = URL.createObjectURL(frameBlob);
    if (old) { setTimeout(function () { URL.revokeObjectURL(old); }, 5000); }
  }

  function fail(err) {
    data = null;
    denied = err && err.code === "permission-denied";
    if (!denied) { setNote("Cannot read the mirror (" + ((err && err.code) || "error") + ")."); }
    paint();
  }

  function listen() {
    var w = cfg.worldfs.world;
    unsubs.push(api.onSnapshot(api.doc(db, "worlds", w, "state", "latest"), function (snap) {
      denied = false;
      data = snap.exists() ? snap.data() : null;
      lastSnapAt = Date.now();
      paint();
    }, fail));
    unsubs.push(api.onSnapshot(api.doc(db, "worlds", w, "frame", "latest"), function (snap) {
      var f = snap.exists() ? snap.data() : null;
      if (f && typeof f.b64 === "string") { try { setFrame(f.b64); } catch (e) { /* keep the last good frame */ } }
    }, function () { /* the state listener already reports a denied read */ }));
  }

  function onUser(u) {
    user = u;
    unsubs.forEach(function (f) { f(); });
    unsubs = [];
    data = null; denied = false;
    if (frameUrl) { URL.revokeObjectURL(frameUrl); frameUrl = null; frameBlob = null; }
    if (u) { listen(); } else { note = "Sign in to see the live world."; }
    paint();
  }

  function start() {
    Promise.all([import("./firebase-config.js"), import(SDK + "firebase-app.js"), import(SDK + "firebase-auth.js"),
                 import(SDK + "firebase-firestore.js")]).then(function (m) {
      cfg = m[0].default;
      api = Object.assign({}, m[1], m[2], m[3]);
      var app = api.initializeApp(cfg.firebase);
      auth = api.getAuth(app);
      db = api.getFirestore(app, cfg.worldfs.database);               // the named database, never the default
      if (cfg.emulator) {                                             // only a local rehearsal build (build_web --emulator-*) has this
        api.connectAuthEmulator(auth, cfg.emulator.auth, { disableWarnings: true });
        api.connectFirestoreEmulator(db, cfg.emulator.host, cfg.emulator.port);
      }
      api.onAuthStateChanged(auth, onUser);
    }).catch(function () { setNote("Could not load the sign-in code. Check the network and reload."); });
  }

  buildBar();
  start();
})();
