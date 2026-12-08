"""Records hosted-model answers into the replay cache (docs/datasets.md 7.4, docs/assets.md 4.4).

  WFS_CACHE_WRITE=1 python host/coproc/record.py --scenes host/coproc/record_demo.json

Runs the hosted models once per object crop (LABEL) and once per request sentence (ASK) and writes
data/cache/labels.json and agent.json in the exact format replay mode reads, "stub": false, with
the provider, model and date in _meta. It makes real, billed calls, so it is run by a person, never
by a test, and it refuses to start unless WFS_CACHE_WRITE=1. It never writes a model name or a key
anywhere but _meta, and it checks that no key text is in a file before writing it.

--scenes is one JSON file or a folder of them. A manifest (paths are relative to the file):

  {"v": 1,
   "listing_file": "listing.txt",                  or  "listing": "<text>"   (for the ASK calls)
   "objects": [{"png": "crops/gear.png", "class": "cylinder", "size": [0.06, 0.06, 0.02],
                "color": "grey"}],                 class is box, cylinder, sphere or other
   "asks":    [{"sentence": "pack order 1043", "user": "alex", "groups": "mover"}]}

Each kind is written only if every call of that kind succeeded: a half-finished recording would
replace a complete cache with a partial one. --limit N is a trial (the first N of each kind) and
writes nothing unless --out-dir names somewhere else. A crop is keyed by its sha256, and its answer
is also stored under "<class> <colour>" (when the colour is one of the 11 words) so a re-rendered
crop still finds it; the first object with a given key wins.
"""
import argparse
import datetime
import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import hosted
from prompts import PROMPT_VERSIONS
from replay import ROOT, Cache, CacheError, normalize_sentence
from server import GROUPS_RE, SHAPES, USER_RE, default_cache_dir

KINDS = {"labels.json": ("label-cache", "rp1"), "agent.json": ("agent-cache", "rp3")}
NOTES = {"labels.json": "Keys are the sha256 of each crop, and '<class> <colour>' for the same "
                        "answer. Recorded from hosted model output.",
         "agent.json": "Keys are the request sentence, lower-cased. Recorded from hosted model "
                       "output."}


class ManifestError(Exception):
    pass


def _inside(base, rel, what):
    """base / rel, which must stay inside the manifest's folder once links and .. are resolved
    (SEC-30): a manifest must not make the recorder read some other file and send it to a model."""
    path = base / rel
    try:
        ok = path.resolve().is_relative_to(base.resolve())
    except (OSError, ValueError):
        ok = False
    if not ok:
        raise ManifestError(f"{what} must stay inside the manifest folder")
    return path


def _listing(doc, base):
    if "listing_file" in doc:
        try:
            return _inside(base, doc["listing_file"], "listing_file").read_text(encoding="utf-8")
        except (OSError, ValueError, TypeError):
            raise ManifestError("listing_file cannot be read") from None
    listing = doc.get("listing", "")
    if not isinstance(listing, str):
        raise ManifestError("listing must be text")
    return listing


def load_manifests(path):
    """([object dicts], [ask dicts]) from a manifest file or every *.json in a folder."""
    p = Path(path)
    files = sorted(p.glob("*.json")) if p.is_dir() else [p]
    if not files:
        raise ManifestError(f"no manifest in {p.name}")
    objects, asks = [], []
    for f in files:
        try:
            doc = json.loads(f.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            raise ManifestError(f"{f.name}: cannot read as JSON") from None
        if not isinstance(doc, dict) or doc.get("v") != 1:
            raise ManifestError(f'{f.name}: "v" must be 1')
        listing = _listing(doc, f.parent)
        for o in doc.get("objects", []):
            objects.append(_object(f, o))
        for a in doc.get("asks", []):
            asks.append(_ask(f, a, listing))
    return objects, asks


def _object(f, o):
    if not isinstance(o, dict):
        raise ManifestError(f"{f.name}: an object must be a JSON object")
    size = o.get("size")
    if (not isinstance(o.get("png"), str) or o.get("class") not in SHAPES
            or not isinstance(size, list) or len(size) != 3
            or not isinstance(o.get("color"), str)):
        raise ManifestError(f"{f.name}: an object needs png, class, size[3] and color")
    return {"png": _inside(f.parent, o["png"], "png"), "class": o["class"],
            "size": [str(v) for v in size], "color": o["color"].lower()}


def _ask(f, a, listing):
    if not isinstance(a, dict):
        raise ManifestError(f"{f.name}: an ask must be a JSON object")
    user, groups = a.get("user", "alex"), a.get("groups", "mover")
    if (not isinstance(a.get("sentence"), str) or not isinstance(user, str)
            or not isinstance(groups, str) or not USER_RE.match(user)
            or not GROUPS_RE.match(groups)):
        raise ManifestError(f"{f.name}: an ask needs a sentence, a user and groups")
    return {"sentence": a["sentence"], "user": user, "groups": groups,
            "listing": a.get("listing", listing)}


def record(model, objects, asks, limit=None, log=print):
    """Runs the calls. Returns (labels, agent, failed_labels, failed_asks): entry dicts keyed as
    the cache wants them, and how many calls of each kind did not give an answer."""
    labels, agent, bad_labels, bad_asks = {}, {}, 0, 0
    for o in objects[:limit]:
        try:
            png = Path(o["png"]).read_bytes()
            e = model.label(png, o["class"], o["color"], o["size"])
        except OSError:
            log(f"skipped: crop file missing: {Path(o['png']).name}")
            bad_labels += 1
            continue
        except hosted.ModelError as err:
            hosted.log_failure(err)
            bad_labels += 1
            continue
        labels[hashlib.sha256(png).hexdigest()] = e
        stub = f"{o['class']} {o['color']}"
        if o["color"] in hosted.COLORS:
            if stub in labels and labels[stub] != e:
                log(f"note: {stub!r} names two different answers; the first is kept")
            labels.setdefault(stub, e)
    for a in asks[:limit]:
        try:
            e = model.ask(a["sentence"], a["user"], a["groups"], a["listing"])
        except hosted.ModelError as err:
            hosted.log_failure(err)
            bad_asks += 1
            continue
        agent[normalize_sentence(a["sentence"])] = e
    return labels, agent, bad_labels, bad_asks


def _commit():
    try:
        r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True,
                           text=True, timeout=10, check=False)
        return r.stdout.strip() if r.returncode == 0 and r.stdout.strip() else "n/a"
    except (OSError, subprocess.SubprocessError):
        return "n/a"


def build_doc(name, entries, provider_model, command, today):
    kind, prompt = KINDS[name]
    return {"v": 1, "stub": False,
            "_meta": {"kind": kind, "prompt_version": PROMPT_VERSIONS[prompt],
                      "model": provider_model, "created": today, "command": command,
                      "commit": _commit(), "note": NOTES[name]},
            "entries": entries}


def write_cache(out_dir, docs, secrets):
    """Writes the docs ({file name: document}) into out_dir, but only after the whole set has
    loaded through replay.Cache (the exact reader of replay mode) and no key text is in it."""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    texts = {n: json.dumps(d, indent=2) + "\n" for n, d in docs.items()}
    if any(s in t for t in texts.values() for s in secrets if s):
        raise CacheError("a key would have been written to the cache; nothing was written")
    empty = {"v": 1, "stub": False, "entries": {}}
    with tempfile.TemporaryDirectory() as tmp:
        for name, (_, prompt) in KINDS.items():
            if name in texts:
                text = texts[name]
            elif (out_dir / name).is_file():
                text = (out_dir / name).read_text(encoding="utf-8")
            else:
                text = json.dumps({**empty, "_meta": {"prompt_version": PROMPT_VERSIONS[prompt]}})
            (Path(tmp) / name).write_text(text, encoding="utf-8")
        Cache(tmp)    # raises CacheError if replay mode would refuse these files
    for name, text in texts.items():
        part = out_dir / (name + ".part")
        part.write_text(text, encoding="utf-8")
        os.replace(part, out_dir / name)


def main(argv=None, make_model=None):
    ap = argparse.ArgumentParser(description="Record hosted-model answers into the replay cache")
    ap.add_argument("--scenes", required=True, type=Path)
    ap.add_argument("--limit", type=int, default=None)
    ap.add_argument("--out-dir", type=Path, default=None)
    args = ap.parse_args(argv)
    hosted.load_dotenv(ROOT / ".env")
    if os.environ.get("WFS_CACHE_WRITE") != "1":
        print("refused: set WFS_CACHE_WRITE=1 to record (this makes real, billed model calls)")
        return 2
    if args.limit is not None and args.limit < 1:
        print("refused: --limit must be 1 or more")
        return 2
    if make_model is None and "PYTEST_CURRENT_TEST" in os.environ:
        print("refused: record.py makes real calls and never runs inside a test")
        return 2
    try:
        cfg = hosted.Config.from_env()
        for line in cfg.key_lines():
            print(line)
        problems = cfg.problems()
        objects, asks = load_manifests(args.scenes)
        needed = {"gemini": bool(objects), "anthropic": bool(asks)}
        missing = {p: why for p, why in problems.items() if why and needed[p]}
        for p, why in missing.items():
            print(f"refused: {p}: {why}")
        if missing:
            return 2
        model = (make_model or (lambda c: hosted.Hosted(c, hosted.load_classes(),
                                                          wait_on_rate=True)))(cfg)
    except (hosted.ConfigError, ManifestError) as e:
        print(f"refused: {e}")
        return 2
    out_dir = args.out_dir or default_cache_dir()
    write = args.limit is None or args.out_dir is not None
    labels, agent, bad_labels, bad_asks = record(model, objects, asks, args.limit)
    today = datetime.date.today().isoformat()
    command = f"record.py --scenes {args.scenes.name}"
    docs = {}
    kinds = (("labels.json", labels, bad_labels, f"gemini: {cfg.vlm_model}"),
             ("agent.json", agent, bad_asks, f"anthropic: {cfg.llm_model}"))
    for name, entries, bad, provider_model in kinds:
        if entries and not bad:
            docs[name] = build_doc(name, entries, provider_model, command, today)
        elif bad:
            print(f"not written: {name}: {bad} call(s) gave no answer")
    print(f"recorded {len(labels)} label entries, {len(agent)} agent entries")
    if docs and not write:
        print("trial run (--limit): nothing written; add --out-dir to keep the result")
    elif docs:
        try:
            write_cache(out_dir, docs, cfg.secrets())
        except (CacheError, OSError) as e:
            print(f"not written: {e}")
            return 1
        print("wrote " + ", ".join(sorted(docs)) + f" in {Path(out_dir).name}")
    return 1 if (bad_labels or bad_asks) else 0


if __name__ == "__main__":
    sys.exit(main())
