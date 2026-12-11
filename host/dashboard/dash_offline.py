"""Offline stream for `bridge.py --offline`. Every number here is invented.

scenario(t) returns what WorldSource.read() would return at second t of a looping 40 s
script, as the same text the real tree serves, so the real parsers run on it. The loop
visits every state the page designs for (ui-design 3.5) so the page can be checked without
QNX, a plant or a camera. The page labels all of it OFFLINE.

Camera frames: with ?cam=1 the offline stream cycles whatever frame_*.jpg files sit in offline/. They
are two renders of the simulated warehouse scene (copied from data/camera/eval: frame_00 overhead,
frame_01 front), simulated, not photographs. Without ?cam=1, or with fewer than two files, there
is no stream and the page draws the board from /world instead. The boxes the page draws on a
frame are the projected object boxes of those two renders (truth.json there), keyed by frame.
"""
import glob
import os

PERIOD = 40.0
FRAME_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "offline")
HOLD_S = 4.0
EMPTY_FROM = 38.0                    # 38 s to the end of the loop: a world with no objects
BASE = 10 * 3600 + 40 * 60          # clock starts at 10:40:00

EVENTS = (                          # (second, text after the time stamp)
    (1.0, "appear bench/apple"),
    (4.0, "state shelf/gear moving"),
    (12.0, "moved shelf/gear -> orders/1042"),
    (15.0, "refused mv bench/motor -> shelf/top EFBIG"),
    (20.0, "stop set by lead"),
    (24.0, "clear by lead"),
    (30.0, "proc wfs-eyes dead"),
    (32.0, "proc wfs-eyes restarting"),
    (34.0, "proc wfs-eyes healthy"),
)
LONG_NAME = "precision-ground-ball-bearing-608zz-set"      # ?long=1: a vision label that will not fit


def clock(sec):
    s = int(BASE + sec) % 86400
    return "%02d:%02d:%02d" % (s // 3600, s // 60 % 60, s % 60)


def frame_files():
    return sorted(glob.glob(os.path.join(FRAME_DIR, "frame_*.jpg")))


def has_stream():
    """True when there are rendered frames to cycle: one file is not a stream."""
    return len(frame_files()) >= 2


FRAME_W, FRAME_H = 640, 480
# Pixel boxes (x0, y0, x1, y1) of the offline tree's objects in each of the two shipped frames, from the renders' own
# projected boxes. "gear" has two: on the shelf, and in a tote (a blue bin in the render).
BOXES = (
    {"apple": (591, 230, 637, 271), "motor": (206, 90, 259, 157), "bearing": (21, 241, 41, 259),
     "solvent": (267, 93, 311, 148), "vial": (340, 115, 356, 136),
     "gear": (389, 33, 426, 71), "gear@tote": (168, 245, 203, 277)},
    {"apple": (91, 186, 123, 216), "motor": (368, 225, 412, 285),
     "solvent": (326, 217, 362, 279), "vial": (290, 244, 302, 271),
     "gear": (226, 280, 258, 312), "gear@tote": (404, 190, 428, 212)},
)


def box_of(name, in_tote, k):
    """[x, y, w, h] as fractions of frame k, or None if that frame does not show the object."""
    b = BOXES[k].get(name + "@tote" if in_tote and name == "gear" else name)
    if not b:
        return None
    return [round(b[0] / FRAME_W, 4), round(b[1] / FRAME_H, 4),
            round((b[2] - b[0]) / FRAME_W, 4), round((b[3] - b[1]) / FRAME_H, 4)]


def frame_age_s(t):
    """How old the picture is: fresh, except while the offline scene is stale (the camera has stopped confirming)."""
    return 2.4 if 25.0 <= t % PERIOD < 29.0 else 0.1


P99_US, P999_US = 44, 52                         # invented, and never above the worst so far


def window_us(k):
    """Invented worst lateness inside poll window k (500 ms): a small repeatable wobble. Always above
    the invented p99, because 500 samples at 1 kHz hold about five that are."""
    return 46 + (k * 7 + k // 4) % 13


def since_start(up):
    """(samples, worst_us, window_us) as the loop would report them `up` seconds after it started.
    The worst is a running maximum, so it never falls, and the sample count grows with every poll."""
    k = int(up * 2)
    worst = max(window_us(i) for i in range(min(k, 64) + 1))      # the wobble repeats: 64 windows hold its peak
    return 500 * (k + 1), worst, window_us(k)


def move_s(t):
    """Seconds the offline move has been running (it starts at the 'state ... moving' event), or None."""
    t %= PERIOD
    return round(t - 4.0, 2) if 4.0 <= t < 12.0 else None


def _tree(t, cam=False):
    if t >= EMPTY_FROM:                  # the empty-world state: connected, nothing seen yet
        return []
    gear_in_tote = 12.0 <= t < 36.0
    rows = [("bench", "place", None), ("bench/apple", "object", "180 g"),
            ("bench/motor", "object", "3.1 kg"), ("inbox", "place", None),
            ("orders", "place", None), ("orders/1042", "place", None)]
    gear = ("orders/1042/gear", "object", "310 g") if gear_in_tote else None
    if gear:
        rows.append(gear)
    rows += [("shelf", "place", None), ("shelf/bearing", "object", "142 g")]
    if not gear_in_tote:
        rows.append(("shelf/gear", "object", "310 g"))
    rows += [("shelf/solvent", "object", "480 g"), ("shelf/vial", "object", "18 g"),
             ("unsorted", "place", None)]
    out = []
    files = len(frame_files())
    k = frame_index(t, files) if cam and files == len(BOXES) else None     # boxes only for the two renders they fit
    for path, kind, mass in rows:
        name = path.rsplit("/", 1)[-1]
        state = "visible" if kind == "object" else None
        if name == "gear" and 4.0 <= t < 12.0:
            state = "moving"
        row = {"path": path, "name": name, "depth": path.count("/"), "kind": kind, "mass": mass, "state": state}
        if k is not None and kind == "object":
            box = box_of(name, path.startswith("orders/"), k)
            if box:
                row["box"] = box
        out.append(row)
    return out


def _last(t):
    if t >= EMPTY_FROM:                  # an empty world has made no moves
        return "none"
    if 15.0 <= t < 36.0:
        return "%s refused   mv bench/motor -> shelf/top   EFBIG" % clock(15.0)
    if 12.0 <= t < 15.0:
        return "%s ok   mv shelf/gear -> orders/1042   8.2 s   by operator" % clock(12.0)
    # the vial is on the shelf in the tree below, so the last move agrees with what the first frame shows
    return "10:39:02 ok   mv unsorted/vial -> shelf   5.4 s   by lead"


def _long(x):
    """The same data with the gear renamed to something far too long, to see how the page copes."""
    if isinstance(x, str):
        return x.replace("gear", LONG_NAME)
    if isinstance(x, list):
        return [_long(v) for v in x]
    if isinstance(x, dict):
        return {k: _long(v) for k, v in x.items()}
    return x


def lost_s(t):
    """Seconds the offline link has been down at second t, or None while it is up."""
    t %= PERIOD
    return t - 36.0 if 36.0 <= t < 38.0 else None


def scenario(t, long=False, up=None, cam=False):
    """Raw source data at second t, or None while the script plays 'disconnected'.
    With long=True one object has a name of 39 characters. `up` is how long the pretend loop has been
    running: it feeds the since-start numbers, so the script itself still repeats every PERIOD while
    the timing keeps counting. Without it the timing repeats with the script (a pure function of t).
    With cam=True the tree rows carry the boxes of the camera frame shown at t."""
    raw = _scenario(t, t % PERIOD if up is None else up, cam)
    return _long(raw) if long and raw else raw


def _scenario(t, up, cam=False):
    t %= PERIOD
    if 36.0 <= t < 38.0:
        return None
    stopped = 20.0 <= t < 24.0
    stale = 25.0 <= t < 29.0
    moving = 4.0 <= t < 12.0
    eyes = "dead" if 30.0 <= t < 32.0 else "restarting" if 32.0 <= t < 34.0 else "healthy"
    tree = _tree(t, cam)
    n_obj = sum(1 for r in tree if r["kind"] == "object")
    arm = ("moving shelf/gear -> orders/1042" if moving else
           "holding position" if stopped else "idle at home")
    samples, worst, window = since_start(up)
    status = (
        "WorldFS 0.1.0   mode: act   stop: %s\n"
        "arm     %-27s loop 1000 Hz  worst late %d us  overruns 0\n"
        "scene   %d objects, %s s old       camera %d fps\n"
        "queue   0 waiting\n"
        "last    %s\n"
        "tree=healthy referee=healthy plan=healthy ctrl=healthy armdrv=healthy\n"
        "safety=healthy scene=healthy eyes=%s ask=absent\n"
    ) % ("STOPPED" if stopped else "clear", arm, worst, n_obj, "2.4" if stale else "0.07",
         0 if stale else 15, _last(t), eyes)
    shown = [] if t >= EMPTY_FROM else [e for e in EVENTS if e[0] <= t][-6:]
    why = ("motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg.\n"
           if t >= 15.0 else "")
    timing = ("period_us 1000\nsamples %d\nmedian_us 18\np99_us %d\np999_us %d\nmax_us %d\n"
              "window_max_us %d\noverruns 0\n" % (samples, P99_US, min(P999_US, worst), worst, window))
    raw = {"status": status, "timing": timing, "why": why, "tree": tree,
           "events": ["%s %s" % (clock(s), txt) for s, txt in shown], "clock": clock(t)}
    if 15.0 <= t < 15.0 + HOLD_S:            # the real source finds this by watching for a change
        raw["banner"] = {"kind": "refused", "text": why.strip(), "age_s": t - 15.0,
                         "hold_s": HOLD_S}
    return raw


def frame_index(t, n):
    """Which of n frames to show at second t: all of them, in order, once per loop."""
    return int(t % PERIOD / PERIOD * n) % n


def frame_bytes(t):
    files = frame_files()
    with open(files[frame_index(t, len(files))], "rb") as f:
        return f.read()
