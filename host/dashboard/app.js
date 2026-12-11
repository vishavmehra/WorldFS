/* WorldFS dashboard page: the safety plate, the move ribbon, the world board or camera view, the
   find /world ledger, the event log and the status text the guest prints. Display only: it reads /api/state and /api/frame.jpg and
   sends nothing else. Every string from the server goes in with textContent, never as markup:
   object names come from vision-model labels. Shared parts (poll, lights, trace) are in common.js. */
"use strict";
(function () {
  var $ = WFS.$, make = WFS.make, text = WFS.text;
  var FADE_MS = 150;                  // ui-design 4.4: a row fades out, then in at its new place
  var FLY_MS = 420;                   // an object travelling between places: the one long motion
  var FRAME_MS = 80;                  // camera image, about 12 fps
  var EASE = "cubic-bezier(0.23, 1, 0.32, 1)";
  var LONG_NAME = 14;                 // a name longer than this is set one size down, so it still fits
  var TILE_LONG = 17;                 // the same for a board tile, where the name shares its row with the mass
  var NAME_WIDE = 12;                 // a lane holding a name longer than this gets more room, so the name can break at a hyphen
  var MAX_EXTRA_REM = 3;              // the most height (in rem) a tile may grow by
  var SHARE = 2 / 3;                  // the busiest lane is sized for this share of all the objects, wherever they stand
  var CMD_LONG = 56;                  // a command longer than this is set a size down, to stay on one line
  var STOP_LONG = 28;                 // what the arm is doing while stopped may be this long and still be the big headline
  var DONE_S = 6;                     // a move that just finished is called MOVED for this long
  var AGED_S = 20;                    // a refusal this old is dimmed: it is no longer the news
  var calm = window.matchMedia("(prefers-reduced-motion: reduce)");
  var MOVING = /^moving (\S+) -> (\S+)$/;                      // the arm line while a job runs
  var CMD = /^mv (\S+) -> (\S+)(?:\s+([A-Z][A-Z0-9]+))?\s*(.*)$/;   // a command as the log prints it
  var LAST = /^(\d\d:\d\d:\d\d)\s+(ok|refused|failed)\s+(.*)$/;
  var KIND = Object.assign(Object.create(null), { moved: "ok", refused: "bad", stop: "bad", proc: "warn" });
  var MV = Object.assign(Object.create(null), { moved: 1, refused: 1 });     // the events that are a move command
  var NOT_UP = Object.assign(Object.create(null), { dead: 1, restarting: 1, starting: 1, degraded: 1 });

  function cut(path) {
    var i = path.lastIndexOf("/");
    return { dir: i < 0 ? "" : path.slice(0, i), base: path.slice(i + 1) };
  }
  function num(x) { return typeof x === "number" && isFinite(x) ? x : null; }
  function secs(x) { return x != null && x >= 10 ? Math.round(x) : x; }      // 0.07 s stays 0.07; 2794.83 s is 2795
  // Every "how long ago" on the page is the server's clock minus the time the event was logged, so it
  // always agrees with the log, and it is the same after a reload. Wall times are HH:MM:SS.
  function secOf(hms) {
    var m = /^(\d\d):(\d\d):(\d\d)/.exec(hms || "");
    return m ? +m[1] * 3600 + +m[2] * 60 + +m[3] : null;
  }
  function ago(now, then) {
    var a = secOf(now), b = secOf(then);
    if (a == null || b == null) { return null; }
    var d = a - b;
    return d < -60 ? d + 86400 : Math.max(0, d);        // a clock that wrapped past midnight; a hair of skew is zero
  }
  function agoText(d) {
    return d == null ? "" : d < 1 ? "just now" : d < 120 ? d + " s ago" : Math.floor(d / 60) + " min ago";
  }
  // Masses and sizes come from a class table and a depth estimate, not a scale: say so with a "~".
  function mass(r) { return r.mass ? "~" + r.mass : ""; }
  // The lane heads and the ledger print real paths: /world/shelf/gear, and a slash after a place in a lane head.
  function full(path, isPlace) { return "/world/" + path + (isPlace && path ? "/" : ""); }
  // A name or a path with a soft break after each hyphen, slash, underscore and dot: it wraps there and never in
  // the middle of a word. The <wbr> is an element we make; the name itself still goes in as a text node.
  function soft(el, s) {
    if (el.dataset.v === s) { return; }
    el.dataset.v = s;
    el.textContent = "";
    (s.match(/[^-\/_.]+[-\/_.]*|[-\/_.]+/g) || []).forEach(function (part, i) {
      if (i) { el.append(document.createElement("wbr")); }
      el.append(document.createTextNode(part));
    });
  }

  // ---- safety plate and header facts -------------------------------------------------------
  // When this page last heard from /world, and when it first found it silent. A page opened on a dead link
  // has never heard anything, so the count for "no link for n s" starts at its first failed poll.
  var lastUp = 0, downT0 = 0;

  function lostFor(s, now) {
    var n = num(s.lost_s);
    if (n == null) { n = (now - (lastUp || downT0 || now)) / 1000; }
    return Math.round(n);
  }

  function renderSafety(s, up, lost) {
    var st = !up ? "unknown" : s.stop === "STOPPED" ? "stopped" : s.stop === "clear" ? "armed" : "unknown";
    $("safety").dataset.state = st;
    text($("safety-word"), st === "armed" ? "ARMED" : st === "stopped" ? "STOPPED" : up ? "UNKNOWN" : "NO LINK");
    text($("safety-sub"), st === "armed" ? "emergency stop clear" : st === "stopped" ? "emergency stop set"
                          : up ? "stop state not reported" : lastUp || num(s.lost_s) != null ? "no link for " + lost + " s"
                          : "waiting for /world");
    text($("mode"), up ? (s.mode || "unknown") : "—");
    var age = up ? secs(num(s.scene_age_s)) : null;
    text($("scene"), up && s.scene_objects != null
         ? s.scene_objects + (s.scene_objects === 1 ? " object" : " objects") + (age != null ? ", " + age + " s old" : "")
         : "—");
    text($("queue"), up && s.queue != null ? s.queue + " waiting" : "—");
  }

  // ---- the move ribbon: what is happening, to which object, from where to where ------------
  var announced = "";

  function route(path) { return path ? cut(path) : { dir: "", base: "" }; }

  // The command as a person would have typed it: the filesystem is the interface.
  function cmdLine(from, to, rows) {
    if (!from || !to) { return ""; }
    var obj = (rows || []).some(function (r) { return r.path === to && r.kind === "object"; });
    return "mv " + full(from) + " " + full(to) + (obj ? "" : "/");
  }

  function ribbon(s, up) {
    var r = { kind: "quiet", label: "no commands yet", obj: "", from: "", to: "", cmd: "", line: "", arm: "", meta: "",
              code: "", why: "", timer: "", age: null, arrived: "" };
    var rows = up ? s.tree || [] : [];
    var mv = up ? MOVING.exec(s.arm || "") : null;
    var last = up ? LAST.exec(s.last_event || "") : null;
    var ban = up && s.banner && s.banner.text ? s.banner : null;
    var ev = up ? (s.log || []).filter(function (e) { return e.kind === "refused"; }).pop() : null;
    if (!up) {
      r.kind = "down"; r.label = "";
    } else if (s.stop === "STOPPED") {
      var stopEv = (s.log || []).filter(function (e) { return e.kind === "stop"; }).pop();
      r.kind = "stopped"; r.label = "EMERGENCY STOP"; r.obj = s.arm || "holding position";
      r.line = stopEv ? "stop " + stopEv.text : "";           // who set it, as the log says it
      r.why = (stopEv ? "The emergency stop was set at " + stopEv.time + ". " : "The emergency stop is set. ") +
              "Clear it to continue.";
    } else if (ban) {
      var c = CMD.exec(ev ? ev.text : last ? last[3] : "") || [];
      var from = route(c[1]);
      r.kind = "refused"; r.label = (ban.kind || "refused").toUpperCase(); r.obj = from.base;
      r.from = from.dir; r.to = c[2] || ""; r.cmd = cmdLine(c[1], c[2], rows); r.code = c[3] || "";
      r.why = ban.text; r.timer = ev ? "at " + ev.time : ""; r.age = ev ? ago(s.clock, ev.time) : null;
    } else if (mv) {
      var m = route(mv[1]);
      r.kind = "move"; r.label = "MOVING"; r.obj = m.base; r.from = m.dir; r.to = mv[2];
      r.cmd = cmdLine(mv[1], mv[2], rows);
      r.arm = s.arm; r.meta = s.queue != null ? "queue " + s.queue + " waiting" : "";
      if (num(s.move_s) != null) { r.timer = "elapsed " + s.move_s.toFixed(1) + " s"; }
    } else if (s.stale) {
      var age = secs(num(s.scene_age_s));
      r.kind = "stale"; r.label = "STALE"; r.obj = age != null ? age + " s old" : "not confirmed";
      r.line = s.scene_objects != null ? "scene " + s.scene_objects + (s.scene_objects === 1 ? " object" : " objects") +
                                         (age != null ? ", " + age + " s old" : "") : "";
      r.arm = s.arm || "unknown"; r.meta = s.queue != null ? "queue " + s.queue + " waiting" : "";
    } else if (last) {
      var d = CMD.exec(last[3]);
      r.timer = "at " + last[1];
      r.age = ago(s.clock, last[1]);
      r.kind = last[2] === "ok" ? "idle" : "refused";
      r.label = last[2] === "ok" ? "LAST MOVE" : last[2].toUpperCase();
      if (last[2] === "ok" && r.age != null && r.age < DONE_S) { r.kind = "done"; r.label = "MOVED"; }
      if (d) {
        var o = route(d[1]);
        r.obj = o.base; r.from = o.dir; r.to = d[2]; r.cmd = cmdLine(d[1], d[2], rows);
        if (last[2] === "ok") {
          r.arm = s.arm || "";
          r.meta = (d[3] ? d[3] + " " : "") + d[4];
          if (r.kind === "done") { r.arrived = d[2] + "/" + o.base; }
        }
        else { r.code = d[3] || ""; r.why = s.why || ""; if (!r.why) { r.meta = r.code; r.code = ""; } }
      } else { r.obj = last[3]; }
    }
    return { r: r, key: r.kind + "|" + r.obj + "|" + r.to + "|" + r.why };
  }

  function renderRibbon(s, up) {
    var o = ribbon(s, up), r = o.r, el = $("ribbon");
    el.dataset.kind = r.kind;
    text($("r-label"), r.label);
    text($("r-timer"), r.timer);
    text($("r-age"), agoText(r.age));
    el.dataset.aged = r.kind === "refused" && r.age != null && r.age >= AGED_S ? "1" : "0";
    text($("r-obj"), r.obj);
    $("r-obj").title = r.obj;
    // "holding position" is the whole headline of a stop, so it gets the big size a name would not
    $("r-obj").dataset.len = r.obj.length > (r.kind === "stopped" ? STOP_LONG : LONG_NAME) ? "long" : "short";
    text($("r-from"), r.from);
    text($("r-to"), r.to);
    $("r-route").hidden = !r.to;
    // The row under the headline is the command; with no command (stale, stopped) it carries a line of what the
    // source says instead, so there is never a blank band under the headline.
    var row = r.cmd || r.line;
    text($("r-cmd-text"), row);
    $("r-cmd").hidden = !row;
    $("r-cmd").dataset.mode = r.cmd ? "cmd" : "info";
    $("r-cmd").dataset.len = row.length > CMD_LONG ? "long" : "short";
    text($("r-arm"), r.arm);
    $("r-arm").title = r.arm;
    $("r-armrow").hidden = !r.arm;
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

  // ---- the notice row under the header: quiet when all is well, a band when a process is down or stale ----
  var down = Object.create(null);

  // How long it has been so: from the log row that announced it, so the strip and the row agree; failing
  // that, from the first poll that saw it, still on the server's clock.
  function downFor(s, name, state) {
    var ev = (s.log || []).filter(function (e) { return e.kind === "proc" && e.text === "wfs-" + name + " " + state; }).pop();
    var n = ev ? ago(s.clock, ev.time) : null;
    return n != null ? n : ago(s.clock, down[name].t0);
  }

  function renderAlert(s, up) {
    var procs = up ? s.processes || [] : [];
    var list = procs.filter(function (p) { return NOT_UP[p.state]; });
    Object.keys(down).forEach(function (k) {
      if (!list.some(function (p) { return p.name === k; })) { delete down[k]; }
    });
    list.forEach(function (p) {
      if (!down[p.name] || down[p.name].state !== p.state) { down[p.name] = { state: p.state, t0: s.clock }; }
    });
    var dead = list.some(function (p) { return p.state === "dead"; });
    var stale = up && !!s.stale;
    // The level is about processes only; a stale scene is its own flag, so the text on the left (the process
    // count) is never recoloured by a fact that is not about processes.
    $("alert").dataset.level = dead ? "dead" : list.length ? "warn" : "ok";
    $("alert").dataset.stale = stale ? "1" : "0";
    var count = function (state) { return procs.filter(function (p) { return p.state === state; }).length; };
    text($("alert-kind"), list.length ? "PROCESS" : "PROCESSES");
    text($("alert-text"), list.length ? list.map(function (p) {
      var n = downFor(s, p.name, p.state);
      return "wfs-" + p.name + " " + p.state + (p.state === "dead" ? " for " : ", ") + (n == null ? "?" : n) + " s";
    }).join("; ") : !procs.length ? "" : count("healthy") + " healthy" + (count("absent") ? ", " + count("absent") + " absent" : "") +
                                          (count("unknown") ? ", " + count("unknown") + " not reported" : ""));
    $("stale").hidden = !stale;
    if (stale) {
      var lim = num(s.stale_limit_s), age = secs(num(s.scene_age_s));
      text($("stale-note"), "The scene is " + age + " s old. Requests are refused after " + lim + " s.");
    }
  }

  // ---- the world board: places as lanes, objects as tiles, moves as motion -----------------
  var tiles = new Map(), boardSig = "", boardFirst = true, laneW = [];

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

  // The state word of a tile: a word, so a refusal or an arrival never rests on colour and an outline alone.
  // A tile with news shows the word in place of its mass (the ledger on the right keeps the mass), so news never
  // adds a row: no tile changes height when its neighbour gets a state word.
  function paintSt(el) {
    var w = el.classList.contains("refused") ? "REFUSED" : el.classList.contains("arrived") ? "ARRIVED"
            : el.dataset.state || "";
    text(el.children[2], w);
    el.classList.toggle("news", w !== "");
  }

  function tile(r, key, fresh) {
    var el = tiles.get(key);
    if (!el) {
      el = make("div", "tile");
      el.append(make("span", "nm"), make("span", "ms"), make("span", "st"));
      tiles.set(key, el);
      if (fresh && !calm.matches) { el.classList.add("arrive"); }
    }
    el.dataset.was = el.dataset.path || "";             // where it stood at the last build: only a mover has changed place
    el.dataset.path = r.path;
    el.title = r.name;                                  // a long name wraps to two lines: the whole of it is here too
    el.classList.toggle("long", r.name.length > TILE_LONG);
    soft(el.children[0], r.name);
    text(el.children[1], mass(r));
    var st = r.state && r.state !== "visible" ? r.state : "";
    el.dataset.state = st;
    paintSt(el);
    el.classList.toggle("moving", r.state === "moving" || r.state === "held");
    el.classList.toggle("quiet", !!st && !(r.state === "moving" || r.state === "held"));
    return el;
  }

  // Lanes are equal, except that a lane with a long name (or the slot a long name is heading for) is wider, so the
  // name can break at its hyphens.
  function laneWeight(ln, dest, objName) {
    var names = ln.objs.map(function (r) { return r.name; });
    ln.totes.forEach(function (t) { t.objs.forEach(function (r) { names.push(r.name); }); });
    if (dest && (ln.path === dest || ln.totes.some(function (t) { return t.path === dest; }))) { names.push(objName || ""); }
    if (names.some(function (n) { return n.length > NAME_WIDE; })) { return 1.8; }
    return 1;
  }

  function buildBoard(rows, dest, objName) {
    var board = $("board"), seen = new Map(), used = new Set(), first = new Map(), cols = [];
    tiles.forEach(function (el, k) { first.set(k, place(el)); });
    var frag = document.createDocumentFragment();
    model(rows).forEach(function (ln) {
      var sec = make("section", "lane"), body = make("div", "lane-body");
      sec.dataset.path = ln.path;
      var count = ln.objs.length + ln.totes.reduce(function (a, t) { return a + t.objs.length; }, 0);
      cols.push(laneWeight(ln, dest, objName));
      var head = make("h3", "lane-head"), path = full(ln.path, true);
      head.append(make("span", "ln", path), make("span", "cnt", String(count)));
      head.firstChild.title = path;
      ln.objs.forEach(function (r) { var k = tileKey(r, seen); used.add(k); body.append(tile(r, k, !boardFirst)); });
      ln.totes.forEach(function (t) {
        var box = make("div", "tote"), tb = make("div", "tote-body");
        box.dataset.path = t.path;
        box.append(make("p", "tote-name", t.name + "/"), tb);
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
    laneW = cols;
    if (dest) {                                     // the place an object is on its way to
      var spot = board.querySelector('[data-path="' + CSS.escape(dest) + '"]');
      var into = spot && (spot.querySelector(".tote-body") || spot.querySelector(".lane-body"));
      if (into) {
        var none = into.querySelector(".none");
        if (none) { none.remove(); }
        var slot = make("div", "slot" + ((objName || "").length > TILE_LONG ? " long" : ""));
        slot.title = objName || "object";
        var sn = make("span", "nm");
        soft(sn, objName || "object");
        slot.append(sn, make("span", "st", "ARRIVING"));
        into.append(slot);
      }
    }
    fitBoard();
    if (!calm.matches && !boardFirst) { fly(first); }
    boardFirst = false;
  }

  // A stage with few objects gets bigger tiles, from 1280 px wide up: whatever height the tallest lane leaves
  // unused is shared out between its tiles (all tiles alike, so no lane looks emptier than the rest), up to a cap,
  // so two lanes of one or two tiles do not become hollow slabs. A lane too full for that sets .dense on the board
  // and keeps the compact tile.
  // Every lane keeps room for its whole head (the path and the count), so a path is never cut with an ellipsis; a
  // lane holding a long name is wider only by what the others can spare.
  function fitHeads() {
    var board = $("board"), lanes = board.querySelectorAll(".lane"), cs = getComputedStyle(board);
    if (!lanes.length) { board.style.removeProperty("--cols"); return; }
    if (window.innerWidth <= 640) {                  // a phone: the lanes are stacked, each as wide as the screen
      board.style.removeProperty("--cols");
      lanes.forEach(function (l) { var ln = l.querySelector(".ln"); text(ln, ln.title); });
      return;
    }
    var inner = board.clientWidth - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight);
    function measure() {
      var sum = 0, need = [].map.call(lanes, function (l) {
        var s = getComputedStyle(l), hd = l.querySelector(".lane-head"), gap = parseFloat(getComputedStyle(hd).columnGap) || 0;
        var w = Math.ceil(l.querySelector(".ln").scrollWidth + l.querySelector(".cnt").offsetWidth + gap +
                          parseFloat(s.paddingLeft) + parseFloat(s.paddingRight)) + 3;      // the border, and the rounding of the widths read above
        sum += w;
        return w;
      });
      return { sum: sum, need: need };
    }
    function heads(short) {                          // the title holds the whole path
      lanes.forEach(function (l) {
        var ln = l.querySelector(".ln");
        text(ln, short ? ln.title.replace(/^\/world\//, "") : ln.title);
      });
    }
    heads(false);
    var m = measure();
    if (m.sum > inner) { heads(true); m = measure(); }      // too narrow for /world/inbox/ five times over: drop /world
    board.style.setProperty("--cols", laneW.map(function (w, i) {
      return "minmax(" + (m.sum <= inner ? m.need[i] : 0) + "px," + w + "fr)";
    }).join(" "));
  }

  function fitBoard() {
    fitHeads();
    var board = $("board"), rem = parseFloat(getComputedStyle(document.documentElement).fontSize) || 16;
    var extra = window.innerWidth >= 1280 ? MAX_EXTRA_REM * rem : 0;
    board.classList.remove("dense", "tight");
    board.style.setProperty("--tile-extra", "0px");
    if (window.innerWidth <= 640) { return; }          // stacked lanes: the board is as tall as they are
    var room = board.clientHeight - parseFloat(getComputedStyle(board).paddingTop) - 4;
    // The lane that has the least to spare sets it. The busiest lane is sized as if it held two thirds of all the
    // objects (at least its own): an object that leaves it for another lane, or arrives, must not make every tile
    // on the board grow or shrink, so the size depends on how many objects there are and not on where they are.
    function spare() {
      var least = Infinity, lanes = [], maxN = 0;
      board.querySelectorAll(".lane").forEach(function (ln) {
        var head = ln.querySelector(".lane-head"), n = ln.querySelectorAll(".tile, .slot").length;
        if (!n) { return; }
        var body = ln.querySelector(".lane-body").offsetHeight;
        lanes.push({ n: n, used: head.offsetHeight + parseFloat(getComputedStyle(head).marginBottom) + body, per: body / n });
        maxN = Math.max(maxN, n);
      });
      var stand = Math.max(maxN, Math.ceil(tiles.size * SHARE));
      lanes.forEach(function (l) {
        var n = l.n === maxN ? stand : l.n;
        least = Math.min(least, Math.floor((room - l.used - (n - l.n) * l.per) / n));
      });
      return least;
    }
    extra = Math.min(extra, spare());
    if (extra < 0) {                                               // too full for the big tile: the compact one fits
      board.classList.add("dense");
      if (spare() < 0) { board.classList.add("tight"); }           // still too full: the tightest tile there is
    }
    board.style.setProperty("--tile-extra", Math.max(0, extra) + "px");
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
      // Every tile that was pushed aside glides to its new place, but only the object that changed place is
      // outlined: it is the one thing the viewer should follow.
      var mover = el.dataset.was !== "" && el.dataset.was !== el.dataset.path;
      if (mover) { el.classList.add("flying"); }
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
  function markRefused(path, aged) {
    tiles.forEach(function (el) {
      var on = !!path && el.dataset.path === path;
      el.classList.toggle("refused", on);
      el.classList.toggle("aged", on && aged);
      paintSt(el);
    });
  }
  // The object that just arrived keeps a green edge for the few seconds the ribbon says MOVED.
  function markArrived(path) {
    tiles.forEach(function (el) {
      el.classList.toggle("arrived", !!path && el.dataset.path === path);
      paintSt(el);
    });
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
    placeLabels();
  }

  // Each label sits as close to its own box as it can while covering no other label, no box and nothing outside
  // the picture: above the box, below it, beside it, then the nearest free spot. Boxes are small and close
  // together, so a fixed "above, at the left edge" put "motor", "solvent" and "vial" on top of one another.
  function placeLabels() {
    var f = $("frame"), W = f.clientWidth, H = f.clientHeight, taken = [], kids = [].slice.call($("boxes").children);
    var rects = kids.map(function (b) { return [b.offsetLeft, b.offsetTop, b.offsetWidth, b.offsetHeight]; });
    function gap(a0, a1, b0, b1) { return Math.max(0, a0 - b1, b0 - a1); }
    kids.forEach(function (b, i) {
      var bl = b.firstChild, r = rects[i], lw = bl.offsetWidth, lh = bl.offsetHeight, pick = null, best = 1e9;
      var ys = [r[1] - lh, r[1] + r[3], r[1]];
      for (var y = 0; y + lh <= H; y += 2) { ys.push(y); }
      var xs = [r[0], r[0] + r[2] - lw, r[0] + r[2], r[0] - lw];
      for (var pass = 0; pass < 2 && !pick; pass++) {
        var block = taken.concat(pass ? [r] : rects);          // second pass: boxes may be covered, labels may not overlap
        xs.forEach(function (x0, k) {
          var cx = Math.min(Math.max(x0, 0), Math.max(0, W - lw));
          ys.forEach(function (cy) {
            if (cy < 0 || cy + lh > H) { return; }
            if (block.some(function (t) { return cx < t[0] + t[2] && cx + lw > t[0] && cy < t[1] + t[3] && cy + lh > t[1]; })) { return; }
            var d = gap(cx, cx + lw, r[0], r[0] + r[2]) + gap(cy, cy + lh, r[1], r[1] + r[3]) + (k > 1 ? 6 : 0);
            if (d < best) { best = d; pick = [cx, cy]; }
          });
        });
      }
      pick = pick || [Math.min(Math.max(r[0], 0), Math.max(0, W - lw)), Math.max(0, r[1] - lh)];
      taken.push([pick[0], pick[1], lw, lh]);
      bl.style.left = pick[0] - r[0] - 2 + "px"; bl.style.top = pick[1] - r[1] - 2 + "px"; bl.style.bottom = "auto";
    });
  }

  // ---- ledger: `find /world`, every place and object with its full path, one per line ------------
  var sig = "", known = new Set(), rowEls = new Map(), firstTree = true, leaving = 0, wanted = [];

  function sigOf(rows) { return rows.map(function (r) { return r.path + "|" + r.kind; }).join("\n"); }

  function buildTree(rows) {
    var root = $("tree"), seen = new Set();
    root.textContent = "";
    rowEls = new Map();
    rows.forEach(function (r) {
      var isPlace = r.kind === "place", dir = cut(r.path).dir;
      var li = make("li", r.kind), path = make("span", "path"), pre = make("span", "pre"), nm = make("span", "nm");
      soft(pre, "/world/" + (dir ? dir + "/" : ""));
      soft(nm, r.name);
      path.append(pre, document.createElement("wbr"), nm);
      var state = make("span", "state"), ms = make("span", "mass tk");
      li.title = full(r.path, false);
      li.append(path, state, ms);
      if (!firstTree && !known.has(r.path)) { li.classList.add("enter"); }
      root.append(li);
      rowEls.set(r.path, { li: li, mass: ms, state: state });
      seen.add(r.path);
    });
    known = seen;
    firstTree = false;
    fitList($("tree"), $("tree-more"));
  }

  function values(rows) {
    rows.forEach(function (r) {
      var e = rowEls.get(r.path);
      if (!e) { return; }
      text(e.mass, mass(r));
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

  // ---- event log, newest first, each refusal with its reason ------------------------------
  var logSig = "";

  function renderLog(list, up) {
    var rows = list.slice().reverse(), s = JSON.stringify(rows) + up;
    text($("log-empty"), up ? "nothing yet" : "—");
    $("log-empty").hidden = rows.length > 0;
    if (s === logSig) { return; }
    logSig = s;
    var ol = $("log");
    ol.replaceChildren();
    rows.forEach(function (e, i) {
      var cls = e.kind === "proc" && /dead$/.test(e.text) ? "bad" : KIND[e.kind] || "";
      var li = make("li", "ev " + cls + (MV[e.kind] ? " mv" : ""));
      if (i === 0 && !calm.matches) { li.classList.add("enter"); }
      li.append(make("span", "tm", e.time), make("span", "kd", e.kind), make("span", "tx", e.text));
      if (e.why) { li.append(make("span", "wy", e.why)); }
      ol.append(li);
    });
    fitList(ol, $("log-more"));
  }

  // ---- whole rows only -----------------------------------------------------------------------
  // A list is cut to the last row that fits entirely, and says how many are below ("+3 more"). The rest are one
  // scroll away: the list takes focus and the arrow keys move it a row at a time (the rows snap to the top edge).
  function cue(list, el) {
    var edge = list.getBoundingClientRect().bottom + 0.01, below = 0;
    [].forEach.call(list.children, function (r) { if (r.getBoundingClientRect().bottom > edge) { below++; } });
    text(el, below ? "+" + below + " more" : "");
    // A list that does not scroll is not a place to stop: it takes a Tab only while there is something to scroll to.
    if (list.scrollHeight - list.clientHeight > 1) { list.setAttribute("tabindex", "0"); } else { list.removeAttribute("tabindex"); }
  }

  function fitList(list, el) {
    list.style.maxHeight = "";                      // let the panel say how much room there is
    var rows = list.children, lr = list.getBoundingClientRect(), cut = 0;
    // fractions of a pixel count: a row whose last hairline is below the edge is cut, so it goes to the cue
    if (rows.length && rows[rows.length - 1].getBoundingClientRect().bottom > lr.bottom + 0.01) {
      for (var i = 0; i < rows.length; i++) {
        var b = rows[i].getBoundingClientRect();
        if (b.bottom > lr.bottom + 0.01) { break; }
        cut = b.bottom - lr.top;
      }
      list.style.maxHeight = (cut || rows[0].getBoundingClientRect().height) + "px";
    }
    cue(list, el);
  }

  function fitAll() {
    fitBoard();
    placeLabels();                                  // label widths change when the real font arrives
    fitList($("tree"), $("tree-more"));
    fitList($("log"), $("log-more"));
    var gl = $("guest-lines");       // a list that does not scroll is not a place to stop (see cue)
    if (gl.scrollHeight - gl.clientHeight > 1) { gl.setAttribute("tabindex", "0"); } else { gl.removeAttribute("tabindex"); }
  }

  // ---- what the stage shows when there is no board to show ----------------------------------
  function note(title, body) {
    var on = !!title;
    $("note").hidden = !on;
    if (on) { text($("note-title"), title); text($("note-text"), body || ""); }
  }

  var frameAvail = false, frameN = 0;

  // The camera image does not depend on the link to /world: with the QNX side not connected (only the plant and
  // the bridge running on the host) the picture is still the picture, and the space beside it says plainly that
  // nothing is being read from /world. Nothing is drawn in the lanes then, and no number is made up.
  function renderStage(s, up, r, lost) {
    var cam = !!(s.frame && s.frame.available), rows = up ? s.tree : [];
    var empty = up && !cam && rows.length === 0;
    frameAvail = cam;
    $("view").dataset.view = !up ? (cam ? "cameradown" : "down") : cam ? "camera" : empty ? "empty" : "board";
    $("camera").hidden = !cam;
    $("board").hidden = !up || empty;                  // beside the picture when there is one
    if (!up) {
      var why = s.source && s.source.problem, seen = !!(lastUp || num(s.lost_s) != null);
      note(seen ? "no link to /world" : "waiting for /world",
           (seen ? "no link for " + lost + " s, retrying. " : "") +
           (why ? why + " " : "Nothing is serving /world yet. ") +
           "This page shows only what it reads from /world.");
      renderBoard([], "", "");
    } else if (empty) {
      note("empty world", "Objects appear when the camera sees them.");
    } else { note("", ""); }
    if (up && !empty) {
      var mv = MOVING.exec(s.arm || "");
      renderBoard(rows, mv ? mv[2] : "", r.obj);
    }
    if (cam) { renderBoxes(rows); }
    var src = cam ? (s.frame.source === "camera" ? "real camera" : "simulated camera")
                  : !up ? "—" : s.offline ? "drawn from the recorded sequence, no camera image"
                  : "drawn from /world, no camera image";
    text($("view-src"), src);
    $("view-src").hidden = !src;
    var fa = cam ? num(s.frame.age_s) : null;
    text($("view-age"), fa != null ? "frame " + fa.toFixed(1) + " s old" : "");
    $("view-age").hidden = fa == null;
    $("cam").alt = "Camera view of the bench and the arm" + (s.offline ? " (recorded sequence, not live)" : "");
  }

  // ---- the guest's own words: /world/.wfs/status as the guest prints it -----------------------
  // Shown whenever the bridge read it, one line per line, so what is on the page can be checked against what the
  // guest says. Nothing is rephrased here: the bridge cleaned the text, the page only lays it out.
  var guestSig = "";

  function renderGuest(s, up) {
    // Only a source that was read from a /world shows this. A recording of such a run keeps the guest's words;
    // the recorded sequence of the developer mode has none, so its list is empty and the panel stays hidden.
    var real = up && s.source && (s.source.kind === "qnx" || s.source.kind === "directory" || s.source.kind === "recorded");
    var lines = real && Array.isArray(s.status_text) ? s.status_text : [];
    var sys = real && s.source.system ? s.source.system : "";
    $("guest").hidden = !lines.length;
    var sig = lines.join("\n") + "\u0000" + sys;
    if (sig === guestSig) { return; }
    guestSig = sig;
    var ol = $("guest-lines");
    ol.replaceChildren();
    lines.forEach(function (l) { ol.append(make("li", "", l)); });
    text($("guest-sys"), sys);
    fitAll();
  }

  // ---- one poll ----------------------------------------------------------------------------
  function render(s, up) {
    s = s || {};
    var now = performance.now(), lost = null;
    if (up) { lastUp = now; downT0 = 0; } else { downT0 = downT0 || now; lost = lostFor(s, now); }
    text($("clock"), s.clock || "");
    renderSafety(s, up, lost);
    var r = renderRibbon(s, up);
    renderAlert(s, up);
    renderStage(s, up, r, lost);
    renderGuest(s, up);
    markRefused(r.kind === "refused" ? (r.from ? r.from + "/" : "") + r.obj : "", $("ribbon").dataset.aged === "1");
    markArrived(r.arrived);
    renderTree(up ? s.tree : []);
    renderLog(up ? s.log || [] : [], up);
    // The count is of objects, never of places, so the header, the lanes and the ledger agree.
    var n = up ? s.tree.filter(function (r) { return r.kind === "object"; }).length : 0;
    text($("tree-n"), up ? n + (n === 1 ? " object" : " objects") : "");
    $("tree-h").dataset.n = n;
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
      if (im.naturalWidth && im.naturalHeight) {      // boxes are fractions of the frame: size the picture to it
        $("camera").style.setProperty("--ar", String(im.naturalWidth / im.naturalHeight));
      }
      setTimeout(nextFrame, FRAME_MS);
    };
    im.onerror = function () { setTimeout(nextFrame, WFS.POLL_MS); };
    var q = WFS.query;
    im.src = "api/frame.jpg" + (q ? q + "&" : "?") + "n=" + (++frameN);
  }

  WFS.onFonts = fitAll;                         // fonts arrive after the first frame: fit again with their widths
  WFS.start(render);
  if (window.ResizeObserver) {
    // the rail's panels share its height, so a panel changing (a process chip appearing, a row added above) is
    // what moves a list's bottom edge: watch the panels, not only the rail
    var railWatch = new ResizeObserver(fitAll);
    ["rail", "treepanel", "logpanel", "guest", "procs"].forEach(function (id) { railWatch.observe($(id)); });
    new ResizeObserver(fitBoard).observe($("board"));
    new ResizeObserver(placeLabels).observe($("frame"));
  }
  $("tree").addEventListener("scroll", function () { cue($("tree"), $("tree-more")); });
  $("log").addEventListener("scroll", function () { cue($("log"), $("log-more")); });
  if (document.fonts && document.fonts.addEventListener) { document.fonts.addEventListener("loadingdone", fitAll); }
  nextFrame();
})();
