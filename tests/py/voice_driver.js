/* tests/py/voice_driver.js -- runs host/dashboard/voice.js under node for tests/py/test_voice.py.
 *
 *   node voice_driver.js <path to voice.js>        reads one JSON request on stdin, writes one JSON reply
 *
 *   {"op": "clean", "texts": [...]}                  -> {"results": [clean(text), ...]}
 *   {"op": "command", "sentences": [...]}            -> {"commands": [command(s), ...]}
 *   {"op": "errors", "codes": [...]}                 -> {"texts": [errorText(code), ...]}
 *   {"op": "page", "recognition": bool, "supports_local": bool, "local": bool, "clipboard": "ok" | "fail" | "none",
 *    "start_throws": bool, "steps": [{"do": "click", "id": "listen" | "copy"} |
 *                                    {"do": "result", "text": "..."} | {"do": "error", "error": "..."} |
 *                                    {"do": "end"}]}  -> {"snapshots": [...], "written": [...],
 *                                                         "recognisers": [...]}
 * The page is driven through a small stand-in for the document and the recognition object; no
 * browser, no microphone, no network. */
"use strict";
const fs = require("fs");
const vm = require("vm");

const src = fs.readFileSync(process.argv[2], "utf8");
const req = JSON.parse(fs.readFileSync(0, "utf8"));

function load(win, doc) {
  const ctx = { window: win, document: doc };
  vm.runInNewContext(src, ctx, { filename: "voice.js" });
  return win.WFSVoice;
}

function plain() {                       // no page: the functions only
  const win = {};
  return load(win, { getElementById: () => null });
}

async function page(r) {
  const els = {};
  ["listen", "local", "status", "heard", "cmd", "copy"].forEach((id) => {
    els[id] = { textContent: "", disabled: false, checked: r.local, handlers: {},
                addEventListener(t, f) { this.handlers[t] = f; } };
  });
  const written = [], recognisers = [];
  class Rec {
    constructor() { recognisers.push(this); this.started = 0; if (r.supports_local) { this.processLocally = false; } }
    start() { this.started++; if (r.start_throws) { throw new Error("start"); } }
  }
  const nav = {};
  if (r.clipboard !== "none") {
    nav.clipboard = { writeText(t) { written.push(t); return r.clipboard === "ok" ? Promise.resolve() : Promise.reject(new Error("no")); } };
  }
  const win = { navigator: nav };
  if (r.recognition) { win.webkitSpeechRecognition = Rec; }
  const doc = { getElementById: (id) => els[id] || null };
  load(win, doc);
  const snap = () => ({
    status: els.status.textContent, heard: els.heard.textContent, cmd: els.cmd.textContent,
    listen_disabled: els.listen.disabled, copy_disabled: els.copy.disabled });
  const snapshots = [snap()];
  for (const st of r.steps) {
    const rec = recognisers[recognisers.length - 1];
    if (st.do === "click") { els[st.id].handlers.click(); await new Promise((res) => setTimeout(res, 0)); }
    else if (st.do === "result") { rec.onresult({ results: [[{ transcript: st.text }]] }); }
    else if (st.do === "error") { rec.onerror({ error: st.error }); }
    else if (st.do === "end") { rec.onend(); }
    snapshots.push(snap());
  }
  return { snapshots, written,
           recognisers: recognisers.map((x) => ({ lang: x.lang, continuous: x.continuous,
             interimResults: x.interimResults, maxAlternatives: x.maxAlternatives,
             processLocally: x.processLocally === undefined ? null : x.processLocally, started: x.started })) };
}

(async () => {
  let out;
  if (req.op === "clean") { const v = plain(); out = { results: req.texts.map((t) => v.clean(t)) }; }
  else if (req.op === "command") { const v = plain(); out = { commands: req.sentences.map((s) => v.command(s)) }; }
  else if (req.op === "errors") { const v = plain(); out = { texts: req.codes.map((c) => v.errorText(c)) }; }
  else if (req.op === "page") { out = await page(req); }
  else { throw new Error("unknown op"); }
  process.stdout.write(JSON.stringify(out));
})();
