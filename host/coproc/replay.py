"""Replay mode: answers come from the cache files in data/cache/, no model, no key, no network.

Two cache files, both JSON (docs/assets.md 4.4):

  labels.json  RP-1/RP-2. entries: key -> {"label", "conf", "fragile", "mass_kg"}
  agent.json   RP-3.      entries: key -> {"cmds": [...]}  or  {"cannot": "<reason>"}

Every file carries "v": 1 and "stub": true or false (true: hand-written, not model output), and a
"_meta" with the prompt "version" it was built with. An older version is read, with one line on
stderr; a newer one, or one that is not a whole number, is an error, never a silent miss
(docs/prompts.md rule R-7). Nothing is read except these two files.

Lookup keys:
  label  the sha256 of the crop (docs/assets.md 4.4), else the stub key "<class> <color>" taken
         from the request line. A hand-written stub has no crop to hash, so it uses the second.
  ask    the request sentence, lower-cased, whitespace collapsed.
"""
import hashlib
import json
import math
import re
import sys
from pathlib import Path

from prompts import PROMPT_VERSIONS

ROOT = Path(__file__).resolve().parents[2]
CACHE_FORMAT = 1

LABEL_RE = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*\Z")     # the C label grammar: digits too
MAX_CMD_CHARS = 256          # SEC-76: one command line, in a model's reply and in a cache file
MAX_REASON_CHARS = 100       # SEC-76: one CANNOT reason, likewise
# SEC-72: the only lines of a tree listing that count (and that a model is shown): /world paths.
LISTING_LINE_RE = re.compile(r"^/world(/[A-Za-z0-9._-]+)+/?\Z")
_PATH = r"/world(?:/[A-Za-z0-9._-]+)+"
_CMD_RES = [re.compile(p) for p in (
    rf"^mv ({_PATH}) ({_PATH})/\Z",
    rf"^ls ({_PATH})\Z",
    rf"^cat ({_PATH})\Z",
    rf"^wfs plan ({_PATH}) ({_PATH})\Z",
)]


class CacheError(Exception):
    """A cache file is missing, malformed, or built with another prompt version."""


def config_int(name):
    """A plain integer #define from qnx/common/config.h, so Python never copies a tunable."""
    text = (ROOT / "qnx" / "common" / "config.h").read_text(encoding="utf-8")
    m = re.search(rf"^#define\s+{name}\s+(\d+)\b", text, re.M)
    if not m:
        raise CacheError(f"{name} not found in qnx/common/config.h")
    return int(m.group(1))


def normalize_sentence(s):
    return " ".join(s.lower().split())


def valid_command(line):
    """True if line is one of the four whitelisted command forms of docs/prompts.md 1.3."""
    for rx in _CMD_RES:
        m = rx.match(line)
        if m:
            comps = [c for g in m.groups() for c in g.split("/")[2:]]
            # no dot components, nothing under /world/.wfs
            return not any(c in (".", "..") for c in comps) and not any(
                g.startswith("/world/.wfs") for g in m.groups())
    return False


def check_recording_version(name, got, current):
    """Replay is a lookup of recorded answers, and the file layout has not changed between prompt
    versions, so a recording made with an older prompt is read, with one line on stderr. Refused:
    a version that is not a whole number from 1 up, and one newer than this code (its layout may
    be one this code cannot parse)."""
    if not isinstance(got, int) or isinstance(got, bool) or got < 1:
        raise CacheError(f'{name}: "prompt_version" must be a whole number from 1, '
                         f"not {repr(got)[:40]}")
    if got > current:
        raise CacheError(f"{name}: recorded with prompt v{got}, which is newer than this code's "
                         f"v{current}: update the code or record again")
    if got < current:
        print(f"replay: recording made with prompt v{got}, current prompts v{current}",
              file=sys.stderr)


def _load(path, kind):
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise CacheError(f"{path.name}: cannot read: {e}") from e
    if not isinstance(doc, dict) or doc.get("v") != CACHE_FORMAT:
        raise CacheError(f'{path.name}: "v" must be {CACHE_FORMAT}')
    if not isinstance(doc.get("stub"), bool):
        raise CacheError(f'{path.name}: "stub" must be true or false')
    meta = doc.get("_meta")
    if not isinstance(meta, dict):
        raise CacheError(f'{path.name}: "_meta" must be an object with "prompt_version"')
    check_recording_version(path.name, meta.get("prompt_version"), PROMPT_VERSIONS[kind])
    if not isinstance(doc.get("entries"), dict):
        raise CacheError(f'{path.name}: "entries" must be an object')
    return doc["entries"]


def _finite(x):
    """A real number: not a bool, not NaN, not infinite (SEC-76)."""
    return isinstance(x, (int, float)) and not isinstance(x, bool) and math.isfinite(x)


def _check_label(path, key, e):
    ok = (isinstance(e, dict) and isinstance(e.get("label"), str)
          and LABEL_RE.match(e["label"]) and len(e["label"]) <= config_int("WFS_LABEL_MAX")
          and _finite(e.get("conf")) and 0 <= e["conf"] <= 1
          and isinstance(e.get("fragile"), bool)
          and (e.get("mass_kg") is None or (_finite(e["mass_kg"]) and e["mass_kg"] >= 0)))
    if not ok:
        raise CacheError(f"{path.name}: bad label entry {key!r}")


def _check_agent(path, key, e, max_cmds):
    if isinstance(e, dict) and isinstance(e.get("cannot"), str) and len(e) == 1:
        ok = (e["cannot"].isascii() and e["cannot"].isprintable()
              and 0 < len(e["cannot"]) <= MAX_REASON_CHARS)
    else:
        cmds = e.get("cmds") if isinstance(e, dict) and len(e) == 1 else None
        ok = (isinstance(cmds, list) and 0 < len(cmds) <= max_cmds
              and all(isinstance(c, str) and len(c) <= MAX_CMD_CHARS and valid_command(c)
                      for c in cmds))
    # SEC-76: an empty key, or one with a NUL or other control character, is never a sentence
    if not ok or not key or not key.isprintable() or key != normalize_sentence(key):
        raise CacheError(f"{path.name}: bad agent entry {key!r}")


class Cache:
    def __init__(self, cache_dir):
        d = Path(cache_dir)
        self.labels = _load(d / "labels.json", "rp1")
        self.agent = _load(d / "agent.json", "rp3")
        for k, e in self.labels.items():
            _check_label(d / "labels.json", k, e)
        max_cmds = config_int("WFS_ASK_MAX_CMDS")
        for k, e in self.agent.items():
            _check_agent(d / "agent.json", k, e, max_cmds)

    def label(self, png, cls, color):
        """The cached entry for this crop, or None. The crop's hash wins over the stub key."""
        return (self.labels.get(hashlib.sha256(png).hexdigest())
                or self.labels.get(f"{cls} {color}".lower()))

    def ask(self, sentence):
        """{"cmds": [...]} or {"cannot": "..."} for this sentence, or None."""
        return self.agent.get(normalize_sentence(sentence))


# ---- SEC-71: a reply may name only what the request's listing shows ----------------------------

def is_listing_line(line):
    """SEC-72: a /world path, trailing slash allowed, with no "." or ".." component."""
    return bool(LISTING_LINE_RE.match(line)) and not {".", ".."} & set(line.split("/"))


def listing_lines(listing):
    """The lines of a tree listing that are /world paths, split on newlines only and compared as
    they are, with no stripping: the same lines qnx/ask matches byte for byte. Any other line is
    ignored. (str.splitlines would also split on a form feed or a vertical tab, and so be looser
    than C.)"""
    return [ln for ln in listing.split("\n") if is_listing_line(ln)]


def listing_entries(listing):
    """(objects, places) of a tree listing, as sets of paths without a trailing slash. The listing
    is one absolute path per line; a place ends with "/", an object does not (the contract of
    qnx/ask, which sends it)."""
    lines = listing_lines(listing)
    return ({ln for ln in lines if not ln.endswith("/")},
            {ln.rstrip("/") for ln in lines if ln.endswith("/")})


def cmds_fit_listing(cmds, listing):
    """SEC-71. True only if every path in the (already whitelisted) commands is in the listing: the
    source of a mv (or of a wfs plan) is a listed object and its destination a listed place, and
    the argument of ls and cat is a listed entry. An entry is compared as a whole line (a place
    without its trailing slash), never as a prefix. So a reply built for another world, or one the
    model invented, is refused whole by the host, before wfs-ask checks the same again."""
    objects, places = listing_entries(listing)
    for line in cmds:
        w = line.split(" ")
        if w[0] == "mv":
            src, dst = w[1], w[2].rstrip("/")
        elif w[0] == "wfs":
            src, dst = w[2], w[3]
        else:
            if w[1] not in objects and w[1] not in places:
                return False
            continue
        if src not in objects or dst not in places:
            return False
    return True
