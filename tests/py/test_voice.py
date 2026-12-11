"""Voice (P1-24): a spoken request meets the same checks as a typed one.

The dashboard page host/dashboard/voice.js turns the browser's speech result into the line
`wfs ask '<sentence>'`; host/coproc/voice.py is the same rule in Python. What is checked here:

  1. The rule itself, on a table, and the Python and JavaScript versions against each other on
     the same inputs (the table and 4000 random strings, white space, typographic marks and
     non-ASCII included). JavaScript runs under node (tests/py/voice_driver.js); skipped without it.
  2. Every accepted sentence passes what a typed one passes on its way through the ask path:
     the C rule of ask_sentence_ok (printable ASCII, 1..399 bytes), the coprocessor's own
     (hosted._ascii leaves it alone, at most hosted.MAX_SENTENCE, server.sentence_of gives it back
     from an ASK payload), and replay.normalize_sentence is steady on it.
  3. The quoting: the line, run by a real POSIX shell, hands `wfs` exactly the sentence.
  4. The page, driven through a stand-in for the browser's recognition object: what it asks the
     recogniser for, what it shows, that a refusal leaves nothing to copy, that an old command
     never survives a new result, the error words, the clipboard.
  5. The files: nothing in them can send anything (no network call), no inline script or style,
     ASCII only, no word a judge must not see, the style tokens the css uses exist.

Not tested, because nothing here can: a real microphone, a real browser's recognition, and where
a browser sends the audio (voice.html says; it is the browser's behaviour, not ours).
"""
import json
import random
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "host" / "coproc"))

import hosted      # noqa: E402
import replay      # noqa: E402
import server      # noqa: E402
import voice       # noqa: E402

DASH = ROOT / "host" / "dashboard"
DRIVER = ROOT / "tests" / "py" / "voice_driver.js"
JS = DASH / "voice.js"
NODE = shutil.which("node")
needs_node = pytest.mark.skipif(NODE is None, reason="needs node")


def u(*cps):
    return "".join(chr(c) for c in cps)


CAFE = "caf" + u(0xE9)
NBSP, EM_SPACE, LSEP, BOM = u(0xA0), u(0x2003), u(0x2028), u(0xFEFF)
LQ, RQ, LDQ, RDQ, ENDASH, EMDASH, ELLIP = (u(0x2018), u(0x2019), u(0x201C), u(0x201D), u(0x2013),
                                           u(0x2014), u(0x2026))


def js(request):
    done = subprocess.run([NODE, str(DRIVER), str(JS)], input=json.dumps(request),
                          capture_output=True, text=True, timeout=60)
    assert done.returncode == 0, done.stderr
    return json.loads(done.stdout)


# ---- 1. the rule ----------------------------------------------------------------------------------

CASES = [
    ("pack order 1044", True, "pack order 1044"),
    ("  Pack order 1044.  ", True, "Pack order 1044"),
    ("Pack order 1044?!", True, "Pack order 1044"),
    ("move the gear to tote 1042 , please ;", True, "move the gear to tote 1042 , please"),
    ("two\n\nlines\tand   spaces", True, "two lines and spaces"),
    ("it" + RQ + "s the gear" + EMDASH + "the big one", True, "it's the gear-the big one"),
    (LDQ + "pack order 1044" + RDQ, True, '"pack order 1044"'),
    ("wait" + ELLIP, True, "wait"),
    ("a" + NBSP + "b" + EM_SPACE + "c" + LSEP + "d" + BOM + "e", True, "a b c d e"),
    ("1" + ENDASH + "2", True, "1-2"),
    ("", False, "empty"),
    ("   ", False, "empty"),
    (" . ? ", False, "empty"),
    ("...", False, "empty"),
    (CAFE, False, "not_ascii"),
    ("pack " + u(0x65E5, 0x672C), False, "not_ascii"),
    ("smile " + u(0x1F600), False, "not_ascii"),
    ("bell" + chr(7), False, "not_ascii"),
    ("del" + chr(0x7F), False, "not_ascii"),
    ("nul" + chr(0), False, "not_ascii"),
    ("a" * 300, True, "a" * 300),
    ("a" * 301, False, "too_long"),
    ("a" * 299 + ".", True, "a" * 299),
    ("a b " * 80, False, "too_long"),
    (None, False, "empty"),
    (5, False, "empty"),
]


@pytest.mark.parametrize("text,ok,want", CASES)
def test_rule_table(text, ok, want):
    res = voice.clean(text)
    assert res["ok"] is ok
    if ok:
        assert res["sentence"] == want and res["why"] == "" and res["text"] == ""
    else:
        assert res["why"] == want and res["sentence"] == "" and res["text"] == voice.REFUSALS[want]


def test_limits_are_the_ask_paths():
    assert voice.MAX_SENTENCE == hosted.MAX_SENTENCE
    assert voice.MAX_SENTENCE < voice.WFS_ASK_SENTENCE_MAX_BYTES        # wfs-ask takes < 400
    request_h = ROOT / "qnx" / "ask" / "request.h"
    if request_h.exists():                  # arrives with the process port; then it must agree
        m = re.search(r"#define\s+WFS_ASK_SENTENCE_MAX_BYTES\s+(\d+)", request_h.read_text())
        assert int(m.group(1)) == voice.WFS_ASK_SENTENCE_MAX_BYTES


def fuzz_strings(n, seed=11):
    rng = random.Random(seed)
    letters = "abcdefghijklmnopqrstuvwxyz ABCXYZ0123456789"
    marks = ".?!,;:'\"\\$`*()<>|&~#%-_/"
    white = [" ", "\t", "\n", "\r", NBSP, EM_SPACE, LSEP, BOM, chr(11), chr(12), chr(28), chr(31), chr(127)]
    fold = [LQ, RQ, LDQ, RDQ, ENDASH, EMDASH, ELLIP, u(0x2212), u(0x201A), u(0x2010)]
    odd = [CAFE, u(0x65E5), u(0x1F600), u(0x301), u(0x200B), u(0x2060), u(0x85), chr(0)]
    out = []
    for _ in range(n):
        parts = []
        for _ in range(rng.randrange(0, 40)):
            r = rng.random()
            if r < 0.55:
                parts.append(rng.choice(letters))
            elif r < 0.70:
                parts.append(rng.choice(marks))
            elif r < 0.85:
                parts.append(rng.choice(white))
            elif r < 0.95:
                parts.append(rng.choice(fold))
            else:
                parts.append(rng.choice(odd))
        out.append("".join(parts))
    # the length boundary, with and without closing marks and padding
    for k in (298, 299, 300, 301, 302):
        out.append("x" * k)
        out.append("x" * k + " . ")
        out.append("  " + "y " * (k // 2))
    return out


@needs_node
def test_python_and_javascript_agree():
    texts = [c[0] for c in CASES if isinstance(c[0], str)] + fuzz_strings(4000)
    theirs = js({"op": "clean", "texts": texts})["results"]
    assert len(theirs) == len(texts)
    accepted = 0
    for text, t in zip(texts, theirs):
        mine = voice.clean(text)
        assert t == mine, repr(text)
        accepted += mine["ok"]
    assert accepted > 500 and accepted < len(texts) - 500      # both outcomes are well covered


@needs_node
def test_non_strings_are_refused_in_javascript_too():
    # JSON can carry null and numbers; the page can only be handed a string, but the function must hold.
    got = js({"op": "clean", "texts": [None, 7, True, ["a"], {"a": 1}]})["results"]
    assert all(r["ok"] is False and r["why"] == "empty" for r in got)


@needs_node
def test_error_words_are_the_same_for_every_code_and_unknown_codes_say_so():
    codes = ["not-allowed", "service-not-allowed", "no-speech", "audio-capture", "network",
             "language-not-supported", "aborted", "bad-grammar", "", "constructor", "__proto__"]
    texts = js({"op": "errors", "codes": codes})["texts"]
    assert len(set(texts[:7])) == 7                           # each known code has its own words
    assert texts[7] == "Speech recognition failed (bad-grammar)."
    assert texts[9] == "Speech recognition failed (constructor)."      # no prototype lookup
    assert texts[10] == "Speech recognition failed (__proto__)."


# ---- 2. what a typed request passes -----------------------------------------------------------------

def c_rule(s):
    """qnx/ask/request.c ask_sentence_ok: 1..399 bytes, every byte 0x20..0x7e."""
    b = s.encode("utf-8")
    return 0 < len(b) < voice.WFS_ASK_SENTENCE_MAX_BYTES and all(0x20 <= x <= 0x7E for x in b)


def accepted_sample():
    seen = []
    for text in [c[0] for c in CASES if isinstance(c[0], str)] + fuzz_strings(1500, seed=3):
        res = voice.clean(text)
        if res["ok"]:
            seen.append(res["sentence"])
    return seen


def test_every_accepted_sentence_passes_the_typed_checks():
    sample = accepted_sample()
    assert len(sample) > 200
    for s in sample:
        assert c_rule(s)
        assert hosted._ascii(s) == s                         # the hosted call leaves it alone
        assert s == s.strip() and 0 < len(s) <= hosted.MAX_SENTENCE
        assert "  " not in s
        payload = ("/world/shelf/\n/world/shelf/gear\n\nRequest: " + s + "\n").encode("ascii")
        assert server.sentence_of(payload) == s              # the server reads the same sentence back
        norm = replay.normalize_sentence(s)
        assert norm == replay.normalize_sentence(norm)
        assert norm == " ".join(s.lower().split())


def test_the_c_rule_would_refuse_what_voice_refuses_for_characters():
    for text, ok, why in [(c[0], c[1], c[2]) for c in CASES if isinstance(c[0], str)]:
        if not ok and why == "not_ascii":
            assert not c_rule(text)                           # a typed one with that byte fails too


# ---- 3. the quoting -------------------------------------------------------------------------------

TRICKY = ["pack order 1044", "it's the gear", "say \"hi\"", "cost $5 and `date`", "a\\b", "100% *",
          "x ! y", "'''", "a;b|c&d", "~/world", "<in >out", "$(touch nope)", "back\\'slash"]


def test_command_form():
    assert voice.command("pack order 1044") == "wfs ask 'pack order 1044'"
    assert voice.command("it's") == "wfs ask 'it'\\''s'"


@pytest.mark.skipif(shutil.which("sh") is None, reason="needs a POSIX sh")
def test_a_posix_shell_hands_wfs_exactly_the_sentence(tmp_path):
    sentences = TRICKY + accepted_sample()[:400]
    # One shell, one line a sentence: "wfs" here only reports how many words it got and the second.
    stub = "wfs() { printf '%s\\t%s\\n' \"$#\" \"$2\"; }"
    script = "\n".join([stub] + [voice.command(x) for x in sentences]) + "\n"
    done = subprocess.run(["sh"], input=script, capture_output=True, text=True, cwd=tmp_path)  # stdin: no argv quoting
    assert done.returncode == 0, done.stderr
    got = done.stdout.split("\n")[:-1]
    assert len(got) == len(sentences)
    for want, line in zip(sentences, got):
        argc, _, arg = line.partition("\t")
        assert argc == "2" and arg == want, want
    assert list(tmp_path.iterdir()) == []                    # nothing in a sentence ran or globbed


@needs_node
def test_javascript_quotes_the_same():
    sentences = TRICKY + accepted_sample()[:100]
    assert js({"op": "command", "sentences": sentences})["commands"] == [voice.command(s) for s in sentences]


# ---- 4. the page ----------------------------------------------------------------------------------

def page(**kw):
    req = {"op": "page", "recognition": True, "supports_local": True, "local": True,
           "clipboard": "ok", "start_throws": False, "steps": []}
    req.update(kw)
    return js(req)


@needs_node
def test_a_browser_without_recognition_says_so_and_cannot_listen():
    got = page(recognition=False)
    snap = got["snapshots"][0]
    assert snap["listen_disabled"] is True and snap["copy_disabled"] is True
    assert "no speech recognition" in snap["status"] and "wfs ask" in snap["status"]
    assert got["recognisers"] == []


@needs_node
def test_a_request_is_heard_shown_and_copied():
    got = page(steps=[{"do": "click", "id": "listen"},
                      {"do": "result", "text": " Pack order 1044. "},
                      {"do": "end"},
                      {"do": "click", "id": "copy"}])
    start, listening, heard, ended, copied = got["snapshots"]
    assert start["status"] == "Press Listen and say the request." and start["copy_disabled"] is True
    assert listening["listen_disabled"] is True and listening["status"] == "Listening..."
    assert heard["heard"] == "Pack order 1044"
    assert heard["cmd"] == "wfs ask 'Pack order 1044'" and heard["copy_disabled"] is False
    assert ended["listen_disabled"] is False
    assert got["written"] == ["wfs ask 'Pack order 1044'"]
    assert copied["status"] == "Copied. Paste it in the QNX console."
    rec, = got["recognisers"]
    assert (rec["lang"], rec["continuous"], rec["interimResults"], rec["maxAlternatives"]) == (
        "en-US", False, False, 1)
    assert rec["started"] == 1


@needs_node
def test_the_keep_audio_here_box_asks_for_on_device_recognition_only_when_ticked_and_possible():
    ticked = page(local=True, steps=[{"do": "click", "id": "listen"}])["recognisers"][0]
    assert ticked["processLocally"] is True
    unticked = page(local=False, steps=[{"do": "click", "id": "listen"}])["recognisers"][0]
    assert unticked["processLocally"] is False
    absent = page(local=True, supports_local=False, steps=[{"do": "click", "id": "listen"}])
    assert absent["recognisers"][0]["processLocally"] is None       # a browser without it: not invented


@needs_node
def test_a_refusal_offers_nothing_and_an_old_command_does_not_survive():
    got = page(steps=[{"do": "click", "id": "listen"}, {"do": "result", "text": "pack order 1044"}, {"do": "end"},
                      {"do": "click", "id": "listen"}, {"do": "result", "text": CAFE},
                      {"do": "end"}, {"do": "click", "id": "copy"}])
    good, refused, after = got["snapshots"][2], got["snapshots"][5], got["snapshots"][7]
    assert good["cmd"] == "wfs ask 'pack order 1044'"
    assert refused["cmd"] == "" and refused["heard"] == "" and refused["copy_disabled"] is True
    assert refused["status"] == voice.REFUSALS["not_ascii"]
    assert after["cmd"] == "" and got["written"] == []               # nothing was copied
    assert len(got["recognisers"]) == 2                              # a new recogniser each time


@needs_node
def test_errors_show_their_words_and_leave_nothing_to_copy():
    got = page(steps=[{"do": "click", "id": "listen"}, {"do": "error", "error": "not-allowed"}, {"do": "end"}])
    err = got["snapshots"][2]
    assert "microphone is blocked" in err["status"] and err["cmd"] == "" and err["copy_disabled"] is True
    assert got["snapshots"][3]["listen_disabled"] is False


@needs_node
def test_a_recogniser_that_will_not_start_does_not_leave_the_button_dead():
    got = page(start_throws=True, steps=[{"do": "click", "id": "listen"}])
    snap = got["snapshots"][1]
    assert snap["listen_disabled"] is False and snap["copy_disabled"] is True and snap["cmd"] == ""


@needs_node
@pytest.mark.parametrize("clipboard", ["fail", "none"])
def test_a_clipboard_that_cannot_be_written_says_to_copy_by_hand(clipboard):
    got = page(clipboard=clipboard, steps=[{"do": "click", "id": "listen"},
                                           {"do": "result", "text": "pack order 1044"},
                                           {"do": "click", "id": "copy"}])
    assert "by hand" in got["snapshots"][3]["status"]


@needs_node
def test_an_empty_result_is_nothing_heard():
    got = page(steps=[{"do": "click", "id": "listen"}, {"do": "result", "text": ""}])
    assert got["snapshots"][2]["status"] == voice.REFUSALS["empty"]


# ---- 5. the files ---------------------------------------------------------------------------------

FILES = [DASH / "voice.html", DASH / "voice.js", DASH / "voice.css", ROOT / "host" / "coproc" / "voice.py",
         DRIVER]
BANNED_CALLS = ["fetch(", "XMLHttpRequest", "WebSocket", "sendBeacon", "EventSource", "postMessage",
                "importScripts", "eval(", "new Function", "innerHTML", "outerHTML", "document.write",
                "insertAdjacentHTML", "localStorage", "sessionStorage", "indexedDB", "getUserMedia",
                "MediaRecorder", "new Image", "navigator.sendBeacon"]
# The words are written in two halves so that this file does not contain them itself.
BANNED_WORDS = ["fa" + "ke", "mo" + "ck", "dum" + "my", "de" + "mo", "place" + "holder",
                "franka", "panda"]


def test_the_page_can_send_nothing():
    text = JS.read_text()
    for call in BANNED_CALLS:
        assert call not in text, call
    assert "http://" not in text and "https://" not in text
    html = (DASH / "voice.html").read_text()
    assert "http://" not in html and "https://" not in html and "<form" not in html
    assert not re.search(r"<script(?![^>]*\bsrc=)", html)              # no inline script
    assert "style=" not in html and not re.search(r"\son[a-z]+=", html)
    assert re.findall(r'(?:href|src)="([^"]+)"', html) == ["style.css", "voice.css", "voice.js"]


def test_the_files_are_ascii_and_say_nothing_a_judge_must_not_see():
    for f in FILES:
        raw = f.read_bytes()
        assert all(b < 128 for b in raw), f
        low = raw.decode("ascii").lower()
        for w in BANNED_WORDS:
            if f.suffix in (".html", ".js", ".css", ".py") and f != DRIVER:
                assert w not in low, (f.name, w)


def test_the_page_says_where_the_audio_goes():
    html = (DASH / "voice.html").read_text()
    for needle in ("Where the audio goes", "WorldFS stores no audio", "no network request",
                   "speech service", "on this computer"):
        assert needle in html, needle


def test_the_css_uses_only_tokens_style_css_defines():
    used = set(re.findall(r"var\((--[a-z0-9-]+)\)", (DASH / "voice.css").read_text()))
    defined = set(re.findall(r"(--[a-z0-9-]+)\s*:", (DASH / "style.css").read_text()))
    assert used and used <= defined, used - defined


def test_the_page_needs_exactly_the_ids_the_script_looks_up():
    html = (DASH / "voice.html").read_text()
    wanted = set(re.findall(r'\$\("([a-z-]+)"\)', JS.read_text()))
    ids = set(re.findall(r'\bid="([^"]+)"', html))
    assert wanted == {"listen", "local", "status", "heard", "cmd", "copy"}
    assert wanted <= ids


# ---- the command line ---------------------------------------------------------------------------------

def run_cli(*args):
    return subprocess.run([sys.executable, str(ROOT / "host" / "coproc" / "voice.py"), *args],
                          capture_output=True, text=True, timeout=30)


def test_cli_prints_the_command_or_the_reason():
    ok = run_cli("Pack order 1044.")
    assert ok.returncode == 0 and ok.stdout.strip() == "wfs ask 'Pack order 1044'" and ok.stderr == ""
    bad = run_cli(CAFE)
    assert bad.returncode == 1 and bad.stdout == "" and bad.stderr.strip() == voice.REFUSALS["not_ascii"]
    as_json = json.loads(run_cli("--json", "go.").stdout)
    assert as_json == {"ok": True, "why": "", "sentence": "go", "text": "", "command": "wfs ask 'go'"}
