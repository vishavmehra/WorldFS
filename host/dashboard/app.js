/* WorldFS dashboard page: the safety plate, the move ribbon, the world board or camera view, the
   object ledger and the command log. Display only: it reads /api/state and /api/frame.jpg and
   sends nothing else. Every string from the server goes in with textContent, never as markup:
   object names come from vision-model labels. Shared parts (poll, lights, trace) are in common.js. */
"use strict";
(function () {
  var $ = WFS.$, make = WFS.make, text = WFS.text;
  var FADE_MS = 150;                  // ui-design 4.4: a row fades out, then in at its new place
  var FLY_MS = 420;                   // an object travelling between places: the one long motion
  var FRAME_MS = 80;                  // camera image, about 12 fps
  var EASE = "cubic-bezier(0.23, 1, 0.32, 1)";
  var calm = window.matchMedia("(prefers-reduced-motion: reduce)");
  var MOVING = /^moving (\S+) -> (\S+)$/;                      // the arm line while a job runs
  var CMD = /^mv (\S+) -> (\S+)(?:\s+([A-Z][A-Z0-9]+))?\s*(.*)$/;   // a command as the log prints it
  var LAST = /^(\d\d:\d\d:\d\d)\s+(ok|refused|failed)\s+(.*)$/;
  var KIND = Object.assign(Object.create(null), { moved: "ok", refused: "bad", stop: "bad", proc: "warn" });

  function cut(path) {
    var i = path.lastIndexOf("/");
    return { dir: i < 0 ? "" : path.slice(0, i), base: path.slice(i + 1) };
  }
  function num(x) { return typeof x === "number" && isFinite(x) ? x : null; }

  // ---- safety plate and header facts -------------------------------------------------------
  function renderSafety(s, up) {
    var st = !up ? "unknown" : s.stop === "STOPPED" ? "stopped" : s.stop === "clear" ? "armed" : "unknown";
    $("safety").dataset.state = st;
    text($("safety-word"), st === "armed" ? "ARMED" : st === "stopped" ? "STOPPED" : up ? "UNKNOWN" : "NO LINK");
    text($("safety-sub"), st === "armed" ? "emergency stop clear" : st === "stopped" ? "emergency stop set"
                          : up ? "stop state not reported" : "no connection");
    text($("mode"), up ? (s.mode || "unknown") : "-");
    var age = up ? num(s.scene_age_s) : null;
    text($("scene"), up && s.scene_objects != null
         ? s.scene_objects + (s.scene_objects === 1 ? " object" : " objects") + (age != null ? ", " + age + " s old" : "")
         : "-");
    text($("queue"), up && s.queue != null ? s.queue + " waiting" : "-");
  }

  // ---- the move ribbon: what is happening, to which object, from where to where ------------
  var moveKey = "", moveT0 = 0, announced = "";

  function route(path) { return path ? cut(path) : { dir: "", base: "" }; }

  function ribbon(s, up) {
    var r = { kind: "idle", label: "READY", obj: "", from: "", to: "", meta: "", code: "", why: "", timer: "" };
    var mv = up ? MOVING.exec(s.arm || "") : null;
    var lastLog = up ? (s.log || []).filter(function (e) { return e.kind === "refused"; }).pop() : null;
    var last = up ? LAST.exec(s.last_event || "") : null;
    if (!up) {
      r.kind = "down"; r.label = "NO CONNECTION";
    } else if (s.stop === "STOPPED") {
      var stopEv = (s.log || []).filter(function (e) { return e.kind === "stop"; }).pop();
      r.kind = "stopped"; r.label = "EMERGENCY STOP"; r.obj = s.arm || "holding position";
      r.why = (stopEv ? "The emergency stop was set at " + stopEv.time + ". " : "The emergency stop is set. ") +
              "Clear it to continue.";
    } else if (s.banner && s.banner.text) {
      var c = CMD.exec(lastLog ? lastLog.text : "") || [];
      var from = route(c[1]);
      r.kind = "refused"; r.label = (s.banner.kind || "refused").toUpperCase(); r.obj = from.base;
      r.from = from.dir; r.to = c[2] || ""; r.code = c[3] || ""; r.why = s.banner.text;
    } else if (mv) {
      var m = route(mv[1]);
      r.kind = "move"; r.label = "MOVING"; r.obj = m.base; r.from = m.dir; r.to = mv[2];
    } else if (last) {
      var d = CMD.exec(last[3]);
      r.label = last[2] === "ok" ? "LAST MOVE" : "LAST " + last[2].toUpperCase();
      r.kind = last[2] === "ok" ? "idle" : "lastbad";
      r.timer = last[1];
      if (d) {
        var o = route(d[1]);
        r.obj = o.base; r.from = o.dir; r.to = d[2];
        if (last[2] === "ok") { r.meta = (d[3] ? d[3] + " " : "") + d[4]; } else { r.code = d[3] || ""; }
      } else { r.obj = last[3]; }
    } else if (up) {
      r.obj = "no commands yet";
    }
    var key = r.kind + "|" + r.obj + "|" + r.to + "|" + r.why;
    if (r.kind === "move") {
      if (key !== moveKey) { moveKey = key; moveT0 = performance.now(); }
      r.timer = ((performance.now() - moveT0) / 1000).toFixed(1) + " s";
    } else { moveKey = ""; }
    return { r: r, key: key };
  }

  function renderRibbon(s, up) {
    var o = ribbon(s, up), r = o.r, el = $("ribbon");
    el.dataset.kind = r.kind;
    text($("r-label"), r.label);
    text($("r-timer"), r.timer);
    text($("r-obj"), r.obj);
    text($("r-from"), r.from);
    text($("r-to"), r.to);
    $("r-route").hidden = !r.to;
    text($("r-meta"), r.meta);
    $("r-metarow").hidden = !r.meta;
    text($("r-code"), r.code);
    $("r-code").hidden = !r.code;
    text($("r-why-text"), r.why);
    $("r-why").hidden = !r.why;
    $("r-why").dataset.kind = r.kind;
    // One announcement per change, not one per poll: the timer must not talk every half second.
    var say = r.label + (r.obj ? " " + r.obj : "") + (r.to ? (r.from ? " from " + r.from : "") + " to " + r.to : "") +
              (r.why ? ". " + r.why : "");
    if (o.key !== announced) { announced = o.key; text($("announce"), say); }
    return r;
  }

  // ---- the world board: places as lanes, objects as tiles, moves as motion -----------------
  var tiles = new Map(), boardSig = "", boardFirst = true;

  function model(rows) {
    var lanes = [], lane = null, totes = new Map();
    rows.forEach(function (r) {
      if (r.depth === 0 && r.kind === "place") {
        lane = { name: r.name, path: r.path, objs: [], totes: [] };
        lanes.push(lane);
      } else if (r.depth === 0) {
        if (!lane || lane.path !== "") { lane = { name: "world", path: "", objs: [], totes: [] }; lanes.push(lane); }
        lane.objs.push(r);
      } else if (!lane) {
        return;
      } else if (r.kind === "place") {
        var t = { name: r.path.slice(lane.path.length + 1), path: r.path, objs: [] };
        lane.totes.push(t);
        totes.set(r.path, t);
      } else {
        var home = totes.get(cut(r.path).dir);
        (home ? home.objs : lane.objs).push(r);
      }
    });
    return lanes;
  }

  function tileKey(r, seen) {
    var n = seen.get(r.name) || 0;
    seen.set(r.name, n + 1);
    return n ? r.name + "#" + n : r.name;
  }

  function tile(r, key, fresh) {
    var el = tiles.get(key);
    if (!el) {
      el = make("div", "tile");
      el.append(make("span", "nm"), make("span", "ms"), make("span", "st"));
      tiles.set(key, el);
      if (fresh && !calm.matches) { el.classList.add("arrive"); }
    }
    el.dataset.path = r.path;
    text(el.children[0], r.name);
    text(el.children[1], r.mass || "");
    var st = r.state && r.state !== "visible" ? r.state : "";
    text(el.children[2], st);
    el.classList.toggle("moving", r.state === "moving" || r.state === "held");
    el.classList.toggle("quiet", !!st && !(r.state === "moving" || r.state === "held"));
    return el;
  }

  function buildBoard(rows, dest, objName) {
    var board = $("board"), seen = new Map(), used = new Set(), first = new Map();
    tiles.forEach(function (el, k) { first.set(k, place(el)); });
    var frag = document.createDocumentFragment();
    model(rows).forEach(function (ln) {
      var sec = make("section", "lane"), body = make("div", "lane-body");
      sec.dataset.path = ln.path;
      var count = ln.objs.length + ln.totes.reduce(function (a, t) { return a + t.objs.length; }, 0);
      var head = make("h3", "lane-head");
      head.append(make("span", "ln", ln.name), make("span", "cnt", String(count)));
      ln.objs.forEach(function (r) { var k = tileKey(r, seen); used.add(k); body.append(tile(r, k, !boardFirst)); });
      ln.totes.forEach(function (t) {
        var box = make("div", "tote"), tb = make("div", "tote-body");
        box.dataset.path = t.path;
        box.append(make("p", "tote-name", t.name), tb);
        t.objs.forEach(function (r) { var k = tileKey(r, seen); used.add(k); tb.append(tile(r, k, !boardFirst)); });
        if (!t.objs.length && dest !== t.path) { tb.append(make("p", "none", "empty")); }
        body.append(box);
      });
      if (!ln.objs.length && !ln.totes.length) { body.append(make("p", "none", "empty")); }
      sec.append(head, body);
      frag.append(sec);
    });
    tiles.forEach(function (el, k) { if (!used.has(k)) { tiles.delete(k); } });
    board.replaceChildren(frag);
    if (dest) {                                     // the place an object is on its way to
      var spot = board.querySelector('[data-path="' + CSS.escape(dest) + '"]');
      var into = spot && (spot.querySelector(".tote-body") || spot.querySelector(".lane-body"));
      if (into) {
        var none = into.querySelector(".none");
        if (none) { none.remove(); }
        var slot = make("div", "slot");
        slot.append(make("span", "nm", objName || "object"), make("span", "st", "arriving"));
        into.append(slot);
      }
    }
    if (!calm.matches && !boardFirst) { fly(first); }
    boardFirst = false;
  }

  // Where a tile is on the board itself: the board moving as a whole (the ribbon above it growing,
  // the page scrolling) is not a tile moving, so it must not make every tile fly.
  function place(el) {
    var r = el.getBoundingClientRect(), b = $("board"), o = b.getBoundingClientRect();
    return { left: r.left - o.left + b.scrollLeft, top: r.top - o.top + b.scrollTop };
  }

  // First-Last-Invert-Play: an object that changed place glides from where it was to where it is.
  function fly(first) {
    tiles.forEach(function (el, k) {
      var a = first.get(k);
      if (!a) { return; }
      var b = place(el), dx = a.left - b.left, dy = a.top - b.top;
      if (Math.abs(dx) + Math.abs(dy) < 3) { return; }
      el.classList.add("flying");
      var an = el.animate([{ transform: "translate(" + dx + "px," + dy + "px)" }, { transform: "none" }],
                          { duration: FLY_MS, easing: EASE });
      an.onfinish = an.oncancel = function () { el.classList.remove("flying"); };
    });
  }

  function renderBoard(rows, dest, objName) {
    var sig = rows.map(function (r) { return [r.path, r.kind, r.mass, r.state].join("|"); }).join("\n") + "\n>" + dest;
    if (sig === boardSig) { return; }
    boardSig = sig;
    buildBoard(rows, dest, objName);
  }

  // The object a refusal is about gets a red edge on the board, so the sentence has a place to point at.
  function markRefused(path) {
    tiles.forEach(function (el) { el.classList.toggle("refused", !!path && el.dataset.path === path); });
  }

  // ---- camera view: labelled boxes over a frame, from whatever the source can place -------
  function renderBoxes(rows) {
    var host = $("boxes"), list = [];
    rows.forEach(function (r) {
      var b = r.box;
      if (!Array.isArray(b) || b.length !== 4) { return; }
      var v = b.map(num);
      if (v.some(function (x) { return x === null || x < 0 || x > 1; }) || v[2] <= 0 || v[3] <= 0) { return; }
      list.push({ r: r, v: v });
    });
    var sig = list.map(function (o) { return o.r.path + o.r.state + o.v.join(","); }).join(";");
    if (host.dataset.sig === sig) { return; }
    host.dataset.sig = sig;
    host.replaceChildren();
    list.forEach(function (o) {
      var box = make("div", "box" + (o.r.state === "moving" ? " moving" : ""));
      box.style.left = o.v[0] * 100 + "%"; box.style.top = o.v[1] * 100 + "%";
      box.style.width = o.v[2] * 100 + "%"; box.style.height = o.v[3] * 100 + "%";
      box.append(make("span", "bl", o.r.name + (o.r.state && o.r.state !== "visible" ? " " + o.r.state : "")));
      host.append(box);
    });
  }

  // ---- ledger: the same objects as a ruled list, rebuilt only when the rows change --------
  var sig = "", known = new Set(), rowEls = new Map(), firstTree = true, leaving = 0, wanted = [];

  function sigOf(rows) { return rows.map(function (r) { return r.path + "|" + r.kind; }).join("\n"); }

  function buildTree(rows) {
    var root = $("tree"), lists = new Map([["", root]]), parents = new Map(), seen = new Set();
    root.textContent = "";
    rowEls = new Map();
    rows.forEach(function (r) {
      var pp = cut(r.path).dir, host = lists.get(pp);
      if (!host && parents.has(pp)) {
        host = make("ul");
        host.setAttribute("role", "list");
        lists.set(pp, host);
        parents.get(pp).append(host);
      }
      if (!host) { return; }
      var li = make("li", r.kind), row = make("div", "row");
      var mass = make("span", "mass tk"), state = make("span", "state");
      row.append(make("span", "name", r.name), state, mass);
      li.append(row);
      if (!firstTree && !known.has(r.path)) { li.classList.add("enter"); }
      host.append(li);
      parents.set(r.path, li);
      rowEls.set(r.path, { li: li, mass: mass, state: state });
      seen.add(r.path);
    });
    known = seen;
    firstTree = false;
  }

  function values(rows) {
    rows.forEach(function (r) {
      var e = rowEls.get(r.path);
      if (!e) { return; }
      text(e.mass, r.mass || "");
      text(e.state, r.state && r.state !== "visible" ? r.state : "");   // say only the unusual
      e.li.classList.toggle("moving", r.state === "moving" || r.state === "held");
    });
  }

  // Rows that vanish, outermost first: a place that goes takes its rows with it.
  function goneRows(rows) {
    var now = new Set(rows.map(function (r) { return r.path; }));
    return Array.from(known).filter(function (p) {
      if (now.has(p)) { return false; }
      var up = cut(p).dir;
      return up === "" || !known.has(up) || now.has(up);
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
      gone.forEach(function (p) { if (rowEls.has(p)) { rowEls.get(p).li.classList.add("leave"); } });
      leaving = setTimeout(function () { leaving = 0; settle(wanted); }, FADE_MS);
      return;
    }
    settle(rows);
  }

  // ---- command log, newest first ------------------------------------------------------------
  var logSig = "";

  function renderLog(list) {
    var rows = list.slice().reverse(), s = JSON.stringify(rows);
    $("log-empty").hidden = rows.length > 0;
    if (s === logSig) { return; }
    logSig = s;
    var ol = $("log");
    ol.replaceChildren();
    rows.forEach(function (e, i) {
      var li = make("li", "ev " + (KIND[e.kind] || ""));
      if (i === 0 && !calm.matches) { li.classList.add("enter"); }
      li.append(make("span", "tm", e.time), make("span", "kd", e.kind), make("span", "tx", e.text));
      ol.append(li);
    });
  }

  // ---- what the stage shows when there is no board to show ----------------------------------
  function note(title, body) {
    var on = !!title;
    $("note").hidden = !on;
    if (on) { text($("note-title"), title); text($("note-text"), body || ""); }
  }

  var frameAvail = false, frameN = 0;

  function renderStage(s, up, r) {
    var cam = up && s.frame && s.frame.available, rows = up ? s.tree : [];
    var empty = up && !cam && rows.length === 0;
    frameAvail = !!cam;
    $("view").dataset.view = !up ? "down" : cam ? "camera" : empty ? "empty" : "board";
    $("camera").hidden = !cam;
    $("board").hidden = !up || cam || empty;
    if (!up) {
      note("no connection to WorldFS",
           "This page shows only what it reads from /world. Nothing is shown until the link is back.");
      renderBoard([], "", "");
    } else if (empty) {
      note("empty world", "Objects appear when the camera sees them.");
    } else { note("", ""); }
    if (up && !cam && !empty) {
      var mv = MOVING.exec(s.arm || "");
      renderBoard(rows, mv ? mv[2] : "", r.obj);
    }
    if (cam) { renderBoxes(rows); }
    var src = !up ? "" : cam ? (s.frame.source === "desk" ? "CAMERA /world/desk" : "SIMULATED CAMERA")
                               : "WORLD BOARD  no camera link";
    text($("view-src"), src);
    $("view-src").hidden = !src;
    var fa = cam ? num(s.frame.age_s) : null;
    text($("view-age"), fa != null ? "frame " + fa.toFixed(1) + " s old" : "");
    $("view-age").hidden = fa == null;
    var stale = up && s.stale;
    var lim = up ? num(s.stale_limit_s) : null, age = up ? num(s.scene_age_s) : null;
    $("stale").hidden = !stale;
    if (stale) { text($("stale-note"), "The scene is " + age + " s old. Requests are refused after " + lim + " s."); }
    $("cam").alt = "Camera view of the bench and the arm" + (s.fake ? " (FAKE DATA)" : "");
  }

  // ---- one poll ----------------------------------------------------------------------------
  function render(s, up) {
    s = s || {};
    text($("clock"), s.clock || "");
    renderSafety(s, up);
    var r = renderRibbon(s, up);
    renderStage(s, up, r);
    markRefused(r.kind === "refused" ? (r.from ? r.from + "/" : "") + r.obj : "");
    renderTree(up ? s.tree : []);
    renderLog(up ? s.log || [] : []);
    $("tree-h").dataset.n = up ? s.tree.length : 0;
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
      if (im.naturalWidth && im.naturalHeight) {      // boxes are fractions of the frame: size the box layer to it
        $("frame").style.setProperty("--ar", String(im.naturalWidth / im.naturalHeight));
      }
      setTimeout(nextFrame, FRAME_MS);
    };
    im.onerror = function () { setTimeout(nextFrame, WFS.POLL_MS); };
    var q = WFS.query;
    im.src = "api/frame.jpg" + (q ? q + "&" : "?") + "n=" + (++frameN);
  }

  WFS.start(render);
  nextFrame();
})();
