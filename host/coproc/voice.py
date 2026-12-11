"""Voice (P1-24): what a spoken request must pass before it is offered as `wfs ask '<sentence>'`.

The dashboard's voice page (host/dashboard/voice.js) turns speech into text in the browser. This
module is the reference for the rule that text must pass, written once in Python and once in
JavaScript, and compared on the same inputs by tests/py/test_voice.py. It is also a command line,
for a request that was transcribed some other way:

    python host/coproc/voice.py "Pack order 1044."      ->  wfs ask 'Pack order 1044'

The rule is the one a typed request meets on its way through the existing ask path, no looser:

  * wfs-ask (qnx/ask/request.c, ask_sentence_ok): printable ASCII 0x20..0x7e only, 1 to 399 bytes,
    so a newline can never put a second line into the ASK payload;
  * the coprocessor (hosted.py): the sentence is stripped and at most MAX_SENTENCE characters;
  * the answer is read from a cache by replay.normalize_sentence (lower case, single spaces), so a
    sentence that a speech engine ends with a full stop must not carry it.

What a speech engine adds that a keyboard does not is made plain first and nothing else: typographic
quotes and dashes become ASCII, runs of white space become one space, and closing marks (. ? ! , ; :)
and edge spaces go. Everything else that is not printable ASCII is refused, not guessed at: the
request is not offered, and the person is told to say it again or type it.

Nothing here touches the network or a microphone, and no audio ever reaches it.
"""
import argparse
import json
import re
import sys

MAX_SENTENCE = 300       # pinned to hosted.MAX_SENTENCE (the test compares them)
WFS_ASK_SENTENCE_MAX_BYTES = 400       # wfs-ask takes less than this; MAX_SENTENCE is the tighter

FOLD = {"\u2018": "'", "\u2019": "'", "\u201a": "'", "\u201b": "'", "\u201c": '"', "\u201d": '"',
        "\u201e": '"', "\u2010": "-", "\u2011": "-", "\u2012": "-", "\u2013": "-", "\u2014": "-",
        "\u2212": "-", "\u2026": "..."}
_FOLD_RE = re.compile("[\u2018\u2019\u201a\u201b\u201c\u201d\u201e\u2010-\u2014\u2212\u2026]")
# The white space that becomes one space. Any other control character is not folded: it is refused.
_WS_RE = re.compile("[\t\n\r\x0b\x0c\xa0\u2000-\u200a\u2028\u2029\u202f\u205f\u3000\ufeff]+")
_TAIL_RE = re.compile(r"[ .?!,;:]+\Z")

REFUSALS = {
    "empty": "Nothing was heard. Try again.",
    "not_ascii": "The words have a character the console cannot take. Say it again, or type it.",
    "too_long": f"That is longer than {MAX_SENTENCE} characters. Say less.",
}


def clean(text):
    """{"ok", "sentence", "why", "text"}: the sentence a typed request would be, or the reason the
    text is not one (why: "empty", "not_ascii", "too_long"; text: what to tell the person)."""
    def refuse(why):
        return {"ok": False, "why": why, "sentence": "", "text": REFUSALS[why]}
    if not isinstance(text, str):
        return refuse("empty")
    s = _FOLD_RE.sub(lambda m: FOLD[m.group(0)], text)
    s = _WS_RE.sub(" ", s)
    s = re.sub(" {2,}", " ", s).lstrip(" ")
    s = _TAIL_RE.sub("", s)
    if s == "":
        return refuse("empty")
    if any(ord(c) < 0x20 or ord(c) > 0x7E for c in s):
        return refuse("not_ascii")
    if len(s) > MAX_SENTENCE:
        return refuse("too_long")
    return {"ok": True, "why": "", "sentence": s, "text": ""}


def quote(s):
    """One word for a POSIX shell: single quotes, a quote inside becomes '\\''. For printable ASCII."""
    return "'" + s.replace("'", "'\\''") + "'"


def command(sentence):
    return "wfs ask " + quote(sentence)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("text", help="the transcribed request")
    ap.add_argument("--json", action="store_true", help="print the whole verdict as JSON")
    args = ap.parse_args(argv)
    res = clean(args.text)
    if args.json:
        print(json.dumps({**res, "command": command(res["sentence"]) if res["ok"] else ""}))
    elif res["ok"]:
        print(command(res["sentence"]))
    else:
        print(res["text"], file=sys.stderr)
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
