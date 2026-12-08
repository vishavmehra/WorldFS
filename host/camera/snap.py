"""Save N frames from any source to host/camera/recordings/<timestamp>/ (git-ignored).

  python host/camera/snap.py --source ffmpeg --device "<name>" --count 1
  python host/camera/snap.py --list-devices

The frames show whatever the camera sees, so they stay on this machine: the folder is in
host/camera/.gitignore. The first frames of a webcam are often dark while it settles its
exposure, so the ffmpeg source discards 5 by default (--skip).
"""
import argparse
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sources  # noqa: E402

RECORDINGS = HERE / "recordings"
MAX_COUNT = 10000


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sources.add_source_args(ap)
    ap.add_argument("--count", type=int, default=1, help=f"frames to save, 1..{MAX_COUNT}")
    ap.add_argument("--skip", type=int, default=None,
                    help="frames to discard first (default: 5 for ffmpeg, else 0)")
    a = ap.parse_args(argv)
    if not 1 <= a.count <= MAX_COUNT:
        ap.error(f"--count must be 1..{MAX_COUNT}")
    try:
        if a.list_devices:
            return sources.print_devices(a.ffmpeg)
        src = sources.open_source(a)
    except sources.SourceError as e:
        print(f"snap: {e}", file=sys.stderr)
        return 2
    skip = a.skip if a.skip is not None else (5 if a.source == "ffmpeg" else 0)
    out = RECORDINGS / time.strftime("%Y%m%d-%H%M%S")
    saved = 0
    try:
        out.mkdir(parents=True)
        for i, (jpeg, _) in enumerate(src.frames()):
            if i < skip:
                continue
            saved += 1
            (out / f"frame_{saved:04d}.jpg").write_bytes(jpeg)
            if saved == a.count:
                break
    except (OSError, sources.SourceError) as e:
        print(f"snap: {e}", file=sys.stderr)
        return 2
    finally:
        src.close()
    print(f"saved {saved} frame(s) to {out}")
    print("these show what the camera saw: keep them off the network and out of git")
    return 0


if __name__ == "__main__":
    sys.exit(main())
