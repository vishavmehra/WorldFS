"""Camera timing tests: they time the host's own scheduling, so they fail on a busy host.

test_folder_order_and_rate paces 8 frame intervals at 20 fps and asserts the span stays under
1.0 s. With every logical CPU taken (16 busy processes on 16 CPUs, started by the measuring
script) a thread that sleeps 50 ms wakes 200 to 380 ms late in about one call in ten; the pacer
does not make that time up, so 5 of 10 runs of this test were red (10 of 10 green on an idle
host). A bare loop of eight time.sleep(0.05) with no camera code goes red the same way. The source
is not at fault, and no assertion, window or threshold changed: the test moved out of
test_camera_sources.py as it was, so that `make py-test-realtime` can run it alone with nothing
else running, to tell a red result from a busy host. The default `make py-test` still runs this
file, so no check was removed from it.
"""
import io
import itertools
import sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import sources  # noqa: E402


def noise_jpeg(seed, w=32, h=24):
    arr = np.random.default_rng(seed).integers(0, 256, (h, w, 3), dtype=np.uint8)
    buf = io.BytesIO()
    Image.fromarray(arr).save(buf, "JPEG", quality=90)
    return buf.getvalue()


IMGS = [noise_jpeg(s) for s in range(5)]


def test_folder_order_and_rate(tmp_path):
    names = ["b.jpg", "a.jpeg", "c.JPG", "d.jpg"]
    for i, n in enumerate(names):
        (tmp_path / n).write_bytes(IMGS[i])
    (tmp_path / "notes.txt").write_text("ignored")
    expect = [IMGS[1], IMGS[0], IMGS[2], IMGS[3]]                  # sorted: a, b, c, d
    src = sources.FolderSource(tmp_path, fps=20)
    got = list(itertools.islice(src.frames(), 9))                  # two and a bit loops
    assert [g[0] for g in got] == (expect * 3)[:9]
    span_s = (got[-1][1] - got[0][1]) / 1e9
    # never faster than the rate; the upper bound is loose because the machine may be busy
    assert 0.8 * 0.4 < span_s < 2.5 * 0.4, f"8 intervals at 20 fps took {span_s:.3f} s"
    assert all(b[1] >= a[1] for a, b in zip(got, got[1:]))
    src.close()
