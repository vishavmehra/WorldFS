/* WorldFS dashboard and strip: what both pages share. Display only: it reads /api/state and
   loads the vendored fonts, nothing else. Every string from the server goes in with textContent,
   never as markup: object names come from vision-model labels. No framework, no build step. */
"use strict";
var WFS = (function () {
  var POLL_MS = 500;       // state, 2 Hz
  var HIST_N = 120;        // trace window: 120 polls = 60 s
  var Y_FLOOR_US = 100;    // the trace never zooms in below 0 to 100 us, so noise stays small
  var q = location.search; // ?t=17 freezes the fake stream at second 17 (fake mode only)
  // Lookup tables take keys from the server (process names, health words): no prototype to hit.
  var WORD = Object.assign(Object.create(null), {
    healthy: "ok", restarting: "restarting", starting: "starting", degraded: "degraded",
    dead: "dead", absent: "absent", unknown: "unknown"});
  var HALF = Object.assign(Object.create(null), { restarting: 1, starting: 1, degraded: 1 });   // up, not yet ready
  var PROCS = ["tree", "referee", "plan", "ctrl", "armdrv", "safety", "scene", "eyes", "ask"];
  var CAPTION = "QNX 8.0 in QEMU.\nSimulated arm and scene.";      // demo.md section 2, always
  var CAPTION_FAKE = "Not QNX.\nA scripted demo stream.";          // the one above would be a lie
  // Fonts: SIL OFL 1.1, files and licences in fonts/. Loaded from bytes so the stylesheet has no
  // external reference at all.
  var FONTS = [
    ["Archivo", "archivo-var.woff2", { weight: "100 900", stretch: "62% 125%" }],
    ["JetBrains Mono", "jetbrains-mono-400.woff2", { weight: "400" }],
    ["JetBrains Mono", "jetbrains-mono-500.woff2", { weight: "500" }],
    ["JetBrains Mono", "jetbrains-mono-700.woff2", { weight: "700" }]];
  var baseTitle = document.title;
  var hist = [], lights = Object.create(null), traceEl = null, colour = Object.create(null);

  function $(id) { return document.getElementById(id); }
  function make(tag, cls, s) {
    var el = document.createElement(tag);
    if (cls) { el.className = cls; }
    if (s !== undefined) { el.textContent = s; }
    return el;
  }
  // Set text only when it changed; a number that was showing one value and now shows another
  // gets one short colour tick (class "tk" in the markup opts in).
  function text(el, s) {
    if (!el || el.textContent === s) { return; }
    var had = el.textContent !== "";
    el.textContent = s;
    if (had && s !== "" && el.classList.contains("tk")) {
      el.classList.remove("tick");
      void el.offsetWidth;
      el.classList.add("tick");
    }
  }

  function loadFonts() {
    if (!window.FontFace || !document.fonts) { return Promise.resolve(); }
    return Promise.all(FONTS.map(function (f) {
      return fetch("fonts/" + f[1], { cache: "force-cache" })
        .then(function (r) { return r.arrayBuffer(); })
        .then(function (buf) { return new FontFace(f[0], buf, f[2]).load(); })
        .then(function (face) { document.fonts.add(face); })
        .catch(function () { /* the system monospace stack takes over; the page still works */ });
    }));
  }

  // ---- process lights: nine fixed rows, built once ---------------------------------------
  function buildLights() {
    var ul = $("lights");
    if (!ul) { return; }
    PROCS.forEach(function (name) {
      var li = make("li"), dot = make("span", "dot"), word = make("span", "word", "unknown");
      dot.setAttribute("aria-hidden", "true");
      li.append(dot, make("span", "name", name), word);
      li.dataset.state = "unknown";
      ul.append(li);
      lights[name] = { li: li, word: word };
    });
  }

  function renderLights(list) {
    list.forEach(function (p) {
      var l = lights[p.name];
      if (!l) { return; }
      var known = WORD[p.state] !== undefined;
      l.li.dataset.state = known ? p.state : "unknown";
      text(l.word, known ? WORD[p.state] : "unknown");
    });
    var dead = 0, warn = 0, hp = $("procs");
    list.forEach(function (p) { if (p.state === "dead") { dead++; } else if (HALF[p.state]) { warn++; } });
    if (hp) { hp.dataset.health = dead ? "dead" : warn ? "warn" : "ok"; }
    text($("procs-sum"), dead ? dead + " dead" : warn ? warn + " not ready" : "");
  }

  // ---- loop timing: three numbers and a trace of the worst lateness the tree reports ---------
  function renderLoop(lp, up) {
    var periodUs = lp && lp.hz ? Math.round(1e6 / lp.hz) : null;
    var worst = lp && lp.worst_us != null ? lp.worst_us : null;
    text($("r-period"), periodUs != null ? String(periodUs) : "-");
    text($("r-worst"), worst != null ? String(worst) : "-");
    text($("r-over"), lp && lp.overruns != null ? String(lp.overruns) : "-");
    if (!up) { hist.length = 0; }
    else if (worst != null && isFinite(worst)) {
      hist.push({ w: worst, o: lp.overruns || 0 });
      if (hist.length > HIST_N) { hist.shift(); }
    }
    drawTrace();
  }

  function yMax() {
    var m = hist.reduce(function (a, h) { return Math.max(a, h.w); }, 0);
    return Math.max(Y_FLOOR_US, Math.ceil(m * 1.25 / 50) * 50);
  }

  function drawTrace() {
    var cv = traceEl;
    if (!cv) { return; }
    var w = cv.clientWidth, h = cv.clientHeight, dpr = window.devicePixelRatio || 1;
    if (!w || !h) { return; }
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) {
      cv.width = Math.round(w * dpr);
      cv.height = Math.round(h * dpr);
    }
    var c = cv.getContext("2d"), top = 4, bot = h - 4, ymax = yMax();
    c.setTransform(dpr, 0, 0, dpr, 0, 0);
    c.clearRect(0, 0, w, h);
    text($("scale"), hist.length ? "0 to " + ymax + " us, last " + Math.round(HIST_N * POLL_MS / 1000) + " s" : "");
    c.lineWidth = 1;
    c.strokeStyle = colour.line;
    [bot, (top + bot) / 2, top].forEach(function (y) {
      c.beginPath(); c.moveTo(0, Math.round(y) + 0.5); c.lineTo(w, Math.round(y) + 0.5); c.stroke();
    });
    if (!hist.length) { return; }
    var step = w / (HIST_N - 1), x0 = w - (hist.length - 1) * step;
    function X(i) { return Math.min(w - 3, x0 + i * step); }
    function Y(v) { return bot - (bot - top) * Math.min(v, ymax) / ymax; }
    c.strokeStyle = colour.warn;                     // an overrun: one thin mark where it happened
    hist.forEach(function (p, i) {
      if (i && p.o > hist[i - 1].o) {
        c.beginPath(); c.moveTo(Math.round(X(i)) + 0.5, top); c.lineTo(Math.round(X(i)) + 0.5, bot);
        c.stroke();
      }
    });
    c.lineWidth = 2;
    c.lineJoin = "round";
    c.strokeStyle = colour.text;
    c.beginPath();
    hist.forEach(function (p, i) { if (i) { c.lineTo(X(i), Y(p.w)); } else { c.moveTo(X(i), Y(p.w)); } });
    c.stroke();
    var n = hist.length - 1;
    c.fillStyle = colour.text;
    c.beginPath(); c.arc(X(n), Y(hist[n].w), 3.5, 0, 2 * Math.PI); c.fill();
  }

  // ---- one poll ----------------------------------------------------------------------------
  function common(s) {
    var up = !!(s && s.connected), fake = !!(s && s.fake), b = document.body.classList;
    b.remove("waiting");
    b.toggle("down", !up);
    b.toggle("fake", fake);
    b.toggle("stopped", up && s.stop === "STOPPED");
    b.toggle("stale", up && !!s.stale);
    if ($("conn")) { $("conn").hidden = up; }
    document.title = baseTitle + (fake ? " (FAKE DATA)" : "");
    text($("caption"), fake ? CAPTION_FAKE : CAPTION);
    text($("measured"), up && s.measured ? "measured " + (s.measured === "host" ? "on host" : "in QEMU") : "");
    renderLights(up ? s.processes : PROCS.map(function (n) { return { name: n, state: "unknown" }; }));
    renderLoop(up ? s.loop : null, up);
  }

  function start(page) {
    buildLights();
    traceEl = $("trace");
    var cs = getComputedStyle(document.documentElement);
    ["line", "text", "warn"].forEach(function (k) { colour[k] = cs.getPropertyValue("--" + k).trim(); });
    if (traceEl && window.ResizeObserver) { new ResizeObserver(drawTrace).observe(traceEl); }
    var ready = Promise.race([loadFonts(), new Promise(function (r) { setTimeout(r, 1500); })]);
    ready.then(function () { document.body.classList.remove("loading"); drawTrace(); });
    function poll() {
      fetch("api/state" + q, { cache: "no-store" })
        .then(function (r) { return r.json(); })
        .catch(function () { return null; })
        .then(function (s) {
          // The finally re-arms the poll whatever a render throws: one bad frame, not a dead page.
          try { common(s); if (page) { page(s, !!(s && s.connected)); } }
          finally { setTimeout(poll, POLL_MS); }
        });
    }
    poll();
  }

  if (document.body.classList.contains("strip")) { start(null); }   // the strip has no page code
  return { start: start, $: $, make: make, text: text, query: q, POLL_MS: POLL_MS };
})();
