/* WorldFS dashboard and strip: what both pages share. Display only: it reads /api/state and
   loads the vendored fonts, nothing else. Every string from the server goes in with textContent,
   never as markup: object names come from vision-model labels. No framework, no build step. */
"use strict";
var WFS = (function () {
  var POLL_MS = 500;       // state, 2 Hz
  var HIST_N = 120;        // trace window: 120 polls = 60 s
  var Y_FLOOR_US = 100;    // the trace never zooms in below 0 to 100 us, so noise stays small
  var BUDGET_US = 100;     // docs/performance.md P-3: loop lateness p99.9 under 100 us. A target, not a result
  var NARROW_PX = 1400;    // below this the readout column is too narrow for "all since start, n=99,999,999" on one line
  var q = location.search; // ?t=17 freezes the recorded sequence at second 17 (recorded mode only)
  // Lookup tables take keys from the server (process names, health words): no prototype to hit.
  var WORD = Object.assign(Object.create(null), {
    healthy: "ok", restarting: "restarting", starting: "starting", degraded: "degraded",
    dead: "dead", absent: "absent", unknown: "—"});
  var HALF = Object.assign(Object.create(null), { restarting: 1, starting: 1, degraded: 1 });   // up, not yet ready
  var PROCS = ["tree", "referee", "plan", "ctrl", "armdrv", "safety", "scene", "eyes", "ask"];
  // The caption and the "measured" chip both come from the timing file's `where`, so they cannot disagree
  // (the run-of-show doc, section 2).
  // The source chip above them says what is on the other end ("live: QNX 8.0 in QEMU"), so the caption does not
  // repeat it: it says what is simulated, and where the timing ran when that is not QEMU.
  var CAPTION_QEMU = "Simulated arm and scene.";
  var CAPTION_HOST = "Timing run on the host, not on QNX.\nSimulated arm and scene.";
  var CAPTION_NONE = "Simulated arm and scene.";                  // where the timing ran was not reported
  var RECORDED = "Recorded sequence (not live)";                  // the one banner of a recorded sequence, word for word
  var DATED = /^Recorded \d{4}-\d{2}-\d{2}, [A-Za-z0-9 ,.-]{1,60}$/;   // the one shape of a recording's own label
  var NO_LINK = "QNX: not connected";
  var DASH = "—";                                                 // an empty value: a dash, never a made-up number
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
  // The source chip's words. A dated recording label breaks after its comma, never inside the date: two short lines.
  function sourceLabel(el, label) {
    if (!el || el.dataset.label === label) { return; }
    el.dataset.label = label;
    var m = /^(Recorded \d{4}-\d{2}-\d{2},) (.+)$/.exec(label);
    if (!m) { el.textContent = label; return; }
    el.replaceChildren(make("span", "", m[1] + " "), make("span", "", m[2]));
  }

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
      var li = make("li"), dot = make("span", "dot"), word = make("span", "word", DASH);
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
      text(l.word, known ? WORD[p.state] : DASH);
    });
    var dead = 0, warn = 0, hp = $("procs");
    list.forEach(function (p) { if (p.state === "dead") { dead++; } else if (HALF[p.state]) { warn++; } });
    if (hp) { hp.dataset.health = dead ? "dead" : warn ? "warn" : "ok"; }
    text($("procs-sum"), dead ? dead + " dead" : warn ? warn + " not ready" : "");
  }

  // ---- loop timing -------------------------------------------------------------------------
  // The four numbers are what /world reports since the loop started, and the page says so once, under
  // them. The trace is something else: the worst lateness inside each 0.5 s poll window, on a fixed axis
  // from -60 s to now, so a number can fall as well as rise.
  function num(x) { return typeof x === "number" && isFinite(x) ? x : null; }
  function group(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ","); }
  // A real guest can report a lateness of seconds (a loop that never ran reads as 4,294,967 us), and the readout
  // columns hold three digits: from 1,000 us the figure is shown in ms (whole), from 1,000,000 us in s (one decimal),
  // and a count of 10,000 or more as 12k or 2.5M. The exact figure stays in the tooltip; nothing under 1,000 us is
  // rounded, so the numbers that matter (tens of us) are exactly what the guest said.
  function latParts(v) {
    return v < 1000 ? [String(v), "us"] : v < 1e6 ? [String(Math.floor(v / 1000)), "ms"]
         : [v < 1e8 ? (v / 1e6).toFixed(1) : String(Math.floor(v / 1e6)), "s"];
  }
  function usText(v) { return latParts(v).join(" "); }
  function count(n) { return n < 10000 ? String(n) : n < 1e6 ? Math.round(n / 1000) + "k" : (n / 1e6).toFixed(1) + "M"; }
  function lateness(id, v) {
    var el = $(id), u = el && el.nextElementSibling;
    if (!el) { return; }
    var p = v == null ? [DASH, "us"] : latParts(v);
    text(el, p[0]);
    if (u && u.classList.contains("u")) { u.textContent = p[1]; }
    el.title = v != null && v >= 1000 ? group(v) + " us" : "";
  }

  function renderLoop(lp, tm, up) {
    var periodUs = lp && lp.hz ? Math.round(1e6 / lp.hz) : null;
    var worst = lp ? num(lp.worst_us) : null;
    var p99 = tm ? num(tm.p99_us) : null, p999 = tm ? num(tm.p999_us) : null;
    var n = tm ? num(tm.samples) : null, med = tm ? num(tm.median_us) : null;
    text($("r-period"), periodUs != null ? String(periodUs) : DASH);
    lateness("r-worst", worst);
    lateness("r-p99", p99);
    lateness("r-p999", p999);
    text($("r-over"), lp && lp.overruns != null ? count(lp.overruns) : DASH);
    $("r-over").title = lp && lp.overruns >= 10000 ? group(lp.overruns) : "";
    // Two lines, each one unit that never breaks inside ("median 18 us" is not three words to the wrapper), so a
    // line never ends in a lone "us". Under 1400 px the word "all" goes, and what the numbers cover stays.
    text($("win-a"), up ? (window.innerWidth < NARROW_PX ? "" : "all ") + "since start" + (n != null ? ", n=" + group(n) : "") : "");
    text($("win-b"), up && med != null ? "median " + usText(med) : "");
    if (!up) { hist.length = 0; }
    else {
      hist.push({ w: tm ? num(tm.window_us) : null, o: lp && lp.overruns || 0 });
      if (hist.length > HIST_N) { hist.shift(); }
    }
    drawTrace();
  }

  function yMax() {
    var m = hist.reduce(function (a, h) { return h.w == null ? a : Math.max(a, h.w); }, 0);
    return Math.max(Y_FLOOR_US, Math.ceil(m * 1.25 / 50) * 50);
  }

  // The axis is fixed: the left edge is 60 s ago and the right edge is now, always. A sample is drawn where
  // it happened, so the newest one sits on the right edge and the line grows in from there; until a full
  // minute has been seen the unrecorded span on the left is shaded and says how much has been collected.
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
    var compact = cv.hasAttribute("data-compact");     // the 108 px strip: no room for a time-axis row
    c.setTransform(dpr, 0, 0, dpr, 0, 0);
    c.clearRect(0, 0, w, h);
    c.font = "500 " + fs + "px " + (colour.mono || "monospace");
    c.textBaseline = "middle";
    var labels = [0, ymax / 2, ymax].map(function (v) { return Math.round(v) + " us"; });
    var left = Math.ceil(c.measureText(labels[2]).width) + 10, right = w - 3;
    var top = Math.ceil(fs * (compact ? 0.7 : 1.45)), bot = h - Math.ceil(fs * (compact ? 0.3 : 1.6));
    text($("scale"), !hist.length ? "" : compact ? "worst per 0.5 s, last 60 s"
         : "worst per 0.5 s window, 0 to " + ymax + " us");
    function Y(v) { return bot - (bot - top) * Math.min(v, ymax) / ymax; }
    var step = (right - left) / (HIST_N - 1);
    function X(i) { return right - (hist.length - 1 - i) * step; }
    var span = Math.round((hist.length - 1) * POLL_MS / 1000);
    cv.dataset.plot = [left, right, Math.round(hist.length ? X(hist.length - 1) : right)].join(",");
    // Text over the plot gets a clear patch behind it, so no line (hatch, gridline, trace) runs through a word.
    function knock(x0, x1, y) { c.clearRect(x0 - 4, y - fs * 0.75, x1 - x0 + 8, fs * 1.5); }
    if (hist.length && hist.length < HIST_N) {          // the part of the minute that has not happened yet
      // Hairlines, not a wash: the span with nothing in it is hatched, so the plot stays readable and nothing is
      // filled in over data that is not there (a filled slab covered 95% of the plot for the first minute).
      var edge = X(0);
      c.save();
      c.beginPath(); c.rect(left, top, edge - left, bot - top); c.clip();
      c.strokeStyle = colour.muted; c.globalAlpha = 0.32; c.lineWidth = 1;
      for (var hx = left - (bot - top); hx < edge; hx += 9) {
        c.beginPath(); c.moveTo(hx, bot); c.lineTo(hx + (bot - top), top); c.stroke();
      }
      c.restore();
      c.strokeStyle = colour.muted; c.lineWidth = 1; c.setLineDash([2, 3]);
      c.beginPath(); c.moveTo(Math.round(edge) + 0.5, top); c.lineTo(Math.round(edge) + 0.5, bot); c.stroke();
      c.setLineDash([]);
      var note = "collecting, " + span + " of 60 s", nw = c.measureText(note).width;
      if (edge - left > nw + 16) {
        var ny = compact ? bot - fs * 0.8 : top + fs * 0.9;
        knock(left + 8, left + 8 + nw, ny);
        c.fillStyle = colour.text; c.textAlign = "left";
        c.fillText(note, left + 8, ny);
      }
    }
    c.lineWidth = 1;
    (compact ? [0, 2] : [0, 1, 2]).forEach(function (k) {   // labelled gridlines, in the same unit as the numbers
      var y = Math.round(Y([0, ymax / 2, ymax][k])) + 0.5;
      c.strokeStyle = colour.line;
      c.beginPath(); c.moveTo(left, y); c.lineTo(right, y); c.stroke();
      c.fillStyle = colour.muted; c.textAlign = "right";
      c.fillText(labels[k], left - 6, Math.min(Math.max(y, fs * 0.6), h - fs * 0.6));
    });
    if (ymax >= BUDGET_US) {                            // the target: a dashed line with its own label
      var yb = Math.round(Y(BUDGET_US)) + 0.5;
      c.strokeStyle = colour.warn; c.setLineDash([5, 4]);
      c.beginPath(); c.moveTo(left, yb); c.lineTo(right, yb); c.stroke();
      c.setLineDash([]);
      c.fillStyle = colour.warn; c.textAlign = "right";
      var above = yb - fs * 0.7 >= fs * 0.6;           // no room over the line (the strip): put it just under
      var tgt = "target: p99.9 < " + BUDGET_US + " us", ty2 = above ? yb - fs * 0.7 : yb + fs * 0.8;
      knock(right - 2 - c.measureText(tgt).width, right - 2, ty2);     // clear of the hatch, so it is never "on the slab"
      c.fillText(tgt, right - 2, ty2);
    }
    var seen = hist.some(function (p) { return p.w != null; });
    if (!seen) {                                        // nothing to draw: say why, never a lone dot
      var msg = hist.length ? "no per-window figure reported" : "no samples", cx = left + (right - left) / 2, cy = (top + bot) / 2;
      c.textAlign = "center";
      c.clearRect(cx - c.measureText(msg).width / 2 - 8, cy - fs * 0.8, c.measureText(msg).width + 16, fs * 1.6);
      c.fillStyle = colour.muted;
      c.fillText(msg, cx, cy);
      return;
    }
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
    c.fillStyle = colour.text;
    var pen = false, last = -1;
    c.beginPath();
    hist.forEach(function (p, i) {
      if (p.w == null) { pen = false; return; }
      var alone = (i === 0 || hist[i - 1].w == null) && (i === hist.length - 1 || hist[i + 1].w == null);
      if (alone) { c.fillRect(X(i) - 2, Y(p.w) - 2, 4, 4); }       // one reading between gaps: a dot, not a line
      if (pen) { c.lineTo(X(i), Y(p.w)); } else { c.moveTo(X(i), Y(p.w)); pen = true; }
      last = i;
    });
    c.stroke();
    c.beginPath(); c.arc(X(last), Y(hist[last].w), 3.5, 0, 2 * Math.PI); c.fill();
    // the time axis: -60 s under the left edge, now under the right edge, a tick at each
    c.strokeStyle = colour.muted; c.lineWidth = 1;
    [left, right].forEach(function (x) {
      c.beginPath(); c.moveTo(Math.round(x) + 0.5, bot); c.lineTo(Math.round(x) + 0.5, bot + 4); c.stroke();
    });
    if (!compact) {
      var ty = h - fs * 0.55;
      c.fillStyle = colour.muted;
      c.textAlign = "left"; c.fillText("-60 s", left, ty);
      c.textAlign = "right"; c.fillText("now", right, ty);
    }
  }

  // ---- one poll ----------------------------------------------------------------------------
  // What is on the other end, in the words the bridge chose (it is the only part that knows). The page never
  // decides this from the data: a recorded sequence says it is not live, a link that is down says so, and nothing
  // is ever called live unless the bridge read it just now.
  function sourceOf(s, up) {
    var src = s && s.source;
    if (s && (s.fake || (src && src.kind === "recorded"))) {
      // A recording may carry its own dated label ("Recorded 2026-12-11, QEMU on a laptop"); anything else gets the banner.
      var own = src && typeof src.label === "string" && DATED.test(src.label) ? src.label : RECORDED;
      return { kind: "recorded", label: own };
    }
    if (!up) { return { kind: "none", label: s ? NO_LINK : "waiting for /world" }; }
    if (src && src.kind === "directory") { return { kind: "live", label: "live: /world on this machine" }; }
    return { kind: "live", label: src && src.label ? src.label : "live: /world" };
  }

  function captionFor(s, kind) {
    return kind !== "live" ? "" : s.measured === "QEMU" ? CAPTION_QEMU : s.measured === "host" ? CAPTION_HOST
         : CAPTION_NONE;
  }

  function common(s) {
    var up = !!(s && s.connected), b = document.body.classList, src = sourceOf(s, up);
    b.remove("waiting");
    b.toggle("down", !up);
    b.toggle("recorded", src.kind === "recorded");
    b.toggle("stopped", up && s.stop === "STOPPED");
    b.toggle("stale", up && !!s.stale);
    if ($("conn")) { $("conn").hidden = up; }
    document.title = baseTitle + (src.kind === "recorded" ? " (recorded, not live)" : "");
    if ($("source")) { $("source").dataset.kind = src.kind; sourceLabel($("source-label"), src.label); }
    if (s) {
      text($("caption"), captionFor(s, src.kind));
      // The label comes from the timing file (`where`), never from a flag. A recorded sequence measured
      // nothing, so it says so and never "measured"; an unlabelled file says so.
      text($("measured"), src.kind === "recorded" ? "recorded, not live" : !up ? "" : s.measured
           ? "measured " + (s.measured === "host" ? "on host" : "in QEMU") : "origin not stated");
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
    var fonts = loadFonts(), ready = Promise.race([fonts, new Promise(function (r) { setTimeout(r, 1500); })]);
    ready.then(function () { drawTrace(); });
    // The page measures its own fitting (rows, lane heads, tiles), and a measure made with a stand-in font is wrong
    // once the real one is in: fit again whenever the fonts finish, even after the 1.5 s the first draw waits.
    fonts.then(function () { drawTrace(); if (WFS.onFonts) { WFS.onFonts(); } });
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
