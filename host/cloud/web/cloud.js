/* WorldFS hosted page glue. Public and read only: nobody signs in and nothing is written.
   app.js (the same file the local dashboard runs) asks for two things: fetch "api/state" and the camera
   <img> at "api/frame.jpg". This file answers both from the two mirrored Firestore documents (state and
   frame) while they are fresh, meaning written within the last 60 seconds. When they are not, or cannot
   be read at all, it answers from the last recorded run that ships with the page (recorded/state.json and
   recorded/frame.jpg), whose source label says "Recorded <date>, ...". The page never shows an old state as
   if it were live. Every string from the cloud goes in with textContent (in common.js and app.js). */
"use strict";
(function () {
  var SDK = "https://www.gstatic.com/firebasejs/13.4.0/";   // pinned: change on purpose, not by accident
  var FRESH_MS = 60000;                                     // older than this is not live
  var MAX_B64 = 1200000;                                    // a frame doc is at most ~900 KB as base64
  var realFetch = window.fetch.bind(window);
  var data = null, lastSnapAt = 0;                          // the live state doc and when it last arrived
  var frameUrl = null, frameBlob = null;                    // the live camera frame
  var recorded = null, recFrameUrl = null, recFrameBlob = null;   // the shipped recorded run

  // ---- what app.js sees -------------------------------------------------------------------------
  var OFFLINE = { offline: false, connected: false, clock: "", mode: null, stop: null, scene_age_s: null,
                  stale: false, stale_limit_s: 2, scene_objects: null, arm: null, loop: null, queue: null,
                  tree: [], last_event: null, event: null, banner: null, processes: [],
                  frame: { available: false, age_s: null } };

  function liveFresh() {
    if (!data) { return false; }
    var m = data.mirror || {}, now = Date.now();
    // Two checks: the mirror's own stamp against this page's clock, and silence from the listener.
    // The second does not depend on the two clocks agreeing.
    return now - (m.at_ms || 0) <= FRESH_MS && now - lastSnapAt <= FRESH_MS;
  }

  function currentState() {
    if (liveFresh()) {
      var s = Object.assign({}, data);
      delete s.mirror;
      s.frame = { available: !!(data.frame && data.frame.available && frameUrl), age_s: null,
                  source: data.frame && data.frame.source };
      return s;
    }
    if (recorded) {
      var r = Object.assign({}, recorded);
      r.frame = { available: !!recFrameUrl, age_s: null, source: "simulated" };
      return r;
    }
    return OFFLINE;
  }

  function currentFrame() { return liveFresh() ? { url: frameUrl, blob: frameBlob } : { url: recFrameUrl, blob: recFrameBlob }; }

  function reply(body, type, status) {
    return new Response(body, { status: status || 200, headers: { "Content-Type": type, "Cache-Control": "no-store" } });
  }

  window.fetch = function (input, init) {
    var url = typeof input === "string" ? input : (input && input.url) || "";
    var path = url.split("?")[0];
    if (/(^|\/)api\/state$/.test(path)) { return Promise.resolve(reply(JSON.stringify(currentState()), "application/json")); }
    if (/(^|\/)api\/frame\.jpg$/.test(path)) {
      var f = currentFrame();
      return Promise.resolve(f.blob ? reply(f.blob, "image/jpeg") : reply("no frame\n", "text/plain", 404));
    }
    return realFetch(input, init);
  };

  // app.js loads the camera as an <img>, which fetch() cannot intercept: hand it the blob URL.
  var srcDesc = Object.getOwnPropertyDescriptor(HTMLImageElement.prototype, "src");
  Object.defineProperty(HTMLImageElement.prototype, "src", {
    configurable: true, enumerable: srcDesc.enumerable, get: srcDesc.get,
    set: function (v) {
      var mine = /(^|\/)api\/frame\.jpg(\?|$)/.test(String(v)) ? currentFrame().url : null;
      srcDesc.set.call(this, mine || v);
    }
  });

  // ---- the recorded run that ships with the page ------------------------------------------------------
  function loadRecorded() {
    realFetch("recorded/state.json", { cache: "no-store" }).then(function (r) { return r.ok ? r.json() : null; }).then(function (j) {
      // Only a file that says it is a recording is used, so the page cannot show it as live.
      if (j && typeof j === "object" && j.source && j.source.kind === "recorded" && typeof j.source.label === "string") { recorded = j; }
    }).catch(function () { /* no recorded run: the page says nothing is connected */ });
    realFetch("recorded/frame.jpg", { cache: "no-store" }).then(function (r) { return r.ok ? r.blob() : null; }).then(function (b) {
      if (b && b.size > 0) { recFrameBlob = b; recFrameUrl = URL.createObjectURL(b); }
    }).catch(function () { /* the recorded state shows without a camera image */ });
  }

  // ---- the mirror, read-only ------------------------------------------------------------------------
  function setFrame(b64) {
    var old = frameUrl, bin = atob(b64), bytes = new Uint8Array(bin.length);
    for (var i = 0; i < bin.length; i += 1) { bytes[i] = bin.charCodeAt(i); }
    frameBlob = new Blob([bytes], { type: "image/jpeg" });
    frameUrl = URL.createObjectURL(frameBlob);
    if (old) { setTimeout(function () { URL.revokeObjectURL(old); }, 5000); }
  }

  function listen(api, db, world) {
    api.onSnapshot(api.doc(db, "worlds", world, "state", "latest"), function (snap) {
      data = snap.exists() ? snap.data() : null;
      lastSnapAt = Date.now();
    }, function () { data = null; });                       // denied, offline or no such database: the recorded run shows
    api.onSnapshot(api.doc(db, "worlds", world, "frame", "latest"), function (snap) {
      var f = snap.exists() ? snap.data() : null;
      if (f && typeof f.b64 === "string" && f.b64.length < MAX_B64) { try { setFrame(f.b64); } catch (e) { /* keep the last good frame */ } }
    }, function () { /* the state listener already falls back */ });
  }

  function start() {
    loadRecorded();
    import("./firebase-config.js").then(function (c) {
      var cfg = c.default;
      // A rehearsal build (build_web --emulator-*) may name a local stand-in for the SDK. A deploy build has no `emulator`.
      var stand = cfg.emulator && cfg.emulator.sdkBase;
      var base = stand || SDK;
      return Promise.all([import(base + "firebase-app.js"), import(base + "firebase-firestore.js")]).then(function (m) {
        var api = Object.assign({}, m[0], m[1]);
        var app = api.initializeApp(cfg.firebase);
        var db = api.getFirestore(app, cfg.worldfs.database);          // the named database, never the default
        if (cfg.emulator && !stand) { api.connectFirestoreEmulator(db, cfg.emulator.host, cfg.emulator.port); }
        listen(api, db, cfg.worldfs.world);
      });
    }).catch(function () { /* cannot reach the mirror: the recorded run shows */ });
  }

  start();
})();
