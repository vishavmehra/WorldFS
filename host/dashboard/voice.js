/* WorldFS voice (P1-24): speak a request, get the sentence checked and the command to run.

   What this page does and does not do:
   - It listens through the browser's own speech recognition (SpeechRecognition, or webkit-prefixed),
     takes the ONE text result, runs it through the checks a typed request passes, and shows the line
     `wfs ask '<sentence>'` with a Copy button. The person pastes that line in the QNX console. Nothing
     is run or sent from here: the dashboard is read-only (constraints.md), so this file makes no
     network call of any kind (tests/py/test_voice.py lists what it must not contain).
   - Where the audio goes is the browser's business, not WorldFS's: see voice.html. With the box
     "keep the audio on this computer" ticked the browser is asked to recognise on the device
     (processLocally); Chrome and Edge otherwise send the audio to their maker's speech service.
     WorldFS records no audio and receives none.
   - The checks are the ones of host/coproc/voice.py, which this file mirrors line for line: the text
     becomes printable ASCII with single spaces and no closing punctuation, 1..300 characters
     (hosted.py MAX_SENTENCE; wfs-ask itself takes printable ASCII below 400 bytes). A request that
     fails is not offered. tests/py/test_voice.py runs both on the same inputs and compares.
   - No framework, no build step; every string from the speech engine goes in with textContent. */
"use strict";
(function (root) {
  var MAX_SENTENCE = 300;
  var FOLD = {                      // typographic marks a speech engine may return -> their ASCII
    "\u2018": "'", "\u2019": "'", "\u201a": "'", "\u201b": "'", "\u201c": "\"", "\u201d": "\"",
    "\u201e": "\"", "\u2010": "-", "\u2011": "-", "\u2012": "-", "\u2013": "-", "\u2014": "-",
    "\u2212": "-", "\u2026": "..."};
  var FOLD_RE = /[\u2018\u2019\u201a\u201b\u201c\u201d\u201e\u2010-\u2014\u2212\u2026]/g;
  // The white space that becomes one space. Any other control character is not folded: it is refused.
  var WS_RE = /[\t\n\r\u000b\u000c\u00a0\u2000-\u200a\u2028\u2029\u202f\u205f\u3000\ufeff]+/g;
  var TEXT = {                      // PROPOSED for docs/content.md; see the report of lane L28
    empty: "Nothing was heard. Try again.",
    not_ascii: "The words have a character the console cannot take. Say it again, or type it.",
    too_long: "That is longer than " + MAX_SENTENCE + " characters. Say less."};
  var ERRORS = {                    // SpeechRecognitionErrorEvent.error values -> what to tell the person
    "not-allowed": "The microphone is blocked for this page. Allow it in the browser and try again.",
    "service-not-allowed": "The browser does not allow speech recognition here.",
    "no-speech": "Nothing was heard. Try again.",
    "audio-capture": "No microphone was found.",
    "network": "The browser's speech service could not be reached. Type the request instead.",
    "language-not-supported": "No on-device English speech pack. Untick the box to use the online one, or type.",
    "aborted": "Stopped."};

  // The same sentence a typed request would be, or the reason it is not one.
  function clean(text) {
    if (typeof text !== "string") { return { ok: false, why: "empty", sentence: "", text: TEXT.empty }; }
    var s = text.replace(FOLD_RE, function (c) { return FOLD[c]; }).replace(WS_RE, " ")
      .replace(/ {2,}/g, " ").replace(/^ +/, "").replace(/[ .?!,;:]+$/, "");
    if (s === "") { return { ok: false, why: "empty", sentence: "", text: TEXT.empty }; }
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c < 0x20 || c > 0x7e) { return { ok: false, why: "not_ascii", sentence: "", text: TEXT.not_ascii }; }
    }
    if (s.length > MAX_SENTENCE) { return { ok: false, why: "too_long", sentence: "", text: TEXT.too_long }; }
    return { ok: true, why: "", sentence: s, text: "" };
  }

  // One word for a POSIX shell: single quotes, and a quote inside becomes '\''. Printable ASCII only.
  function quote(s) { return "'" + s.replace(/'/g, "'\\''") + "'"; }
  function command(sentence) { return "wfs ask " + quote(sentence); }
  function errorText(code) {
    return Object.prototype.hasOwnProperty.call(ERRORS, code) ? ERRORS[code] : "Speech recognition failed (" + String(code) + ").";
  }

  var api = { MAX_SENTENCE: MAX_SENTENCE, clean: clean, quote: quote, command: command, errorText: errorText };

  // ---- the page ---------------------------------------------------------------------------------
  function wire(doc, win) {
    function $(id) { return doc.getElementById(id); }
    var listen = $("listen"), local = $("local"), status = $("status"), heard = $("heard"),
        cmd = $("cmd"), copy = $("copy");
    var Rec = win.SpeechRecognition || win.webkitSpeechRecognition;
    var rec = null, current = "";

    function show(result) {
      heard.textContent = result.ok ? result.sentence : "";
      current = result.ok ? command(result.sentence) : "";
      cmd.textContent = current;
      copy.disabled = !result.ok;
      status.textContent = result.ok ? "Heard. Check it, then copy the line." : result.text;
    }
    function begin() {
      show({ ok: false, text: "Listening..." });
      rec = new Rec();
      rec.lang = "en-US";
      rec.continuous = false;
      rec.interimResults = false;
      rec.maxAlternatives = 1;
      if (local.checked && "processLocally" in rec) { rec.processLocally = true; }   // VERIFY IN BROWSER: Chrome 139 and later
      rec.onresult = function (ev) {
        var last = ev.results[ev.results.length - 1];
        show(clean(last && last[0] ? last[0].transcript : ""));
      };
      rec.onerror = function (ev) { show({ ok: false, text: errorText(ev.error) }); };
      rec.onend = function () { listen.disabled = false; rec = null; };
      listen.disabled = true;
      try { rec.start(); } catch (e) { listen.disabled = false; rec = null; show({ ok: false, text: errorText("aborted") }); }
    }

    if (!Rec) {
      listen.disabled = true;
      status.textContent = "This browser has no speech recognition. Type the request: wfs ask '...'";
    } else {
      listen.addEventListener("click", begin);
    }
    copy.addEventListener("click", function () {
      var nav = win.navigator;
      if (!current || !nav.clipboard || !nav.clipboard.writeText) {
        status.textContent = "Select the line and copy it by hand.";
        return;
      }
      nav.clipboard.writeText(current).then(
        function () { status.textContent = "Copied. Paste it in the QNX console."; },
        function () { status.textContent = "Select the line and copy it by hand."; });
    });
    show({ ok: false, text: Rec ? "Press Listen and say the request." : status.textContent });
  }

  if (typeof module !== "undefined" && module.exports) { module.exports = api; }
  root.WFSVoice = api;
  if (typeof document !== "undefined" && document.getElementById("listen")) { wire(document, root); }
})(typeof window !== "undefined" ? window : globalThis);
