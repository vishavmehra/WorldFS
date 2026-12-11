"""Parsers for the text files under /world/.wfs. Pure functions: no I/O, no clock.

Two documents describe these files and they disagree (content.md 6.1/6.6/7.1 against
filesystem-spec 6.1-6.3). The bridge reads both forms, so it keeps working whichever one the
tree finally serves. Everything that reaches the page passes through clean(): object names
come from vision-model labels, so they are untrusted text.
"""
import math
import re

PROCS = ("tree", "referee", "plan", "ctrl", "armdrv", "safety", "scene", "eyes", "ask")
HEALTH = ("healthy", "restarting", "dead", "absent", "degraded", "starting")
# C0/C1 controls, then what makes text lie on screen: zero-width marks, bidi controls and the
# Unicode line separators. A model-made label must not be able to reorder or hide the text near it.
_BAD = ((0x00, 0x1f), (0x7f, 0x9f), (0xad, 0xad), (0x34f, 0x34f), (0x61c, 0x61c),
       (0x115f, 0x1160), (0x17b4, 0x17b5), (0x180b, 0x180f), (0x200b, 0x200f), (0x2028, 0x2029),
       (0x202a, 0x202e), (0x2060, 0x206f), (0x3164, 0x3164), (0xfe00, 0xfe0f), (0xfeff, 0xfeff),
       (0xffa0, 0xffa0), (0xfff9, 0xfffb), (0xe0000, 0xe0fff))     # SEC-07, SEC-45
_CTRL = re.compile("[" + "".join(re.escape(chr(a)) + "-" + re.escape(chr(b)) for a, b in _BAD) + "]")
_RESULT = re.compile(r"^(\d\d:\d\d:\d\d)\s+(ok|refused|failed)\b\s*(.*)$")
_EVENT = re.compile(r"^(\S+)\s+([A-Za-z_]+)\s*(\S*)\s*(.*)$")


def clean(s, n=200):
    """Drop control characters (newlines too: every value is one line) and cap the length."""
    return _CTRL.sub("", str(s))[:n]


def fmt_mass(text):
    """'0.310 kg (estimated)' -> '310 g'; '3.100 kg' -> '3.1 kg'; None if not a mass."""
    m = re.match(r"\s*(\d+(?:\.\d+)?)\s*kg", text or "")
    if not m:
        return None
    kg = float(m.group(1))
    return "%d g" % round(kg * 1000) if kg < 1.0 else "%.1f kg" % kg


def _stop_word(v):
    # The guest prints "stop: set" when the emergency stop is latched and "stop: clear" when it is not
    # (qnx/tree/control.c); "stopped" is what the recorded sequence and older fixtures say. A real guest with the
    # stop set was read as "unknown" until the first live read showed it.
    return {"stopped": "STOPPED", "set": "STOPPED", "clear": "clear"}.get(v.lower(), clean(v, 12))


def parse_status(text):
    """Return mode, stop, scene_age_s, scene_objects, arm, loop, queue, last, procs."""
    out = {"mode": None, "stop": None, "scene_age_s": None, "scene_objects": None,
           "arm": None, "loop": None, "queue": None, "last": None, "procs": {}}
    for line in (text or "").split("\n"):      # "\n" only: splitlines() also breaks on U+2028, \x1c...
        try:
            _status_line(line, out)
        except (ValueError, OverflowError):   # one bad field must not cost the whole status
            continue
    return out


def _status_line(line, out):
    toks = line.split()
    if not toks:
        return
    if toks[0] == "arm":
        rest = line.strip()[3:].strip()
        out["arm"] = clean(re.split(r"\bloop\b", rest)[0].strip(), 80)
        hz = re.search(r"loop\s+(\d+)\s*Hz", rest)
        worst = re.search(r"worst late\s+(\d+)\s*us", rest)
        over = re.search(r"overruns\s+(\d+)", rest)
        if hz or worst or over:
            out["loop"] = {"hz": int(hz.group(1)) if hz else None,
                           "worst_us": int(worst.group(1)) if worst else None,
                           "overruns": int(over.group(1)) if over else None}
    elif toks[0] == "scene":
        # Bounded digit runs that cannot start inside another number: a long line of digits is read in
        # one pass, not once per start position (SEC-51).
        age = re.search(r"(?<![\d.])(\d{1,9}(?:\.\d{1,3})?)\s*s old", line)
        n = re.search(r"(?<!\d)(\d{1,9})\s+objects?", line)
        out["scene_age_s"] = _finite(float(age.group(1))) if age else None
        out["scene_objects"] = int(n.group(1)) if n else None
    elif toks[0] == "queue" and len(toks) > 1 and toks[1].isdigit():
        out["queue"] = int(toks[1])
    elif toks[0] == "last":
        body = line.strip()[4:].strip()
        m = _RESULT.match(body)
        out["last"] = {"time": m.group(1), "result": m.group(2),
                       "text": clean(re.sub(r"\s{2,}", "  ", m.group(3)), 160),
                       "line": clean(re.sub(r"\s{2,}", "  ", body), 200)} if m else \
            {"time": None, "result": None, "text": clean(body, 160), "line": clean(body, 200)}
    else:
        _status_tokens(line, toks, out)


def _finite(x):
    """A number that is not finite (inf, nan) would break JSON and every comparison after it."""
    if not math.isfinite(x):
        raise ValueError("not finite")
    return x


def _status_tokens(line, toks, out):
    m = re.search(r"\bmode:\s*(\w+)", line)
    if m:
        out["mode"] = clean(m.group(1), 12)
    m = re.search(r"\bstop:\s*(\w+)", line)
    if m:
        out["stop"] = _stop_word(m.group(1))
    for tok in toks:
        k, eq, v = tok.partition("=")
        if not eq:
            continue
        if k == "mode":
            out["mode"] = clean(v, 12)
        elif k == "queue" and v.isdigit():
            out["queue"] = int(v)
        elif k == "scene_age_ms" and v.isdigit():
            out["scene_age_s"] = int(v) / 1000.0
        elif k == "safety" and v in ("armed", "stopped"):
            out["stop"] = "clear" if v == "armed" else "STOPPED"
        elif k in PROCS and v in HEALTH:    # safety=healthy is health; safety=armed is the latch
            out["procs"][k] = v


def parse_timing(text):
    """'key value' lines (content.md) or 'key=value' tokens (filesystem-spec) -> {key: number}.
    A value that is not a finite number is skipped, never raised."""
    d = {}
    for line in (text or "").split("\n"):
        toks = line.split()
        pairs = [t.partition("=")[::2] for t in toks if "=" in t]
        if not pairs and len(toks) == 2:
            pairs = [(toks[0], toks[1])]
        for k, v in pairs:
            try:
                f = float(v)
                if not math.isfinite(f):
                    continue
                d[clean(k, 24)] = int(f) if f == int(f) else f
            except (ValueError, OverflowError):
                continue
    return d


def parse_where(text):
    """Where the producer says the timing was measured: 'where host' or 'where=qemu' -> 'host' or
    'QEMU'; anything else, or no such line, -> None. The bridge never guesses (and never takes a flag)."""
    for line in (text or "").split("\n"):
        toks = line.split()
        pairs = [t.partition("=")[::2] for t in toks if "=" in t]
        if not pairs and len(toks) == 2:
            pairs = [(toks[0], toks[1])]
        for k, v in pairs:
            if k == "where":
                return {"host": "host", "qemu": "QEMU"}.get(v.lower())
    return None


def parse_events(lines):
    """'<time> <kind> <subject> [detail]' -> dicts. The kind is lower-cased: MOVE == moved-ish."""
    out = []
    for raw in lines:
        m = _EVENT.match(raw.strip())
        if not m:
            continue
        out.append({"time": clean(m.group(1), 32), "kind": m.group(2).lower(),
                    "subject": clean(m.group(3), 80), "detail": clean(m.group(4), 120),
                    "line": clean(raw.strip(), 200)})
    return out
