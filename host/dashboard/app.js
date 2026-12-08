/* WorldFS dashboard page: the tree, the camera view, the banner, the header and the last event.
   Display only: it reads /api/state and /api/frame.jpg and sends nothing else. Every string from
   the server goes in with textContent, never as markup: object names come from vision-model
   labels. Shared parts (lights, loop numbers, trace) are in common.js. */
"use strict";
(function () {
  var $ = WFS.$, make = WFS.make, text = WFS.text;
  var FADE_MS = 150;                  // ui-design 4.4: a row fades out, then in at its new place
  var FRAME_MS = 80;                  // camera image, about 12 fps
  var calm = window.matchMedia("(prefers-reduced-motion: reduce)");

  // ---- tree: rebuilt only when the set of rows changes -------------------------------------
  var sig = "", known = {}, rowEls = {}, firstTree = true, leaving = 0, wanted = [];

  function sigOf(rows) {
    return rows.map(function (r) { return r.path + "|" + r.kind; }).join("\n");
  }

  function buildTree(rows) {
    var root = $("tree"), lists = { "": root }, parents = {}, seen = {};
    root.textContent = "";
    rowEls = {};
    rows.forEach(function (r) {
      var cut = r.path.lastIndexOf("/"), pp = cut < 0 ? "" : r.path.slice(0, cut);
      var host = lists[pp];
      if (!host && parents[pp]) {
        host = lists[pp] = make("ul");
        host.setAttribute("role", "list");
        parents[pp].append(host);
      }
      if (!host) { return; }
      var li = make("li", r.kind), row = make("div", "row");
      var mass = make("span", "mass tk"), state = make("span", "state");
      row.append(make("span", "name", r.name), state, mass);
      li.append(row);
      if (!firstTree && !known[r.path]) { li.classList.add("enter"); }
      host.append(li);
      parents[r.path] = li;
      rowEls[r.path] = { li: li, mass: mass, state: state };
      seen[r.path] = true;
    });
    known = seen;
    firstTree = false;
  }

  function values(rows) {
    rows.forEach(function (r) {
      var e = rowEls[r.path];
      if (!e) { return; }
      text(e.mass, r.mass || "");
      text(e.state, r.state && r.state !== "visible" ? r.state : "");   // say only the unusual
      e.li.classList.toggle("moving", r.state === "moving" || r.state === "held");
    });
  }

  // Rows that vanish, outermost first: a place that goes takes its rows with it.
  function goneRows(rows) {
    var now = {};
    rows.forEach(function (r) { now[r.path] = true; });
    return Object.keys(known).filter(function (p) {
      if (now[p]) { return false; }
      var cut = p.lastIndexOf("/");
      return cut < 0 || known[p.slice(0, cut)] === undefined || now[p.slice(0, cut)];
    });
  }

  function settle(rows) {
    var s = sigOf(rows);
    if (s !== sig) { buildTree(rows); sig = s; }
    values(rows);
  }

  function renderTree(rows) {
    wanted = rows;
    if (leaving) { return; }                    // the fade-out timer draws the latest rows
    var gone = rows.length && sigOf(rows) !== sig && !firstTree ? goneRows(rows) : [];
    if (gone.length && !calm.matches) {
      gone.forEach(function (p) { if (rowEls[p]) { rowEls[p].li.classList.add("leave"); } });
      leaving = setTimeout(function () { leaving = 0; settle(wanted); }, FADE_MS);
      return;
    }
    settle(rows);
  }

  // ---- refusal banner ----------------------------------------------------------------------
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
                              Math.max(0, (b.hold_s - b.age_s) * 1000) + WFS.POLL_MS);
    } else {
      el.classList.remove("show");
      bannerKey = "";
    }
  }

  // ---- last event: time, result word, text -------------------------------------------------
  var RESULT = /^(\S+)\s+(ok|refused|failed)\s+(.*)$/;

  function renderLast(line) {
    var m = RESULT.exec(line || "");
    text($("last-time"), m ? m[1] : "");
    text($("last-result"), m ? m[2] : "");
    $("last-result").className = m ? m[2] : "";
    text($("last-text"), m ? m[3] : line || "");
  }

  // ---- one poll ----------------------------------------------------------------------------
  var frameAvail = false, frameN = 0;

  function render(s, up) {
    if (s) { text($("clock"), s.clock || ""); }
    if (!up) {
      ["mode", "stop", "scene", "arm", "view-state"].forEach(function (id) { text($(id), ""); });
      ["kv-mode", "kv-stop", "arm", "view-state"].forEach(function (id) { $(id).hidden = true; });
      renderLast("");
      renderTree([]);
      renderBanner(null);
      frameAvail = false;
      noCamera(true, s);
      return;
    }
    var stopped = s.stop === "STOPPED";
    $("cam").alt = "Camera view of the bench and the arm" + (s.fake ? " (FAKE DATA)" : "");
    $("kv-mode").hidden = $("kv-stop").hidden = false;
    text($("mode"), s.mode || "unknown");
    text($("stop"), s.stop || "unknown");
    $("stop").classList.toggle("stopped", stopped);
    text($("scene"), s.stale ? "scene " + s.scene_age_s + " s old" : "");
    text($("arm"), s.arm ? "arm: " + s.arm : "");
    $("arm").hidden = !s.arm;
    var vs = stopped ? "STOPPED" : s.stale ? "scene " + s.scene_age_s + " s old" : "";
    text($("view-state"), vs);
    $("view-state").hidden = !vs;
    $("view-state").className = "chip" + (stopped ? " stopped" : s.stale ? " stale" : "");
    renderLast(s.last_event || s.event);
    renderTree(s.tree);
    renderBanner(s.banner);
    frameAvail = !!(s.frame && s.frame.available);
    noCamera(!frameAvail, s);
  }

  function noCamera(on, s) {
    $("nocam").hidden = !on;
    $("view").classList.toggle("nolink", on);
    if (on) {
      $("cam").hidden = true;
      text($("nocam-hint"), s && s.fake ? "fake mode: no rendered frames installed yet"
                                         : "no frames received from the plant");
    }
  }

  // ---- camera image: swap in each new frame once it has loaded -----------------------------
  function nextFrame() {
    if (!frameAvail) { setTimeout(nextFrame, WFS.POLL_MS); return; }
    var im = new Image();
    im.onload = function () {
      var old = $("cam");
      im.id = "cam";
      im.alt = old.alt;
      old.replaceWith(im);
      setTimeout(nextFrame, FRAME_MS);
    };
    im.onerror = function () { $("cam").hidden = true; setTimeout(nextFrame, WFS.POLL_MS); };
    var q = WFS.query;
    im.src = "api/frame.jpg" + (q ? q + "&" : "?") + "n=" + (++frameN);
  }

  WFS.start(render);
  nextFrame();
})();
