"""DETECT: the real-camera object detector of the coprocessor (server side).

The grammar below is the one Opus pinned (docs/prompts.md 7); lane L4 writes the C side from the
same text. The prompt is docs/prompts.md 1.4.1, in prompts.py. One request per line, ASCII, newline-terminated:

  DETECT <id> <w> <h> <n>\\n      then exactly n bytes of JPEG
      id: 1 to 9 digits. w, h: 1 to 4096 (the frame's size in pixels). n: 1 to 1048576.
  ->  DETS <id> <k>\\n            k from 0 to 16, then exactly k lines
        DET <id> <i> <label> <conf> <x0> <y0> <x1> <y1>\\n
        i runs 0..k-1, most confident first. label is [a-z0-9-], at most WFS_LABEL_MAX bytes.
        conf is 0..1 with two decimals. The box is integer pixels, 0 <= x0 < x1 <= w and
        0 <= y0 < y1 <= h.
  |   NONE <id>\\n                no answer: a frame the replay cache does not know, or a hosted call
                                 that failed with nothing cached
  |   ERR <reason>\\n

Hosted mode asks the hosted vision model for JSON [{"label", "box_2d": [ymin, xmin, ymax, xmax],
"conf"}] with the box normalised to 0..1000 (the form the model's robotics documentation gives),
converts it to pixels, and trusts none of it: every field is range-checked here, and again when
the reply is written (fit). Hosted.detect then maps each label to a class of
data/class_properties.csv or "unknown", as LABEL does; NON_OBJECTS are dropped before either.
"conf" is asked for so that the 16 most confident can be kept; a
detection that omits it gets DEFAULT_CONF. Replay mode answers from data/cache/detect.json, keyed by
the sha256 of the JPEG, so the walkthrough runs offline (record.py writes it).
"""
import hashlib
import json
import math
import re
from pathlib import Path

from prompts import DETECT_VERSION      # of the prompt and of detect.json
from replay import CacheError, check_recording_version, config_int

MAX_DETS = 16
MAX_DIM = 4096
MAX_JPEG = 1 << 20             # the server's payload cap, repeated so this file stands alone
JPEG_MAGIC = b"\xff\xd8\xff"
MAX_TEXT = 1 << 14             # bytes of model text looked at
MAX_ITEMS = 64                 # entries of the model's list looked at
DEFAULT_CONF = 0.5
UNKNOWN_CONF = 0.3             # most conf left to a label the class table does not know (the QNX
                               # side applies a label only from WFS_LABEL_CONF_MIN, 0.5, upward)
LABEL_RE = re.compile(r"^[a-z0-9]+(-[a-z0-9]+)*\Z")
SHA_RE = re.compile(r"^[0-9a-f]{64}\Z")

# Labels that must never become a file in /world. The arm is masked out of the frame anyway (L3),
# and a person or a hand at the real desk is not stock. A detection is dropped when any hyphen-
# separated word of its label (a trailing "s" ignored) is one of these, before the 16 most confident
# are chosen and again by fit() on every reply, whatever its source. A false drop, such as
# "robot-vacuum", is the safe side.
NON_OBJECTS = frozenset({"arm", "robot", "gripper", "hand", "finger", "person", "people", "human",
                         "face"})


def is_non_object(label):
    return any(w.rstrip("s") in NON_OBJECTS or w in NON_OBJECTS for w in label.split("-"))


class BadReply(ValueError):
    """The model's text is not a usable detection list."""


def sanitize_label(raw):
    """Lower case, runs of anything but a-z0-9 become one hyphen, cut to WFS_LABEL_MAX."""
    s = re.sub(r"[^a-z0-9]+", "-", raw.lower()).strip("-")[:config_int("WFS_LABEL_MAX")]
    return s.strip("-") or "unknown"


def _reject_constant(_name):
    raise ValueError("NaN or Infinity")


def _number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)


def _strip_fence(text):
    t = text.strip()
    m = re.match(r"^```[A-Za-z]*[ \t]*\r?\n(.*?)\r?\n?```\Z", t, re.S)
    return m.group(1).strip() if m else t


def _one(item, w, h):
    """One model entry -> {"label", "conf", "box": [x0, y0, x1, y1]} in pixels, or None."""
    if not isinstance(item, dict) or not isinstance(item.get("label"), str):
        return None
    box = item.get("box_2d")
    if not isinstance(box, list) or len(box) != 4 or not all(_number(v) for v in box):
        return None
    conf = item.get("conf", DEFAULT_CONF)
    if not _number(conf) or not 0 <= conf <= 1:
        return None
    ymin, xmin, ymax, xmax = (min(1000.0, max(0.0, float(v))) for v in box)
    x0, x1 = math.floor(xmin * w / 1000), math.ceil(xmax * w / 1000)
    y0, y1 = math.floor(ymin * h / 1000), math.ceil(ymax * h / 1000)
    x0, y0, x1, y1 = max(0, x0), max(0, y0), min(w, x1), min(h, y1)
    if x1 <= x0 or y1 <= y0:                       # empty, flipped or entirely off the frame
        return None
    label = sanitize_label(item["label"])
    if is_non_object(label):
        return None
    return {"label": label, "conf": float(conf), "box": [x0, y0, x1, y1]}


def parse_detections(text, w, h):
    """The model's text -> up to 16 detections, most confident first, or BadReply."""
    if len(text.encode("utf-8", "replace")) > MAX_TEXT:
        raise BadReply
    try:
        doc = json.loads(_strip_fence(text), parse_constant=_reject_constant)
    except (ValueError, RecursionError):
        raise BadReply from None
    if not isinstance(doc, list):
        raise BadReply
    dets = [d for d in (_one(item, w, h) for item in doc[:MAX_ITEMS]) if d]
    dets.sort(key=lambda d: -d["conf"])            # stable: equal confidence keeps the model's order
    return dets[:MAX_DETS]


def fit(dets, w, h):
    """The detections that satisfy the whole grammar for a w x h frame, at most 16. Run on
    everything that goes on the wire, whatever its source (model, cache file). A detection labelled
    "unknown" leaves with at most UNKNOWN_CONF, however it came to be unknown: a model that says
    "unknown" at 0.8 has said it does not know, and the QNX side must not name the object after it.
    The cap is made on a copy; a cache entry is never edited."""
    out = []
    for d in dets:
        try:
            label, conf, (x0, y0, x1, y1) = d["label"], d["conf"], d["box"]
            ok = (isinstance(label, str) and LABEL_RE.match(label) and not is_non_object(label) and
                  len(label) <= config_int("WFS_LABEL_MAX") and _number(conf) and 0 <= conf <= 1
                  and all(isinstance(v, int) and not isinstance(v, bool) for v in (x0, y0, x1, y1))
                  and 0 <= x0 < x1 <= w and 0 <= y0 < y1 <= h)
        except (KeyError, TypeError, ValueError):
            ok = False
        if ok:
            out.append({**d, "conf": UNKNOWN_CONF} if label == "unknown" and conf > UNKNOWN_CONF
                       else d)
    return out[:MAX_DETS]


def format_reply(ident, dets):
    """The DETS reply, several lines, no trailing newline (the server adds it)."""
    lines = [f"DETS {ident} {len(dets)}"]
    for i, d in enumerate(dets):
        x0, y0, x1, y1 = d["box"]
        lines.append(f"DET {ident} {i} {d['label']} {d['conf']:.2f} {x0} {y0} {x1} {y1}")
    return "\n".join(lines)


def jpeg_key(jpeg):
    return hashlib.sha256(jpeg).hexdigest()


class DetectCache:
    """Replay mode's answers: data/cache/detect.json, entries keyed by the sha256 of the JPEG,
    each {"w", "h", "dets": [{"label", "conf", "box"}]}. The file is optional: without it every
    frame is unknown."""

    def __init__(self, cache_dir=None):
        self.entries = {}
        path = Path(cache_dir) / "detect.json" if cache_dir is not None else None
        if path is None or not path.is_file():
            return
        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError) as e:
            raise CacheError(f"detect.json: cannot read: {type(e).__name__}") from None
        meta = doc.get("_meta") if isinstance(doc, dict) else None
        if (not isinstance(doc, dict) or doc.get("v") != 1 or not isinstance(doc.get("stub"), bool)
                or not isinstance(meta, dict) or not isinstance(doc.get("entries"), dict)):
            raise CacheError('detect.json: needs "v": 1, "stub", "_meta" with prompt_version, '
                             "and entries")
        check_recording_version("detect.json", meta.get("prompt_version"), DETECT_VERSION)
        for key, e in doc["entries"].items():
            if not SHA_RE.match(key) or not self._good(e):
                raise CacheError(f"detect.json: bad entry {key[:16]!r}")
        self.entries = doc["entries"]

    @staticmethod
    def _good(e):
        if not isinstance(e, dict) or set(e) != {"w", "h", "dets"} or not isinstance(e["dets"], list):
            return False
        dims = (e["w"], e["h"])
        if not all(isinstance(v, int) and not isinstance(v, bool) and 1 <= v <= MAX_DIM
                   for v in dims):
            return False
        return len(fit(e["dets"], e["w"], e["h"])) == len(e["dets"]) <= MAX_DETS

    def detect(self, jpeg, w, h):
        """The recorded detections for this exact frame, or None (a frame never recorded, or the
        same bytes announced with another size)."""
        e = self.entries.get(jpeg_key(jpeg))
        return e["dets"] if e and (e["w"], e["h"]) == (w, h) else None
