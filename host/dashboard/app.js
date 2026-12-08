/* WorldFS dashboard page. Display only: it reads /api/state and /api/frame.jpg and sends
   nothing else. Every string from the server goes in with textContent, never as markup:
   object names come from vision-model labels. No framework, no build step. */
"use strict";
(function () {
  var POLL_MS = 500;      // state, 2 Hz
  var FRAME_MS = 80;      // camera image, about 12 fps
  var q = location.search;      // ?t=17 freezes the fake stream at second 17 (fake mode only)
  var WORD = { healthy: "ok", restarting: "restarting", starting: "starting", degraded: "degraded",
               dead: "dead", absent: "absent", unknown: "unknown" };
  var PROCS = ["tree", "referee", "plan", "ctrl", "armdrv", "safety", "scene", "eyes", "ask"];

  function $(id) { return document.getElementById(id); }
  function text(el, s) { if (el.textContent !== s) { el.textContent = s; } }
  function make(tag, cls, s) {
    var el = document.createElement(tag);
    if (cls) { el.className = cls; }
    if (s !== undefined) { el.textContent = s; }
    return el;
  }

  // ---- process lights: nine fixed rows, built once --------------------------------------
  var lights = {};
  PROCS.forEach(function (name) {
    var li = make("li"), word = make("span", "word", "unknown");
    li.append(make("span", "dot"), make("span", "name", name), word);
    li.dataset.state = "unknown";
    $("lights").append(li);
    lights[name] = { li: li, word: word };
  });

  function renderLights(list) {
    list.forEach(function (p) {
      var l = lights[p.name];
      if (!l) { return; }
      l.li.dataset.state = WORD[p.state] ? p.state : "unknown";
      text(l.word, WORD[p.state] || "unknown");
    });
  }

  // ---- tree: rebuilt only when the set of rows changes -----------------------------------
  var sig = "", known = {}, rowEls = {}, firstTree = true;

  function buildTree(rows) {
    var root = $("tree"), lists = { "": root }, parents = {}, seen = {};
    root.textContent = "";
    rowEls = {};
    rows.forEach(function (r) {
      var cut = r.path.lastIndexOf("/"), pp = cut < 0 ? "" : r.path.slice(0, cut);
      var host = lists[pp];
      if (!host && parents[pp]) {
        host = lists[pp] = make("ul");
        parents[pp].append(host);
      }
      if (!host) { return; }
      var li = make("li", r.kind), row = make("div", "row");
      var mass = make("span", "mass"), state = make("span", "state");
      row.append(make("span", "name", r.name), state, mass);
      li.append(row);
      if (!firstTree && !known[r.path]) { li.classList.add("enter"); }
      host.append(li);
      parents[r.path] = li;
      rowEls[r.path] = { li: li, mass: mass, state: state, kind: r.kind };
      seen[r.path] = true;
    });
    known = seen;
    firstTree = false;
  }

  function renderTree(rows) {
    var s = rows.map(function (r) { return r.path + "|" + r.kind; }).join("\n");
    if (s !== sig) { buildTree(rows); sig = s; }
    rows.forEach(function (r) {
      var e = rowEls[r.path];
      if (!e) { return; }
      text(e.mass, r.mass || "");
      var st = r.state && r.state !== "visible" ? r.state : "";   // say only what is unusual
      text(e.state, st);
      e.li.classList.toggle("moving", r.state === "moving" || r.state === "held");
    });
  }

  // ---- header, banner, footer ----------------------------------------------------------
  var bannerKey = "", bannerHide = 0;

  function renderBanner(b) {
    var el = $("banner");
    if (b && b.text) {
      var key = b.kind + "|" + b.text;
      if (key !== bannerKey) {
        text($("banner-kind"), b.kind || "refused");
        text($("banner-text"), b.text);
        bannerKey = key;
      }
      clearTimeout(bannerHide);
      el.classList.add("show");
      // The server holds the sentence for hold_s; this only covers the page missing the end.
      bannerHide = setTimeout(function () { el.classList.remove("show"); },
                              Math.max(0, (b.hold_s - b.age_s) * 1000) + POLL_MS);
    } else {
      el.classList.remove("show");
      bannerKey = "";
    }
  }

  function render(s) {
    var up = !!(s && s.connected);
    var b = document.body.classList;
    b.toggle("down", !up);
    b.toggle("stopped", up && s.stop === "STOPPED");
    b.toggle("stale", up && !!s.stale);
    $("conn").hidden = up;
    $("fake").hidden = !(s && s.fake);
    $("fakenote").hidden = !(s && s.fake);
    document.title = "WorldFS" + (s && s.fake ? " (FAKE DATA)" : "");
    if (s) { text($("clock"), s.clock || ""); }
    if (!up) {
      ["mode", "stop", "scene", "arm", "loop", "last"].forEach(function (id) { text($(id), ""); });
      $("cam").hidden = true;
      $("nocam").hidden = true;
      renderLights(PROCS.map(function (n) { return { name: n, state: "unknown" }; }));
      renderTree([]);
      renderBanner(null);
      frameAvail = false;
      return;
    }
    text($("mode"), "mode: " + (s.mode || "unknown"));
    var st = $("stop");
    text(st, "stop: " + (s.stop || "unknown"));
    st.classList.toggle("stopped", s.stop === "STOPPED");
    var sc = $("scene");
    text(sc, s.stale ? "scene " + s.scene_age_s + " s old" : "");
    sc.classList.toggle("stale", !!s.stale);
    text($("arm"), s.arm ? "arm: " + s.arm : "");
    var lp = s.loop;
    text($("loop"), lp ? "loop " + (lp.hz ? lp.hz + " Hz  " : "") +
         (lp.worst_us != null ? "worst late " + lp.worst_us + " us  " : "") +
         (lp.overruns != null ? "overruns " + lp.overruns : "") : "");
    text($("last"), s.last_event || s.event || "");
    renderLights(s.processes);
    renderTree(s.tree);
    renderBanner(s.banner);
    frameAvail = !!(s.frame && s.frame.available);
    $("nocam").hidden = frameAvail;
  }

  function poll() {
    fetch("api/state" + q, { cache: "no-store" })
      .then(function (r) { return r.json(); })
      .then(render, function () { render(null); })
      .then(function () { setTimeout(poll, POLL_MS); });
  }

  // ---- camera image: swap in each new frame once it has loaded -----------------------------
  var frameAvail = false, frameN = 0;

  function nextFrame() {
    if (!frameAvail) { setTimeout(nextFrame, POLL_MS); return; }
    var im = new Image();
    im.onload = function () {
      var old = $("cam");
      im.id = "cam";
      im.alt = old.alt;
      old.replaceWith(im);
      setTimeout(nextFrame, FRAME_MS);
    };
    im.onerror = function () { $("cam").hidden = true; setTimeout(nextFrame, POLL_MS); };
    im.src = "api/frame.jpg" + (q ? q + "&" : "?") + "n=" + (++frameN);
  }

  poll();
  nextFrame();
})();
