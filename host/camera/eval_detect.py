"""Send the evaluation frames to the hosted DETECT path, score the answers, record them.

  python host/camera/eval_detect.py --live --key-file <env file> [--key-var GEMINI_API_KEY]
  python host/camera/eval_detect.py                      # score the recording, no network

The model call is lane L17's: hosted.Hosted.detect from host/coproc/hosted.py (its request, its
reply checks, its label mapping), imported as a library from --hosted-dir. This file adds the
counting and capping of calls, the timing, the scoring (evalkit.py) and the recording.

Safety, in order of importance:
  * Only synthetic frames leave this machine. truth.json must say "synthetic": true and every
    JPEG must still match the sha256 it was rendered with, or --live refuses.
  * The key is read by reference. --key-file names an env-style file and --key-var the variable in
    it; hosted.Config reads it and nothing here ever holds, prints or logs it. Only the words
    "key: loaded from file" are printed.
  * --live is required for any network call, and --max-calls (25 at most) stops the run: every
    HTTP attempt counts, a retry included. --spacing-s (default 6) is the pause between calls.
  * The recording (host/coproc/recordings/detect.json, or --recording) and results.json are
    written only when every frame was answered. A partial run writes detect_partial.json and
    results_partial.json to --partial-out (default: the system temp dir), leaves the repo files
    alone and exits 3 with a one-line reason.
  * results.json records the HTTP status of every call (and the kind of a failure that has no
    status) and a Retry-After header if the reply had one. It never records a response body.
  * The first call is a probe: a 429 on it stops the run at once. Two 429s in a row stop it too (a
    quota that does not recover in one retry wait will not recover in this run).

Results are labelled in results.json as measured on host against rendered frames. They say how the
model does on clean simulator renders, which is easier than a real desk; they are not a promise
about the webcam.
"""
import argparse
import datetime
import hashlib
import json
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))

import evalkit as ek  # noqa: E402

DEFAULT_DIR = REPO / "data" / "camera" / "eval"
DEFAULT_HOSTED = REPO / "host" / "coproc"         # hosted.py and detect.py, as merged
DEFAULT_RECORDING = REPO / "host" / "coproc" / "recordings" / "detect.json"
CALL_CAP = 25
LABEL = "measured on host against rendered frames"
RETRY_WAIT_S = {429: 20.0}          # the quota; any other failure waits RETRY_DEFAULT_S
RETRY_DEFAULT_S = 5.0
SPACING_S = 6.0                     # between live calls: the quota refuses a burst
RETRY_AFTER_OK = re.compile(r"[0-9A-Za-z ,:+-]{1,40}$")      # seconds or an HTTP date, nothing else


# ---- files ---------------------------------------------------------------------------------------

def load_truth(folder):
    """truth.json of an eval folder, checked for what the rest of this file relies on."""
    doc = json.loads((Path(folder) / "truth.json").read_text())
    if doc.get("v") != 1 or not isinstance(doc.get("frames"), list) or not doc["frames"]:
        raise ValueError("truth.json: want v 1 and a list of frames")
    return doc


def read_frames(folder, doc):
    """{file: jpeg bytes}, each checked against the digest it was rendered with."""
    out = {}
    for f in doc["frames"]:
        data = (Path(folder) / f["file"]).read_bytes()
        if hashlib.sha256(data).hexdigest() != f["sha256"]:
            raise ValueError(f"{f['file']} is not the frame that was rendered (digest differs)")
        out[f["file"]] = data
    return out


def load_recording(path):
    """{sha256: [detections]} from a detect.json (L17's replay format); {} if there is none."""
    path = Path(path)
    if not path.is_file():
        return {}
    doc = json.loads(path.read_text(encoding="utf-8"))
    return {k: e["dets"] for k, e in doc.get("entries", {}).items()}


def commit():
    try:
        r = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=REPO, capture_output=True,
                           text=True, timeout=10, check=False)
        return r.stdout.strip() or "n/a"
    except (OSError, subprocess.SubprocessError):
        return "n/a"


# ---- scoring -------------------------------------------------------------------------------------

def score_all(doc, dets_by_file, latencies):
    """Per-frame records, and the aggregate over everything and over each camera group. A frame
    with no entry in dets_by_file was not answered: it is left out, not counted as zero
    detections, and listed in "unanswered"."""
    per, lat_by_group, groups = [], {}, {}
    unanswered = []
    for f in doc["frames"]:
        if f["file"] not in dets_by_file:
            unanswered.append(f["file"])
            continue
        rec = ek.score_frame(f, dets_by_file[f["file"]], tuple(doc.get("image", (640, 480))))
        rec["group"] = f["group"]
        per.append(rec)
        groups.setdefault(f["group"], []).append(rec)
        if f["file"] in latencies:
            lat_by_group.setdefault(f["group"], []).append(latencies[f["file"]])
    all_lat = [v for vs in lat_by_group.values() for v in vs]
    return {"label": LABEL, "frames": per, "unanswered": unanswered,
            "by_class": ek.class_table(per), "all": ek.aggregate(per, all_lat),
            "by_group": {g: ek.aggregate(rs, lat_by_group.get(g, ())) for g, rs in groups.items()}}


# ---- the calls -----------------------------------------------------------------------------------

class CallCounter:
    """Wraps hosted.post_json: counts every HTTP attempt, spaces them, times them, refuses past the
    cap. log has one entry per attempt: {"status", "seconds"} and, for a failure, "kind". Never a
    response body: post_json keeps none, and only its status and kind are read here."""

    def __init__(self, hosted, cap, spacing_s=0.0, sleep=time.sleep, clock=time.monotonic,
                 hint=None):
        self.hosted, self.cap, self.n, self.times, self.log = hosted, cap, 0, [], []
        self.hint = hint                              # a RetryAfterSpy, or anything with retry_after
        self.spacing_s, self._sleep, self._clock, self._last_end = spacing_s, sleep, clock, None
        self._real = hosted.post_json
        hosted.post_json = self

    def __call__(self, provider, url, headers, body, timeout, clock=None):
        if self.n >= self.cap:
            raise self.hosted.ModelError(provider, "call cap")
        if self._last_end is not None:               # a retry wait already counts towards this
            wait = self.spacing_s - (self._clock() - self._last_end)
            if wait > 0:
                self._sleep(wait)
        self.n += 1
        if self.hint:
            self.hint.retry_after = None
        t0 = time.perf_counter()
        entry = {"status": None, "kind": "error"}   # what a non-ModelError escape leaves behind
        try:
            out = self._real(provider, url, headers, body, timeout, clock)
            entry = {"status": 200}                  # urllib raises on anything but 2xx
            return out
        except self.hosted.ModelError as e:
            kind = getattr(e, "kind", None)
            entry = {"status": getattr(e, "status", None),
                     "kind": kind if isinstance(kind, str) and len(kind) <= 16 else "error"}
            after = getattr(self.hint, "retry_after", None)
            if isinstance(after, str) and RETRY_AFTER_OK.match(after):
                entry["retry_after"] = after
            raise
        finally:
            dt = time.perf_counter() - t0
            self.times.append(dt)
            self.log.append({**entry, "seconds": round(dt, 3)})
            self._last_end = self._clock()

    def restore(self):
        self.hosted.post_json = self._real


class RetryAfterSpy:
    """post_json drops the headers of an error reply. This stands in for hosted's opener, keeps the
    Retry-After header of the last HTTP error and passes everything else through untouched. It
    never reads a body."""
    retry_after = None

    def __init__(self, hosted):
        self.hosted, self._real = hosted, hosted._get_opener()
        hosted._opener = self

    def open(self, req, timeout=None):
        try:
            return self._real.open(req, timeout=timeout)
        except urllib.error.HTTPError as e:
            self.retry_after = e.headers.get("Retry-After") if e.headers is not None else None
            raise

    def restore(self):
        self.hosted._opener = self._real


def run_frames(model, doc, jpegs, counter, errors, sleep=time.sleep, log=print, attempts=2,
               quota_stop=2):
    """Detect every frame once, retrying a failed call while the cap allows. Returns
    ({file: dets}, {file: seconds of the call that answered}, {file: failure text}). The first
    call is a probe: a 429 on it ends the run. So does quota_stop 429s in a row."""
    dets, lat, failed = {}, {}, {}
    streak = 0                                      # 429s in a row
    for f in doc["frames"]:
        name = f["file"]
        for attempt in range(attempts):
            if counter.n >= counter.cap:
                failed[name] = "call cap reached"
                break
            before = len(counter.times)
            try:
                dets[name] = model.detect(jpegs[name], f["w"], f["h"])
            except errors as e:                     # str(e) is provider, kind and HTTP status only
                failed[name] = str(e)
                log(f"{name}: failed: {e} (call {counter.n} of {counter.cap})")
                streak = streak + 1 if getattr(e, "status", None) == 429 else 0
                if streak and (counter.n == 1 or streak >= quota_stop):
                    log("quota: not trying again")
                    return dets, lat, failed
                if attempt + 1 < attempts:
                    sleep(RETRY_WAIT_S.get(getattr(e, "status", None), RETRY_DEFAULT_S))
                continue
            streak = 0
            failed.pop(name, None)
            if len(counter.times) > before:
                lat[name] = counter.times[-1]
            log(f"{name}: {len(dets[name])} detections, "
                f"{lat.get(name, 0.0):.1f} s, call {counter.n} of {counter.cap}")
            break
    return dets, lat, failed


def recording_text(detect, doc, dets, model_name, command):
    """The text of a detect.json in L17's replay format, and the number of entries in it."""
    entries = {}
    for f in doc["frames"]:
        if f["file"] in dets:
            entries[f["sha256"]] = {"w": f["w"], "h": f["h"], "dets": dets[f["file"]]}
    out = {"v": 1, "stub": False,
           "_meta": {"kind": "detect-cache", "prompt_version": detect.DETECT_VERSION,
                     "model": f"gemini: {model_name}",
                     "created": datetime.date.today().isoformat(), "command": command,
                     "commit": commit(),
                     "note": "Keys are the sha256 of each JPEG frame. Recorded from hosted model "
                             "output on synthetic frames rendered by host/camera/eval_frames.py "
                             "(data/camera/eval), not on a real camera."},
           "entries": entries}
    return json.dumps(out, indent=1) + "\n", len(entries)


def write_recording(hosted_mods, path, jpegs_by_file, doc, dets, model_name, command):
    """detect.json, loaded back through L17's own DetectCache before it replaces the file.
    Returns the number of entries."""
    text, n = recording_text(hosted_mods["detect"], doc, dets, model_name, command)
    detect = hosted_mods["detect"]
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "detect.json").write_text(text, encoding="utf-8")
        detect.DetectCache(tmp)                      # raises if replay mode would refuse it
    Path(path).write_text(text, encoding="utf-8")
    return n


def import_hosted(hosted_dir):
    """L17's hosted.py and detect.py as a library. No bytecode is written into its tree."""
    hosted_dir = Path(hosted_dir)
    if not (hosted_dir / "hosted.py").is_file():
        raise SystemExit(f"eval_detect: no hosted.py in {hosted_dir} (--hosted-dir)")
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(hosted_dir))
    import detect
    import hosted
    if not hasattr(hosted.Hosted, "detect"):
        raise SystemExit("eval_detect: that hosted.py has no DETECT yet")
    return {"hosted": hosted, "detect": detect}


def live(a, doc, jpegs):
    mods = import_hosted(a.hosted_dir)
    hosted = mods["hosted"]
    env = {"WFS_VLM_KEY_FILE": a.key_file, "WFS_VLM_KEY_VAR": a.key_var,
           "WFS_MODEL_TIMEOUT_S": str(a.timeout), "WFS_MODEL_MAX_PER_MIN": str(CALL_CAP)}
    try:
        cfg = hosted.Config.from_env(env)
    except hosted.ConfigError as e:
        raise SystemExit(f"eval_detect: {e}")
    for line in cfg.key_lines():
        if line.startswith("gemini"):
            print(line)
    if not cfg.vlm_key:
        raise SystemExit("eval_detect: no Gemini key found (--key-file and --key-var)")
    try:
        hosted.mass_max_kg()
    except hosted.ConfigError:
        # A branch whose coproc_proto.h lacks WFS_COPROC_MASS_MAX_KG (L17's worktree before L4 is
        # merged). The limit only checks LABEL's mass answer; DETECT never reads it.
        hosted.mass_max_kg = lambda path=None: 50.0
    model = hosted.Hosted(cfg, hosted.load_classes(REPO / "data" / "class_properties.csv"),
                          wait_on_rate=True)
    try:
        spy = RetryAfterSpy(hosted)
    except AttributeError:                          # a hosted.py without its opener: no hint
        spy = None
    counter = CallCounter(hosted, a.max_calls, a.spacing_s, hint=spy)
    try:
        dets, lat, failed = run_frames(model, doc, jpegs, counter, (hosted.ModelError,))
    finally:
        counter.restore()
        if spy:
            spy.restore()
    print(f"{counter.n} model calls made (cap {a.max_calls})")
    return dets, lat, failed, {"model": cfg.vlm_model, "calls": counter.n, "call_cap": a.max_calls,
                               "spacing_s": a.spacing_s, "call_log": counter.log}, mods


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--folder", type=Path, default=DEFAULT_DIR, help="frames and truth.json")
    ap.add_argument("--live", action="store_true", help="make the model calls (billed, networked)")
    ap.add_argument("--key-file", help="env-style file that holds the key (read by reference)")
    ap.add_argument("--key-var", default="GEMINI_API_KEY", help="the variable in --key-file")
    ap.add_argument("--hosted-dir", type=Path, default=DEFAULT_HOSTED,
                    help="folder with lane L17's hosted.py")
    ap.add_argument("--recording", type=Path, default=None,
                    help="the detect.json to read or write (default: host/coproc/recordings/"
                         "detect.json for the repo's frames, else <folder>/detect.json)")
    ap.add_argument("--max-calls", type=int, default=CALL_CAP)
    ap.add_argument("--timeout", type=int, default=60, help="seconds a model call may take")
    ap.add_argument("--spacing-s", type=float, default=SPACING_S,
                    help="seconds between live calls (a retry wait counts towards it)")
    ap.add_argument("--partial-out", type=Path, default=None,
                    help="folder for *_partial.json when frames are unanswered (default: temp dir)")
    a = ap.parse_args(argv)
    if not 1 <= a.max_calls <= CALL_CAP:
        print(f"eval_detect: --max-calls must be 1 to {CALL_CAP}", file=sys.stderr)
        return 2
    if not 0 <= a.spacing_s <= 600:
        print("eval_detect: --spacing-s must be 0 to 600", file=sys.stderr)
        return 2
    doc = load_truth(a.folder)
    recording = a.recording or (DEFAULT_RECORDING if Path(a.folder).resolve() == DEFAULT_DIR
                                else Path(a.folder) / "detect.json")
    if not doc.get("synthetic"):
        print("eval_detect: truth.json does not say the frames are synthetic; not sending them",
              file=sys.stderr)
        return 2
    run_info, mods, failed = {"mode": "replay"}, None, {}
    try:
        jpegs = read_frames(a.folder, doc)
        if a.live:
            if not a.key_file:
                print("eval_detect: --live needs --key-file", file=sys.stderr)
                return 2
            dets, lat, failed, run_info, mods = live(a, doc, jpegs)
            run_info["mode"] = "live"
            if failed:
                run_info["failed"] = failed
        else:
            rec = load_recording(recording)
            dets = {f["file"]: rec[f["sha256"]] for f in doc["frames"] if f["sha256"] in rec}
            lat = {}
            old = a.folder / "results.json"
            if old.is_file():                       # keep what the live run measured
                prev = json.loads(old.read_text())
                lat = {r["file"]: r["latency_s"] for r in prev.get("frames", [])
                       if r.get("latency_s") is not None}
                was = prev.get("run") or {}
                made = was if was.get("mode") == "live" else was.get("recorded")
                if made:
                    run_info["recorded"] = made
    except (OSError, ValueError) as e:
        print(f"eval_detect: {e}", file=sys.stderr)
        return 2
    res = score_all(doc, dets, lat)
    for r in res["frames"]:
        r["latency_s"] = round(lat[r["file"]], 3) if r["file"] in lat else None
    res.update({"created": datetime.date.today().isoformat(), "commit": commit(),
                "run": run_info, "truth": str(Path(a.folder).name) + "/truth.json"})
    text = json.dumps(res, indent=1) + "\n"
    if res["unanswered"]:                           # never replace a whole recording with a part
        out = Path(a.partial_out) if a.partial_out else Path(tempfile.gettempdir())
        out.mkdir(parents=True, exist_ok=True)
        (out / "results_partial.json").write_text(text, encoding="utf-8")
        if mods:
            (out / "detect_partial.json").write_text(recording_text(
                mods["detect"], doc, dets, run_info["model"], "host/camera/eval_detect.py --live")[0],
                encoding="utf-8")
        why = ", ".join(sorted(set(failed.values()))) or "no recording for them"
        hints = [e["retry_after"] for e in run_info.get("call_log", []) if "retry_after" in e]
        if hints:
            why += f"; retry-after {hints[-1]}"
        print(f"eval_detect: {len(res['unanswered'])} of {len(doc['frames'])} frames unanswered "
              f"({why}); detect.json and results.json left alone, partial output in {out}",
              file=sys.stderr)
        return 3
    if mods:
        recording.parent.mkdir(parents=True, exist_ok=True)
        n = write_recording(mods, recording, jpegs, doc, dets, run_info["model"],
                            "host/camera/eval_detect.py --live")
        print(f"recorded {n} entries")
    (a.folder / "results.json").write_text(text, encoding="utf-8")
    show(res)
    return 0


def show(res):
    def pct(v):
        return "n/a" if v is None else f"{100 * v:.1f}%"

    def line(name, agg):
        print(f"{name:9s} frames {agg['frames']:2d}  objects {agg['truth_objects']:3d}  "
              f"recall {pct(agg['recall'])}  precision {pct(agg['precision'])}  "
              f"label accuracy {pct(agg['label_accuracy'])}")
        for key, text, unit in (("centre_error_px", "centre error", "px"),
                                ("plane_error_mm", "plane error", "mm")):
            st = agg[key]
            if st:
                print(f"{'':9s} {text}: median {st['median']:.1f} {unit}, p90 {st['p90']:.1f}, "
                      f"max {st['max']:.1f} over {st['n']}")
        lat = agg["latency_s"]
        if lat:
            print(f"{'':9s} latency: median {lat['median']:.1f} s, max {lat['max']:.1f} s "
                  f"over {lat['n']} calls")

    print(f"({LABEL})")
    line("all", res["all"])
    for g, agg in sorted(res["by_group"].items()):
        line(g, agg)
    print("per class     truth hits miss wrong | labels the hits got | median centre, plane error")
    for cls, r in res.get("by_class", {}).items():
        labels = " ".join(f"{k}:{v}" for k, v in sorted(r["labels"].items())) or "-"
        px, mm = r["centre_error_px"], r["plane_error_mm"]
        err = f"{px['median']:.1f} px" if px else "n/a"
        err += f", {mm['median']:.1f} mm" if mm else ""
        print(f"  {cls:12s}{r['truth']:5d}{r['hits']:5d}{r['misses']:5d}{r['wrong_label']:6d} | "
              f"{labels} | {err}")
    if res["unanswered"]:
        print(f"unanswered frames: {len(res['unanswered'])}")


if __name__ == "__main__":
    sys.exit(main())
