/* WorldFS dashboard and strip: what both pages share. Display only: it reads /api/state and
   loads the vendored fonts, nothing else. Every string from the server goes in with textContent,
   never as markup: object names come from vision-model labels. No framework, no build step. */
"use strict";
var WFS = (function () {
  var POLL_MS = 500;       // state, 2 Hz
  var HIST_N = 120;        // trace window: 120 polls = 60 s
  var MIN_N = 10;          // fewer polls than this is not a trace yet: say "collecting", draw no lone dot
  var Y_FLOOR_US = 100;    // the trace never zooms in below 0 to 100 us, so noise stays small
  var BUDGET_US = 100;     // docs/performance.md P-3: loop lateness p99.9 under 100 us. A target, not a result
  var q = location.search; // ?t=17 freezes the fake stream at second 17 (fake mode only)
  // Lookup tables take keys from the server (process names, health words): no prototype to hit.
  var WORD = Object.assign(Object.create(null), {
    healthy: "ok", restarting: "restarting", starting: "starting", degraded: "degraded",
    dead: "dead", absent: "absent", unknown: "unknown"});
  var HALF = Object.assign(Object.create(null), { restarting: 1, starting: 1, degraded: 1 });   // up, not yet ready
  var PROCS = ["tree", "referee", "plan", "ctrl", "armdrv", "safety", "scene", "eyes", "ask"];
  // The caption and the "measured" chip come from one flag, so they cannot disagree (demo.md section 2).
  var CAPTION_QEMU = "QNX 8.0 in QEMU.\nSimulated arm and scene.";
  var CAPTION_HOST = "Run on the host, not on QNX.\nSimulated arm and scene.";
  var CAPTION_NONE = "Simulated arm and scene.";                  // where the timing ran was not reported
  var CAPTION_FAKE = "Not QNX.\nA scripted demo stream.";          // the QEMU line would be a lie here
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

  // ---- loop timing -------------------------------------------------------------------------
  // The three numbers are what /world reports since the loop started (worst, p99, overruns), each
  // labelled with its window. The trace is the worst figure as this page polled it, last 60 s.
  function num(x) { return typeof x === "number" && isFinite(x) ? x : null; }

  function renderLoop(lp, tm, up) {
    var periodUs = lp && lp.hz ? Math.round(1e6 / lp.hz) : null;
    var worst = lp ? num(lp.worst_us) : null;
    var p99 = tm ? num(tm.p99_us) : null, n = tm ? num(tm.samples) : null, med = tm ? num(tm.median_us) : null;
    text($("r-period"), periodUs != null ? String(periodUs) : "-");
    text($("r-worst"), worst != null ? String(worst) : "-");
    text($("r-p99"), p99 != null ? String(p99) : "-");
    text($("r-over"), lp && lp.overruns != null ? String(lp.overruns) : "-");
    var win = up ? "since start" + (n != null ? ", n=" + n : "") : "";
    text($("win-worst"), win);
    text($("win-p99"), win && p99 != null ? win + (med != null ? "; median " + med : "") : "");
    text($("win-over"), up && lp && lp.overruns != null ? "since start" : "");
    if (!up) { hist.length = 0; }
    else if (worst != null) {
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
    var c = cv.getContext("2d"), ymax = yMax();
    var fs = parseFloat(getComputedStyle($("scale") || cv).fontSize) || 14;     // the page's smallest text size
    var left = Math.ceil(fs * 2.6), top = Math.ceil(fs * 1.2), bot = h - Math.ceil(fs * 0.5);
    c.setTransform(dpr, 0, 0, dpr, 0, 0);
    c.clearRect(0, 0, w, h);
    c.font = "500 " + fs + "px " + (colour.mono || "monospace");
    c.textBaseline = "middle";
    text($("scale"), hist.length >= MIN_N ? "0 to " + ymax + " us, last " + Math.round(HIST_N * POLL_MS / 1000) + " s" : "");
    function Y(v) { return bot - (bot - top) * Math.min(v, ymax) / ymax; }
    c.lineWidth = 1;
    [0, ymax / 2, ymax].forEach(function (v) {         // labelled gridlines, in the same unit as the numbers
      var y = Math.round(Y(v)) + 0.5;
      c.strokeStyle = colour.line;
      c.beginPath(); c.moveTo(left, y); c.lineTo(w, y); c.stroke();
      c.fillStyle = colour.muted; c.textAlign = "right";
      c.fillText(String(Math.round(v)), left - 6, Math.min(Math.max(y, fs * 0.6), h - fs * 0.6));
    });
    if (ymax >= BUDGET_US) {                            // the budget: a dashed line with its own label
      var yb = Math.round(Y(BUDGET_US)) + 0.5;
      c.strokeStyle = colour.warn; c.setLineDash([5, 4]);
      c.beginPath(); c.moveTo(left, yb); c.lineTo(w, yb); c.stroke();
      c.setLineDash([]);
      c.fillStyle = colour.warn; c.textAlign = "right";
      c.fillText("budget " + BUDGET_US + " us (target)", w - 2, yb - fs * 0.7);
    }
    if (hist.length < MIN_N) {                          // never a lone dot: say what is happening instead
      var msg = hist.length ? "collecting..." : "no samples", cx = left + (w - left) / 2, cy = (top + bot) / 2;
      c.textAlign = "center";
      c.clearRect(cx - c.measureText(msg).width / 2 - 8, cy - fs * 0.8, c.measureText(msg).width + 16, fs * 1.6);
      c.fillStyle = colour.muted;
      c.fillText(msg, cx, cy);
      return;
    }
    var step = (w - left) / (HIST_N - 1), x0 = w - (hist.length - 1) * step;
    function X(i) { return Math.max(left, Math.min(w - 3, x0 + i * step)); }
    c.strokeStyle = colour.warn;                       // an overrun: one thin mark where it happened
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
  function captionFor(s) {
    return s.measured === "QEMU" ? CAPTION_QEMU : s.measured === "host" ? CAPTION_HOST
         : s.fake ? CAPTION_FAKE : CAPTION_NONE;
  }

  function common(s) {
    var up = !!(s && s.connected), fake = !!(s && s.fake), b = document.body.classList;
    b.remove("waiting");
    b.toggle("down", !up);
    b.toggle("fake", fake);
    b.toggle("stopped", up && s.stop === "STOPPED");
    b.toggle("stale", up && !!s.stale);
    if ($("conn")) { $("conn").hidden = up; }
    document.title = baseTitle + (fake ? " (FAKE DATA)" : "");
    if (s) {
      text($("caption"), captionFor(s));
      text($("measured"), up && s.measured ? "measured " + (s.measured === "host" ? "on host" : "in QEMU") : "");
    }
    renderLights(up ? s.processes : PROCS.map(function (n) { return { name: n, state: "unknown" }; }));
    renderLoop(up ? s.loop : null, up ? s.timing : null, up);
  }

  function start(page) {
    buildLights();
    traceEl = $("trace");
    var cs = getComputedStyle(document.documentElement);
    ["line", "text", "warn", "muted"].forEach(function (k) { colour[k] = cs.getPropertyValue("--" + k).trim(); });
    colour.mono = cs.getPropertyValue("--mono").trim();
    if (traceEl && window.ResizeObserver) { new ResizeObserver(drawTrace).observe(traceEl); }
    var ready = Promise.race([loadFonts(), new Promise(function (r) { setTimeout(r, 1500); })]);
    ready.then(function () { drawTrace(); });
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
