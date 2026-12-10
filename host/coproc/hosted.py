"""Hosted mode: the coprocessor answers LABEL and ASK from hosted models (docs/prompts.md 1, 7).

Two providers, chosen in decision D-98, both over plain HTTPS with the standard library only
(DEP-13: no new package):

  LABEL  Gemini API, generateContent with one inline PNG and a JSON reply.
         POST https://generativelanguage.googleapis.com/v1beta/models/<model>:generateContent
         header x-goog-api-key; body systemInstruction, contents[].parts[] (inlineData with
         mimeType and data, then text), generationConfig (responseMimeType, temperature,
         maxOutputTokens). Reply text at candidates[0].content.parts[].text, finishReason STOP.
         Sources: aistudio.google.com/docs/image-understanding.md?generate-content=true,
         .../docs/robotics-spatial.md?generate-content=true (camelCase REST example),
         .../api-reference/generate-content/generate-content.md (fields, finishReason values).
  ASK    Claude Messages API, non-streaming.
         POST https://api.anthropic.com/v1/messages with anthropic-version 2026-10-21, the
         server-side fallback beta header and "fallbacks": "default", max_tokens 16000. No
         temperature, top_p, top_k, thinking field or prefill (all rejected by this model).
         stop_reason is read before content; "refusal" is a decline. Sources: the claude-api
         skill, curl/examples.md and shared/model-migration.md (refusal fallbacks).

Everything a model says is untrusted input. It is parsed, checked against a schema, cut to a
length, mapped onto a closed vocabulary and range-checked before it becomes a cache-format entry
({"label", "conf", "fragile", "mass_kg"} or {"cmds"} / {"cannot"}). The C side checks again.

Failure (timeout, HTTP error, local rate limit, refusal, bad reply, no credential) never reaches
the wire as an error: HostedAnswers answers from the replay cache, else the protocol's "unknown"
reply. One log line per failure names the provider and the HTTP status, nothing else.
Keys come from the environment, or BY REFERENCE: WFS_VLM_KEY_FILE / WFS_VLM_KEY_VAR (and the LLM
pair) name an env-style file and the variable to read from it. They are never printed, logged,
cached or put in an error; only "key: loaded from file" or "key: missing" is ever logged.
"""
import base64
import csv
import http.client
import json
import math
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path

import detect
from prompts import (DETECT_LOOKS, DETECT_SYSTEM, DETECT_USER, RP1_SYSTEM, RP1_USER, RP3_SYSTEM,
                     RP3_USER)
from replay import (LABEL_RE, MAX_CMD_CHARS, MAX_REASON_CHARS, ROOT, config_int, listing_lines,
                    valid_command)

CLASS_TABLE = ROOT / "data" / "class_properties.csv"
CONFIG_H = ROOT / "qnx" / "common" / "config.h"             # holds WFS_COPROC_MASS_MAX_KG
GEMINI_BASE = "https://generativelanguage.googleapis.com"
ANTHROPIC_BASE = "https://api.anthropic.com"
ANTHROPIC_VERSION = "2026-10-21"
ANTHROPIC_BETA = "server-side-fallback-2026-07-01"
DEFAULT_VLM_MODEL = "gemini-robotics-er-2-preview"   # datasets.md 5.2; confirmed live by Opus
DEFAULT_LLM_MODEL = "claude-opus-5-5"
# Models the skill says to send "fallbacks" for; on the others the parameter may be rejected.
FALLBACK_MODELS = {"claude-fable-5-2", "claude-fable-5-1", "claude-opus-5-5", "claude-opus-5",
                   "claude-sonnet-5-5"}
# ---- tunables (the numbers this file owns; none of them are in qnx/common/config.h) ------------
# Why 16000: claude-opus-5-5 always opens a reply with a thinking block, and thinking counts toward
# max_tokens. Opus's live call with max_tokens 120 came back as stop_reason "max_tokens" holding
# only an empty thinking block and no text at all. 16000 is the most a non-streaming call may ask.
# claude_text() reads text only from "text" blocks and treats any stop_reason but "end_turn" as no
# answer, so a cut-off reply can never become an empty command list.
CLAUDE_MAX_TOKENS = 16000
GEMINI_MAX_TOKENS = 8192           # same: reasoning tokens count toward the output cap
GEMINI_REFUSAL = {"SAFETY", "RECITATION", "BLOCKLIST", "PROHIBITED_CONTENT", "SPII",
                  "IMAGE_SAFETY", "IMAGE_PROHIBITED_CONTENT"}
COLORS = ("black", "white", "grey", "red", "orange", "yellow", "green", "blue", "purple",
          "pink", "brown")         # decision D-72
SHAPES = ("box", "cylinder", "sphere", "other")
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
MAX_PNG = 1 << 20                  # the server's payload cap, repeated so this file stands alone
MAX_RESPONSE = 1 << 20
READ_CHUNK = 16384                 # reply bytes taken per read, so the deadline is checked often
DEADLINE_FACTOR = 2                # SEC-20: a whole reply may take 2 x WFS_MODEL_TIMEOUT_S
MAX_KEY_FILE = 1 << 16             # bytes read from a key file
MAX_LABEL_REPLY = 300              # bytes; docs/prompts.md 1.2 "under 300 bytes"
MAX_ASK_REPLY = 4096
MAX_SENTENCE = 300
MAX_LISTING = 1 << 16
# A mass goes on the wire as "%.3f", and the C reader refuses 0.000 (coproc_proto.c: mass > 0). So a
# mass under half a gram is sent as "-", and so is one over the C side's own limit, which is read
# from qnx/common/config.h, like config_int (SEC-21).
MASS_MIN_KG = 0.0005
# A model's mass is believed only within this factor of the class-table prior, either way (SEC-22).
MASS_PRIOR_FACTOR = 3.0
MODEL_RE = re.compile(r"^[A-Za-z0-9._-]{1,64}\Z")
KEY_RE = re.compile(r"^[\x21-\x7e]{8,512}\Z")
TOKEN_RE = re.compile(r"^[A-Za-z0-9._~+/=-]{8,4096}\Z")
DECLINED = "the model declined this request"


class ConfigError(Exception):
    """A setting is malformed. The text never contains a setting's value."""


class ModelError(Exception):
    """One hosted call failed. str() is the whole log line: provider, kind, HTTP status."""

    def __init__(self, provider, kind, status=None):
        super().__init__(f"{provider} {kind}" + (f" {status}" if status else ""))
        self.provider, self.kind, self.status = provider, kind, status


def log_failure(err):
    sys.stderr.write(f"hosted: {err}\n")
    sys.stderr.flush()


# ---- environment -------------------------------------------------------------------------------

def parse_env_text(text):
    """KEY=value lines -> {key: value}. Skips comments and blank lines, strips an optional
    'export ', quotes and ' # comment' tails. The first line for a key wins."""
    out = {}
    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith("export "):
            line = line[7:].lstrip()
        key, sep, val = line.partition("=")
        key, val = key.strip(), val.strip()
        if not sep or not re.fullmatch(r"[A-Za-z_]\w*", key) or key in out:
            continue
        q = re.match(r"""^(["'])(.*?)\1""", val)
        out[key] = q.group(2) if q else re.split(r"\s+#", val, maxsplit=1)[0].strip()
    return out


def load_dotenv(path, environ=None):
    """Sets variables from a .env file; never overrides one that already exists. Returns how
    many it set; prints nothing, so no value can leak."""
    environ = os.environ if environ is None else environ
    try:
        text = Path(path).read_text(encoding="utf-8")
    except (OSError, ValueError):
        return 0
    new = {k: v for k, v in parse_env_text(text).items() if k not in environ}
    environ.update(new)
    return len(new)


def _number(env, name, default, lo, hi, cast):
    raw = env.get(name, "").strip()
    if not raw:
        return default
    try:
        v = cast(raw)
    except ValueError:
        raise ConfigError(f"{name} must be a number") from None
    if not lo <= v <= hi:
        raise ConfigError(f"{name} must be between {lo} and {hi}")
    return v


def _provider(env, name, want):
    got = env.get(name, "").strip().lower() or want
    if got != want:
        raise ConfigError(f"{name} must be {want} in this build (decision D-98)")
    return got


def _key(env, prefix):
    """(key, source) for WFS_<prefix>_*: the key itself in WFS_<prefix>_API_KEY, else read BY
    REFERENCE: the variable named in WFS_<prefix>_KEY_VAR, from the env-style file named in
    WFS_<prefix>_KEY_FILE. source is "env", "file" or "missing". Neither the key, the file's
    contents nor its path is ever put in a message."""
    direct, kfile, kvar = (env.get(f"WFS_{prefix}_{n}", "").strip()
                           for n in ("API_KEY", "KEY_FILE", "KEY_VAR"))
    if bool(kfile) != bool(kvar):
        raise ConfigError(f"WFS_{prefix}_KEY_FILE and WFS_{prefix}_KEY_VAR go together")
    if not direct and kfile:
        if not re.fullmatch(r"[A-Za-z_]\w*", kvar):
            raise ConfigError(f"WFS_{prefix}_KEY_VAR is not a variable name")
        path = Path(os.path.expanduser(kfile))
        try:
            with open(path if path.is_absolute() else ROOT / path, encoding="utf-8") as f:
                direct = parse_env_text(f.read(MAX_KEY_FILE)).get(kvar, "").strip()
        except (OSError, ValueError):
            direct = ""
        src = "file"
    else:
        src = "env"
    if direct and not KEY_RE.match(direct):
        raise ConfigError(f"WFS_{prefix}_API_KEY or its key file holds a malformed key")
    return (direct, src) if direct else ("", "missing")


def _base(env, name, default, allow_base=False):
    """The provider's base URL. SEC-77: it must be the provider's own host, because every call
    carries a key; a proxy or a test double needs the explicit --allow-base flag."""
    base = env.get(name, "").strip().rstrip("/") or default
    if not base.startswith("https://"):
        raise ConfigError(f"{name} must start with https://")
    if not allow_base:
        want = urllib.parse.urlsplit(default).hostname
        try:
            u = urllib.parse.urlsplit(base)
            ok = (u.hostname == want and u.username is None and u.password is None
                  and u.port in (None, 443) and not (u.path or u.query or u.fragment))
        except ValueError:
            ok = False
        if not ok:
            raise ConfigError(f"{name} must be https://{want} (another host needs --allow-base)")
    return base


def find_ant(which=None):
    """SEC-77: the `ant` program, found on the PATH but never inside the current folder, where a
    planted file (or a "." in the PATH) could stand in for it. None if there is none."""
    found = (which or shutil.which)("ant")
    if not found:
        return None
    here = Path.cwd().resolve()
    real = Path(found).resolve()
    return None if real == here or here in real.parents else found


@dataclass(frozen=True)
class Config:
    vlm_model: str
    vlm_base: str
    llm_model: str
    llm_base: str
    timeout_s: float
    max_per_min: int
    vlm_key: str = field(default="", repr=False)    # repr=False: a traceback must not show keys
    llm_key: str = field(default="", repr=False)
    vlm_key_src: str = "missing"                    # "env", "file" or "missing"
    llm_key_src: str = "missing"

    @classmethod
    def from_env(cls, env=None, allow_base=False):
        env = os.environ if env is None else env
        _provider(env, "WFS_VLM_PROVIDER", "gemini")
        _provider(env, "WFS_LLM_PROVIDER", "anthropic")
        vlm_model = env.get("WFS_VLM_MODEL", "").strip() or DEFAULT_VLM_MODEL
        llm_model = env.get("WFS_LLM_MODEL", "").strip() or DEFAULT_LLM_MODEL
        for name, m in (("WFS_VLM_MODEL", vlm_model), ("WFS_LLM_MODEL", llm_model)):
            if not MODEL_RE.match(m):
                raise ConfigError(f"{name} is malformed")
        vlm_key, vlm_src = _key(env, "VLM")
        llm_key, llm_src = _key(env, "LLM")
        return cls(vlm_model=vlm_model, llm_model=llm_model,
                   vlm_base=_base(env, "WFS_VLM_BASE_URL", GEMINI_BASE, allow_base),
                   llm_base=_base(env, "WFS_LLM_BASE_URL", ANTHROPIC_BASE, allow_base),
                   timeout_s=_number(env, "WFS_MODEL_TIMEOUT_S", 20.0, 1, 120, float),
                   max_per_min=_number(env, "WFS_MODEL_MAX_PER_MIN", 20, 1, 600, int),
                   vlm_key=vlm_key, llm_key=llm_key, vlm_key_src=vlm_src, llm_key_src=llm_src)

    def secrets(self):
        return [s for s in (self.vlm_key, self.llm_key) if s]

    def key_lines(self):
        """One line per key, safe to log: where it came from, never what it is."""
        word = {"file": "loaded from file", "env": "loaded from environment",
                "missing": "missing"}
        return [f"{p}: key: {word[src]}" for p, src in (("gemini", self.vlm_key_src),
                                                       ("anthropic", self.llm_key_src))]

    def problems(self, which=None):
        """{'gemini': text or None, 'anthropic': text or None}: why a provider cannot be used."""
        gem = cla = None
        if not self.vlm_key:
            gem = "key: missing (set WFS_VLM_API_KEY, or WFS_VLM_KEY_FILE and WFS_VLM_KEY_VAR)"
        if not self.llm_key and not find_ant(which):
            cla = ("no Claude credential (set WFS_LLM_API_KEY, or WFS_LLM_KEY_FILE and "
                   "WFS_LLM_KEY_VAR, or sign in with ant)")
        return {"gemini": gem, "anthropic": cla}


@dataclass(frozen=True)
class ClassRow:
    """What data/class_properties.csv says about one class: the prior a model answer is held to."""
    density: float      # kg/m3
    fill: float         # fraction of the bounding volume that is solid
    fragile: bool


def mass_max_kg(path=None):
    """WFS_COPROC_MASS_MAX_KG, read from qnx/common/config.h so Python never copies it."""
    path = Path(path or CONFIG_H)
    try:
        text = path.read_text(encoding="utf-8")
    except (OSError, ValueError):
        raise ConfigError(f"cannot read {path.name}") from None
    m = re.search(r"^#define\s+WFS_COPROC_MASS_MAX_KG\s+([0-9]+(?:\.[0-9]+)?)", text, re.M)
    if not m:
        raise ConfigError("WFS_COPROC_MASS_MAX_KG not found in config.h")
    return float(m.group(1))


_PLAIN_NUMBER = re.compile(r"[0-9]+(?:\.[0-9]+)?\Z")
_FLAG_COLUMNS = ("container", "graspable", "stack_on")     # optional; fragile is required


def config_number(name):
    """A plain decimal #define from qnx/common/config.h (an integer or a fraction), so Python never
    copies a tunable. config_int takes integers only."""
    text = CONFIG_H.read_text(encoding="utf-8")
    m = re.search(rf"^#define\s+{name}\s+([0-9]+(?:\.[0-9]+)?)(?![0-9.eE])", text, re.M)
    if not m:
        raise ConfigError(f"{name} not found in config.h")
    return float(m.group(1))


def _cell(text):
    """What qnx/scene/mass.c trims from a field: spaces, tabs and a carriage return."""
    return text.strip(" \t\r")


def _table_lines(lines):
    """The lines of a table that carry data: not blank and not a comment, as mass.c skips them."""
    for ln in lines:
        text = _cell(ln.rstrip("\n"))
        if text and not text.startswith("#"):
            yield ln


def _plain_number(text):
    """SEC-68: digits with an optional fraction and nothing else. float() alone would take 7_800,
    inf, nan and 1e3, and the C reader's strtod takes hex and inf: the two must not disagree."""
    t = _cell(text)
    if not _PLAIN_NUMBER.match(t):
        raise ValueError(t)
    return float(t)


def _flag(text):
    """SEC-68: exactly the string 0 or 1. "true", "1.0" and "01" are errors, not false."""
    t = _cell(text)
    if t not in ("0", "1"):
        raise ValueError(t)
    return t == "1"


def load_classes(path=None):
    """{class name: ClassRow} from data/class_properties.csv. The names are the only labels a
    model may give; the rows are what its fragile flag and mass are checked against.
    SEC-68, with tests/vectors/class_table: a flag is 0 or 1, a number is a plain decimal, density
    is 1 to 30000 and fill 0.01 to 1 (inclusive), a class in two rows is an error, a class name
    is [a-z0-9]+(-[a-z0-9]+)* of at most WFS_LABEL_MAX characters, columns are found by their
    exact header name in any order (at most 16 header fields, none twice), and the fragile column
    is required. Each is refused, the whole table, never guessed or skipped; a leading byte order
    mark is skipped. So this reader and qnx/scene/mass.c cannot read one file two ways."""
    path = Path(path or CLASS_TABLE)
    try:
        with open(path, newline="", encoding="utf-8-sig") as f:      # -sig: skip a leading BOM
            # QUOTE_NONE: split on commas only, as mass.c does; a quote stays in the field
            rows = list(csv.reader(_table_lines(f), quoting=csv.QUOTE_NONE))
    except (OSError, ValueError, csv.Error) as e:
        raise ConfigError(f"cannot read {path.name}: {type(e).__name__}") from None
    if not rows:
        raise ConfigError(f"{path.name}: no header")
    head = [_cell(h) for h in rows[0]]
    need = ("class", "density_kg_m3", "fill_factor", "fragile")
    max_fields = config_int("WFS_MASS_HEADER_MAX_FIELDS")
    if len(head) > max_fields or len(set(head)) != len(head):
        raise ConfigError(f"{path.name}: the header has more than {max_fields} fields "
                          f"or a name twice")
    if any(h not in head for h in need):
        raise ConfigError(f"{path.name}: columns {', '.join(need)} are required")
    col = {h: head.index(h) for h in need}
    flags = [head.index(h) for h in _FLAG_COLUMNS if h in head]
    name_max = config_int("WFS_LABEL_MAX")
    dens_min = config_number("WFS_MASS_DENSITY_MIN_KG_M3")
    dens_max = config_number("WFS_MASS_DENSITY_MAX_KG_M3")
    fill_min = config_number("WFS_MASS_FILL_MIN")
    fill_max = config_number("WFS_MASS_FILL_MAX")
    classes = {}
    for r in rows[1:]:
        name = _cell(r[col["class"]]) if col["class"] < len(r) else ""
        if len(name) > name_max or not LABEL_RE.match(name):
            raise ConfigError(f"{path.name}: a class name is lower case letters, digits and "
                              f"single hyphens, at most {name_max} characters")
        if name in classes:
            raise ConfigError(f"{path.name}: {name} is in more than one row")
        try:
            row = ClassRow(_plain_number(r[col["density_kg_m3"]]),
                           _plain_number(r[col["fill_factor"]]), _flag(r[col["fragile"]]))
            for i in flags:             # a short row leaves the optional flag at its default
                if i < len(r):
                    _flag(r[i])
        except (ValueError, IndexError):
            raise ConfigError(f"{path.name}: bad row for {name}") from None
        if not (dens_min <= row.density <= dens_max and fill_min <= row.fill <= fill_max):
            raise ConfigError(f"{path.name}: bad row for {name}")
        classes[name] = row
    if "unknown" not in classes:
        raise ConfigError(f"{path.name}: no unknown row")
    return classes


# ---- rate limit and transport -------------------------------------------------------------------

class TokenBucket:
    """per_min calls a minute, burst of per_min. No thread of its own; the lock is only for the
    server's connection threads."""

    def __init__(self, per_min, clock=time.monotonic):
        self.cap, self.rate, self.clock = float(per_min), per_min / 60.0, clock
        self.tokens, self.t, self.lock = self.cap, clock(), threading.Lock()

    def take(self):
        with self.lock:
            now = self.clock()
            self.tokens = min(self.cap, self.tokens + (now - self.t) * self.rate)
            self.t = now
            if self.tokens >= 1.0:
                self.tokens -= 1.0
                return True
            return False

    def wait_s(self):
        with self.lock:
            return max(0.0, (1.0 - self.tokens) / self.rate)


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_a, **_k):
        return None    # a redirect would carry the key to another host


_opener = None


def _get_opener():
    global _opener
    if _opener is None:
        _opener = urllib.request.build_opener(
            urllib.request.HTTPSHandler(context=ssl.create_default_context()), _NoRedirect)
    return _opener


def _read_body(provider, r, deadline, clock):
    """The reply body in chunks, so a drip of bytes is stopped at the deadline (SEC-20): the
    socket timeout restarts on every byte and would never fire."""
    read = getattr(r, "read1", r.read)       # read1: whatever has arrived, not "wait for n bytes"
    chunks, size = [], 0
    while True:
        chunk = read(READ_CHUNK)
        if not chunk:
            return b"".join(chunks)
        chunks.append(chunk)
        size += len(chunk)
        if size > MAX_RESPONSE:
            raise ModelError(provider, "invalid")
        if clock() > deadline:
            raise ModelError(provider, "timeout")


def post_json(provider, url, headers, body, timeout, clock=None):
    """POSTs body as JSON. Returns the parsed reply (a dict) or raises ModelError, whatever the
    peer does: nothing but ModelError leaves this function (SEC-19). No error text from urllib is
    kept: it could name the URL, and the only thing worth knowing is the HTTP status."""
    clock = clock or time.monotonic                        # looked up late: tests patch it
    deadline = clock() + DEADLINE_FACTOR * timeout
    req = urllib.request.Request(url, data=json.dumps(body).encode("ascii"), headers=headers,
                                 method="POST")
    try:
        with _get_opener().open(req, timeout=timeout) as r:
            raw = _read_body(provider, r, deadline, clock)
        doc = json.loads(raw)
    except urllib.error.HTTPError as e:
        status = e.code
        e.close()
        raise ModelError(provider, "http", status) from None
    except (TimeoutError, socket.timeout):
        raise ModelError(provider, "timeout") from None
    except urllib.error.URLError as e:
        slow = isinstance(e.reason, (TimeoutError, socket.timeout))
        raise ModelError(provider, "timeout" if slow else "network") from None
    except OSError:
        raise ModelError(provider, "network") from None
    except (http.client.HTTPException, ValueError, RecursionError):
        # a bad status line, a cut-off or oversize header, a bad JSON text, JSON nested too deep
        raise ModelError(provider, "invalid") from None
    if not isinstance(doc, dict):
        raise ModelError(provider, "invalid")
    return doc


# ---- request builders (pure) --------------------------------------------------------------------

def gemini_request(cfg, png, shape, sizes, color):
    """(url, headers, body) for one LABEL. sizes is three numeric strings from the request line."""
    measured = RP1_USER.replace("[image]\n", "", 1).format(**{
        "class": shape, "sx": sizes[0], "sy": sizes[1], "sz": sizes[2],
        "color": color if color in COLORS else "unknown"})   # a colour outside D-72 is dropped
    body = {
        "systemInstruction": {"parts": [{"text": RP1_SYSTEM}]},
        "contents": [{"parts": [
            {"inlineData": {"mimeType": "image/png", "data": base64.b64encode(png).decode()}},
            {"text": measured}]}],
        "generationConfig": {"responseMimeType": "application/json", "temperature": 0,
                             "maxOutputTokens": GEMINI_MAX_TOKENS}}
    url = f"{cfg.vlm_base}/v1beta/models/{cfg.vlm_model}:generateContent"
    return url, {"x-goog-api-key": cfg.vlm_key, "Content-Type": "application/json"}, body


def class_lines(classes):
    """The {classes} of the DETECT prompt: "- name: look" for each class of the table but unknown,
    in table order. A class with no look is listed by name only."""
    return "\n".join(f"- {c}: {DETECT_LOOKS[c]}" if c in DETECT_LOOKS else f"- {c}"
                     for c in classes if c != "unknown")


def detect_request(cfg, jpeg, classes):
    """(url, headers, body) for one DETECT: one inline JPEG, the detection prompt (RP-5) and the
    classes, each with its look, that the model must pick from."""
    body = {
        "systemInstruction": {"parts": [{"text": DETECT_SYSTEM}]},
        "contents": [{"parts": [
            {"inlineData": {"mimeType": "image/jpeg", "data": base64.b64encode(jpeg).decode()}},
            {"text": DETECT_USER.format(classes=class_lines(classes))}]}],
        "generationConfig": {"responseMimeType": "application/json", "temperature": 0,
                             "maxOutputTokens": GEMINI_MAX_TOKENS}}
    url = f"{cfg.vlm_base}/v1beta/models/{cfg.vlm_model}:generateContent"
    return url, {"x-goog-api-key": cfg.vlm_key, "Content-Type": "application/json"}, body


def claude_request(cfg, auth, user, groups, listing, sentence, max_cmds):
    """(url, headers, body) for one ASK. auth is the credential header from claude_auth()."""
    headers = {"Content-Type": "application/json", "anthropic-version": ANTHROPIC_VERSION, **auth}
    body = {"model": cfg.llm_model, "max_tokens": CLAUDE_MAX_TOKENS,
            "system": RP3_SYSTEM.format(max_cmds=max_cmds),
            "messages": [{"role": "user", "content": RP3_USER.format(
                user=user, groups=groups, tree_listing=listing, sentence=sentence)}]}
    if cfg.llm_model in FALLBACK_MODELS:
        headers["anthropic-beta"] = ANTHROPIC_BETA
        body["fallbacks"] = "default"
    return f"{cfg.llm_base}/v1/messages", headers, body


def claude_auth(cfg, which=None, run=None):
    """The credential header: WFS_LLM_API_KEY, else the `ant` sign-in, else ModelError."""
    run = run or subprocess.run     # looked up late: tests patch it, and shutil.which
    if cfg.llm_key:
        return {"x-api-key": cfg.llm_key}
    ant = find_ant(which)
    if ant:
        try:
            # cwd is a neutral folder: another program called "ant" must not find a build file.
            r = run([ant, "auth", "print-credentials", "--access-token"], capture_output=True,
                    text=True, timeout=15, check=False, cwd=tempfile.gettempdir())
            token = r.stdout.strip() if r.returncode == 0 else ""
        except (OSError, subprocess.SubprocessError):
            token = ""
        if TOKEN_RE.match(token):
            return {"Authorization": f"Bearer {token}"}
    raise ModelError("anthropic", "no Claude credential")


# ---- reply readers (pure) -----------------------------------------------------------------------

def _dict(x):
    return x if isinstance(x, dict) else {}


def gemini_text(provider, resp):
    """The reply text, or ModelError: refusal when blocked, invalid when anything is off."""
    if _dict(resp.get("promptFeedback")).get("blockReason"):
        raise ModelError(provider, "refusal")
    cands = resp.get("candidates")
    if not isinstance(cands, list) or not cands:
        raise ModelError(provider, "invalid")
    cand = _dict(cands[0])
    reason = cand.get("finishReason")
    if reason in GEMINI_REFUSAL:
        raise ModelError(provider, "refusal")
    parts = _dict(cand.get("content")).get("parts")
    texts = [p.get("text") for p in parts if isinstance(p, dict)] if isinstance(parts, list) else []
    if reason != "STOP" or not texts or not all(isinstance(t, str) for t in texts):
        raise ModelError(provider, "invalid")
    return "".join(texts)


def claude_text(provider, resp):
    """stop_reason first, content second. A refusal means the whole fallback chain declined."""
    stop = resp.get("stop_reason")
    if stop == "refusal":
        raise ModelError(provider, "refusal")
    content = resp.get("content")
    if stop != "end_turn" or not isinstance(content, list):
        raise ModelError(provider, "invalid")
    texts = [b.get("text") for b in content if isinstance(b, dict) and b.get("type") == "text"]
    if not texts or not all(isinstance(t, str) for t in texts):
        raise ModelError(provider, "invalid")
    return "".join(texts)


def _reject_constant(_name):
    raise ValueError("NaN or Infinity")


def _is_number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)


def mass_prior_kg(row, shape, sizes):
    """docs/decisions.md D-59: volume x density x fill factor. sizes are the LABEL line's full
    bounding extents (D-88), so a cylinder is pi/4 sx sy sz and a sphere pi/6 sx sy sz; the box
    volume stands in for "other". 0.0 when the extents give no volume."""
    sx, sy, sz = (float(v) for v in sizes)
    volume = sx * sy * sz * {"cylinder": math.pi / 4, "sphere": math.pi / 6}.get(shape, 1.0)
    return volume * row.density * row.fill


def class_label(raw, classes):
    """The class of the table that a model's label names, else "unknown" (LABEL and DETECT)."""
    label = re.sub(r"[ _]+", "-", raw.strip().lower())
    known = len(label) <= config_int("WFS_LABEL_MAX") and LABEL_RE.match(label) and label in classes
    return label if known else "unknown"


def parse_label(provider, text, classes, shape="box", sizes=("0", "0", "0"), mass_max=None):
    """RP-1 reply text -> {"label", "conf", "fragile", "mass_kg"} or ModelError("invalid").
    The label is always a class of the table, else "unknown". Other keys, material and any colour
    the model adds, are not forwarded. classes is load_classes(); shape and sizes are the request's.
    The table has the last word on safety (SEC-22): the object is fragile if the model OR the
    table says so, and a mass more than 3x off the table's prior either way is dropped."""
    bad = ModelError(provider, "invalid")
    if len(text.encode("utf-8", "replace")) > MAX_LABEL_REPLY:
        raise bad
    try:
        doc = json.loads(text.strip(), parse_constant=_reject_constant)
    except ValueError:
        raise bad from None
    if not isinstance(doc, dict) or not isinstance(doc.get("label"), str):
        raise bad
    conf, fragile, mass = doc.get("conf"), doc.get("fragile"), doc.get("mass_kg")
    # conf out of 0..1 is rejected, not clamped: 91 (percent) would clamp to a sure thing.
    if not _is_number(conf) or not 0 <= conf <= 1 or not isinstance(fragile, bool):
        raise bad
    label = class_label(doc["label"], classes)
    row = classes[label]
    fragile = fragile or row.fragile             # the model can add fragility, never remove it
    mass_max = mass_max_kg() if mass_max is None else mass_max
    prior = mass_prior_kg(row, shape, sizes)
    if (not _is_number(mass) or not MASS_MIN_KG <= mass <= mass_max or prior <= 0
            or not prior / MASS_PRIOR_FACTOR <= mass <= prior * MASS_PRIOR_FACTOR):
        mass = None                              # a guess nobody can trust is dropped, not fatal
    return {"label": label, "conf": float(conf), "fragile": fragile,
            "mass_kg": None if mass is None else round(float(mass), 3)}


def clean_reason(text):
    """A CANNOT reason from a model: plain printable ASCII, one line, short."""
    s = " ".join(re.sub(r"[^A-Za-z0-9 .,'()/_-]", " ", text).split())[:MAX_REASON_CHARS].strip()
    return s or "the request cannot be done with these commands"


def clean_listing(text):
    """SEC-72: of a tree listing, only the lines that are /world paths reach the model (see
    replay.listing_lines). Any other line is dropped, so a name cannot carry a sentence."""
    return "\n".join(listing_lines(text))


def parse_ask(provider, text, max_cmds):
    """RP-3 reply text -> {"cmds": [...]} or {"cannot": "..."}, or ModelError("invalid").
    Every command line must be one of the four whitelisted forms or the whole reply is thrown
    away (docs/prompts.md 1.3)."""
    bad = ModelError(provider, "invalid")
    if len(text) > MAX_ASK_REPLY:
        raise bad
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    if not lines:
        raise bad
    m = re.match(r"^CANNOT:\s*(.*)$", lines[0])
    if m:
        if len(lines) != 1:
            raise bad
        return {"cannot": clean_reason(m.group(1))}
    if len(lines) > max_cmds or not all(len(c) <= MAX_CMD_CHARS and valid_command(c)
                                        for c in lines):
        raise bad
    return {"cmds": lines}


# ---- the two calls ------------------------------------------------------------------------------

def _ascii(s):
    return s.encode("ascii", "replace").decode("ascii")


def _size_text(s):
    try:
        v = float(s)
    except ValueError:
        v = -1.0
    if not 0 <= v <= 10:
        raise ModelError("gemini", "invalid")
    return f"{v:.3f}"


class Hosted:
    """Raw hosted answers: every method returns a cache-format entry or raises ModelError."""

    def __init__(self, cfg, classes, clock=time.monotonic, wait_on_rate=False, sleep=time.sleep):
        self.cfg, self.classes, self.clock = cfg, classes, clock
        self.mass_max = mass_max_kg()
        self.buckets = {p: TokenBucket(cfg.max_per_min, clock) for p in ("gemini", "anthropic")}
        self.wait_on_rate, self.sleep = wait_on_rate, sleep

    def _call(self, provider, request):
        url, headers, body = request
        bucket = self.buckets[provider]
        while not bucket.take():
            if not self.wait_on_rate:       # a live server never queues behind the limit
                raise ModelError(provider, "rate limit")
            self.sleep(bucket.wait_s())
        return post_json(provider, url, headers, body, self.cfg.timeout_s, self.clock)

    def label(self, png, shape, color, sizes):
        if not self.cfg.vlm_key:
            raise ModelError("gemini", "not configured")
        if shape not in SHAPES or not png.startswith(PNG_MAGIC) or len(png) > MAX_PNG:
            raise ModelError("gemini", "invalid")
        sizes = [_size_text(s) for s in sizes]
        resp = self._call("gemini", gemini_request(self.cfg, png, shape, sizes, color))
        return parse_label("gemini", gemini_text("gemini", resp), self.classes, shape, sizes,
                           self.mass_max)

    def detect(self, jpeg, w, h):
        """The detections of one frame (a list, possibly empty) or ModelError."""
        if not self.cfg.vlm_key:
            raise ModelError("gemini", "not configured")
        if (not jpeg.startswith(detect.JPEG_MAGIC) or len(jpeg) > detect.MAX_JPEG
                or not (1 <= w <= detect.MAX_DIM and 1 <= h <= detect.MAX_DIM)):
            raise ModelError("gemini", "invalid")
        resp = self._call("gemini", detect_request(self.cfg, jpeg, self.classes))
        try:
            dets = detect.parse_detections(gemini_text("gemini", resp), w, h)
        except detect.BadReply:
            raise ModelError("gemini", "invalid") from None
        for d in dets:                  # the same table guard as LABEL: any other label is unknown
            label = class_label(d["label"], self.classes)
            if label == "unknown":      # remapped or said outright: little is known (fit caps too)
                d["conf"] = min(d["conf"], detect.UNKNOWN_CONF)
            d["label"] = label
        dets.sort(key=lambda d: -d["conf"])      # stable; the reply is most confident first
        return dets

    def ask(self, sentence, user="alex", groups="mover", listing=""):
        sentence, listing = _ascii(sentence).strip(), clean_listing(_ascii(listing))
        if not sentence or len(sentence) > MAX_SENTENCE or len(listing) > MAX_LISTING:
            raise ModelError("anthropic", "invalid")
        auth = claude_auth(self.cfg)
        req = claude_request(self.cfg, auth, user, groups, listing, sentence,
                             config_int("WFS_ASK_MAX_CMDS"))
        resp = self._call("anthropic", req)
        return parse_ask("anthropic", claude_text("anthropic", resp),
                         config_int("WFS_ASK_MAX_CMDS"))


class HostedAnswers:
    """What the server's reply builders call, in place of replay.Cache. Same two methods, the
    same entry shapes; hosted first, then the replay cache, then the protocol's 'unknown'."""

    def __init__(self, hosted, cache, log=log_failure):
        self.hosted, self.cache, self.log = hosted, cache, log

    def label(self, png, shape, color, sizes=("0", "0", "0")):
        try:
            return self.hosted.label(png, shape, color, sizes)
        except ModelError as e:
            self.log(e)
        except Exception:      # SEC-19: whatever else goes wrong still ends in the cache answer
            self.log(ModelError("gemini", "error"))
        return self.cache.label(png, shape, color, sizes)

    def ask(self, sentence, user="alex", groups="mover", listing=""):
        try:
            return self.hosted.ask(sentence, user, groups, listing)
        except ModelError as e:
            self.log(e)
            if e.kind == "refusal":
                return self.cache.ask(sentence) or {"cannot": DECLINED}
        except Exception:
            self.log(ModelError("anthropic", "error"))
        return self.cache.ask(sentence)


class HostedDetect:
    """DETECT answers: the hosted model first, then data/cache/detect.json, then None (NONE)."""

    def __init__(self, hosted, cache, log=log_failure):
        self.hosted, self.cache, self.log = hosted, cache, log

    def detect(self, jpeg, w, h):
        try:
            return self.hosted.detect(jpeg, w, h)
        except ModelError as e:
            self.log(e)
        except Exception:
            self.log(ModelError("gemini", "error"))
        return self.cache.detect(jpeg, w, h)
