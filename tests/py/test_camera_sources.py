"""Frame sources: the JPEG splitter, folder replay, url source on loopback, ffmpeg lookup and
device parsing. Synthetic images only; no real camera, no outside network."""
import io
import itertools
import random
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import sources  # noqa: E402


def noise_jpeg(seed, w=32, h=24):
    """Noise compresses badly and is full of 0xFF bytes, which is what the splitter must survive."""
    arr = np.random.default_rng(seed).integers(0, 256, (h, w, 3), dtype=np.uint8)
    buf = io.BytesIO()
    Image.fromarray(arr).save(buf, "JPEG", quality=90)
    return buf.getvalue()


def garbage(rng, n):
    # no 0xD8, so random bytes cannot spell a start-of-image by accident
    return bytes(b if b != 0xD8 else 0x00 for b in rng.randbytes(n))


def chop(data, rng, biggest=300):
    i = 0
    while i < len(data):
        n = rng.randint(1, biggest)
        yield data[i:i + n]
        i += n


IMGS = [noise_jpeg(s) for s in range(5)]


def split_all(parts, **kw):
    sp = sources.JpegSplitter(**kw)
    out = []
    for part in parts:
        out += sp.feed(part)
    return out


def test_the_test_images_are_real_jpegs():
    for j in IMGS:
        assert Image.open(io.BytesIO(j)).size == (32, 24)
        assert sources.jpeg_size(j) == (32, 24)
    assert sources.jpeg_size(noise_jpeg(1, 640, 480)) == (640, 480)


def test_splitter_random_chunking_with_garbage_between():
    rng = random.Random(1234)
    stream = garbage(rng, 40)
    for j in IMGS:
        stream += j + garbage(rng, rng.randint(0, 60))
    for trial in range(60):
        got = split_all(chop(stream, random.Random(trial), biggest=rng.choice([1, 3, 17, 300])))
        assert got == IMGS, f"trial {trial}"


def test_splitter_byte_by_byte_and_one_big_chunk():
    stream = b"".join(IMGS)
    assert split_all([bytes([b]) for b in stream]) == IMGS
    assert split_all([stream]) == IMGS


def test_splitter_markers_straddling_chunks():
    stream = b"junk\xff" + IMGS[0] + b"\xff" + IMGS[1]
    for cut in range(1, len(stream)):
        assert split_all([stream[:cut], stream[cut:]]) == IMGS[:2], f"cut at {cut}"


def test_splitter_resyncs_after_a_truncated_image_and_hard_garbage():
    j = IMGS[2]
    cut = j.index(b"\xff\xda") + 30                   # inside the scan data
    stream = (b"\xff\xd8\x00\x00" + b"\xff\xff\xff"       # a SOI with no marker, fill bytes
              + j[:cut] + IMGS[3]                         # a truncated image, then a good one
              + b"\xff\xd8" + b"\x12" * 20                # a lone SOI, no marker
              + bytes([0xFF]) * 5 + IMGS[4])              # fill bytes, then a good one
    for trial in range(30):
        got = split_all(chop(stream, random.Random(trial), 50))
        assert got == [IMGS[3], IMGS[4]], f"trial {trial}"


def test_splitter_does_not_end_at_an_eoi_inside_a_thumbnail():
    inner = noise_jpeg(9, 8, 8)
    app1 = b"Exif\x00\x00" + inner
    j = IMGS[0]
    nested = j[:2] + b"\xff\xe1" + (len(app1) + 2).to_bytes(2, "big") + app1 + j[2:]
    assert split_all([IMGS[1], nested, IMGS[2]]) == [IMGS[1], nested, IMGS[2]]
    assert Image.open(io.BytesIO(nested)).size == (32, 24)


def test_splitter_drops_an_endless_bogus_segment_and_keeps_the_next_image():
    bogus = b"\xff\xd8\xff\xe0\xff\xf0" + b"\x00" * 3000          # claims a 65 KB segment
    got = split_all([bogus, IMGS[0], IMGS[1]], max_frame=2000)
    assert got == [IMGS[0], IMGS[1]]


def test_splitter_buffer_stays_small_on_pure_garbage():
    sp = sources.JpegSplitter()
    for _ in range(200):
        sp.feed(bytes(10000))
    assert len(sp._buf) <= 2


def test_jpeg_size_rejects_non_jpeg():
    with pytest.raises(ValueError):
        sources.jpeg_size(b"not a jpeg at all")


# ---- folder -------------------------------------------------------------------------------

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


def test_folder_skips_files_that_are_not_whole_jpegs(tmp_path):
    (tmp_path / "a.jpg").write_bytes(IMGS[0])
    (tmp_path / "b.jpg").write_bytes(IMGS[1][:60])                 # truncated
    (tmp_path / "c.jpg").write_bytes(IMGS[2])
    got = list(itertools.islice(sources.FolderSource(tmp_path, fps=100).frames(), 4))
    assert [g[0] for g in got] == [IMGS[0], IMGS[2], IMGS[0], IMGS[2]]


def test_folder_errors(tmp_path):
    with pytest.raises(sources.SourceError, match="no .jpg"):
        sources.FolderSource(tmp_path)
    (tmp_path / "a.jpg").write_bytes(IMGS[0])
    with pytest.raises(sources.SourceError, match="fps"):
        sources.FolderSource(tmp_path, fps=0)
    (tmp_path / "a.jpg").write_bytes(b"junk")
    with pytest.raises(sources.SourceError, match="no readable"):
        next(sources.FolderSource(tmp_path).frames())


# ---- ffmpeg lookup and device list --------------------------------------------------------

NEW_FORMAT = r'''[dshow @ 000001] "Integrated Camera" (video)
[dshow @ 000001]   Alternative name "@device_pnp_\\?\usb#vid_0c45&pid_6a10#6&1a2b3c&0&2#{65e8773d}\global"
[dshow @ 000001] "Microphone Array (Realtek)" (audio)
[dshow @ 000001]   Alternative name "@device_cm_{33D9A762}\wave_{1B2C}"
[dshow @ 000001] "OBS Virtual Camera" (none)
[dshow @ 000001] "USB Webcam" (video)
dummy: Immediate exit requested
'''
OLD_FORMAT = r'''[dshow @ 0000] DirectShow video devices (some may be both video and audio devices)
[dshow @ 0000]  "USB Camera"
[dshow @ 0000]     Alternative name "@device_pnp_\\?\usb#vid_1"
[dshow @ 0000] DirectShow audio devices
[dshow @ 0000]  "Line In (Realtek)"
'''


def test_parse_device_list_both_formats():
    assert sources.parse_device_list(NEW_FORMAT) == ["Integrated Camera", "USB Webcam"]
    assert sources.parse_device_list(OLD_FORMAT) == ["USB Camera"]
    assert sources.parse_device_list("nothing here") == []


def test_find_ffmpeg_env_beats_path_and_missing_is_an_error(tmp_path, monkeypatch):
    fake = tmp_path / "ffmpeg.exe"
    fake.write_bytes(b"")
    monkeypatch.setenv("WFS_FFMPEG", str(fake))
    assert sources.find_ffmpeg() == str(fake)
    monkeypatch.setenv("WFS_FFMPEG", str(tmp_path / "nope.exe"))
    with pytest.raises(sources.SourceError, match="WFS_FFMPEG"):
        sources.find_ffmpeg()


def test_find_ffmpeg_falls_back_to_the_winget_folder(tmp_path, monkeypatch):
    monkeypatch.delenv("WFS_FFMPEG", raising=False)
    monkeypatch.setattr(sources.shutil, "which", lambda _: None)
    exe = (tmp_path / "Microsoft" / "WinGet" / "Packages" / "Gyan.FFmpeg_x" / "ffmpeg-9" / "bin"
           / "ffmpeg.exe")
    exe.parent.mkdir(parents=True)
    exe.write_bytes(b"")
    monkeypatch.setenv("LOCALAPPDATA", str(tmp_path))
    assert Path(sources.find_ffmpeg()) == exe
    monkeypatch.setenv("LOCALAPPDATA", str(tmp_path / "empty"))
    with pytest.raises(sources.SourceError, match="not found"):
        sources.find_ffmpeg()


def test_ffmpeg_command_line(tmp_path, monkeypatch):
    fake = tmp_path / "ffmpeg.exe"
    fake.write_bytes(b"")
    monkeypatch.setenv("WFS_FFMPEG", str(fake))
    cmd = sources.FfmpegSource("Integrated Camera", fps=5).cmd
    assert cmd[0] == str(fake)
    assert cmd[cmd.index("-i") + 1] == "video=Integrated Camera"
    assert cmd[cmd.index("-vf") + 1] == "scale=640:480,fps=5"
    assert cmd[-5:] == ["-f", "mjpeg", "-q:v", "5", "-"]
    with pytest.raises(sources.SourceError, match="--device"):
        sources.FfmpegSource("")
    with pytest.raises(sources.SourceError, match="--size"):
        sources.FfmpegSource("x", size="640;rm")


def test_ffmpeg_source_reads_a_pipe_in_ragged_chunks(tmp_path, monkeypatch):
    """A stand-in for ffmpeg: a Python script that writes the images in ragged pieces."""
    data = tmp_path / "stream.bin"
    data.write_bytes(b"".join(IMGS[:3]))
    script = tmp_path / "fake_ffmpeg.py"
    script.write_text("import sys, time\n"
                      f"d = open({str(data)!r}, 'rb').read()\n"
                      "for i in range(0, len(d), 97):\n"
                      "    sys.stdout.buffer.write(d[i:i + 97]); sys.stdout.buffer.flush()\n"
                      "    time.sleep(0.001)\n"
                      "sys.stderr.write('Could not find video device')\n")
    monkeypatch.setenv("WFS_FFMPEG", sys.executable)
    src = sources.FfmpegSource("Cam")
    src.cmd = [sys.executable, str(script)]
    got = []
    with pytest.raises(sources.SourceError, match="Could not find video device"):
        for jpeg, t_ns in src.frames():
            got.append(jpeg)
    src.close()
    assert got == IMGS[:3]


# ---- url ----------------------------------------------------------------------------------

@pytest.mark.parametrize("url", ["http://8.8.8.8/x", "http://1.1.1.1:8080/video",
                                 "ftp://127.0.0.1/x", "file:///c:/x.jpg", "http://0.0.0.0/",
                                 "http://[::ffff:8.8.8.8]/", "http://user:pw@127.0.0.1/x",
                                 "http:///nohost", "not a url", "http://224.0.0.1/"])
def test_url_refuses_non_lan_and_odd_urls(url):
    with pytest.raises(sources.SourceError):
        sources.check_lan_url(url)


@pytest.mark.parametrize("url", ["http://127.0.0.1:8080/video", "http://localhost/x",
                                 "http://192.168.1.20:8080/shot.jpg", "http://10.0.0.5/x",
                                 "http://172.16.4.2/x", "http://169.254.1.1/x", "http://[::1]/x"])
def test_url_accepts_loopback_and_lan(url):
    assert sources.check_lan_url(url) == url


class _Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path == "/still.jpg":
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(IMGS[self.server.hits % 2])))
            self.end_headers()
            self.wfile.write(IMGS[self.server.hits % 2])
            self.server.hits += 1
        elif self.path == "/mjpeg":
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.end_headers()
            try:
                for i in range(40):
                    j = IMGS[i % 3]
                    self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                                     + str(len(j)).encode() + b"\r\n\r\n" + j + b"\r\n")
                    self.wfile.flush()
                    time.sleep(0.002)
            except OSError:
                pass
        elif self.path == "/text":
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(b"<html>hello</html>")
        else:                                  # a redirect off the LAN
            self.send_response(302)
            self.send_header("Location", "http://8.8.8.8/shot.jpg")
            self.end_headers()


@pytest.fixture()
def http_server():
    srv = ThreadingHTTPServer(("127.0.0.1", 0), _Handler)
    srv.hits = 0
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    yield f"http://127.0.0.1:{srv.server_address[1]}"
    srv.shutdown()
    srv.server_close()


def test_url_still_polls_and_gets_whole_images(http_server):
    src = sources.UrlSource(http_server + "/still.jpg", fps=50)
    got = [g[0] for g in itertools.islice(src.frames(), 4)]
    src.close()
    assert got == [IMGS[0], IMGS[1], IMGS[0], IMGS[1]]


def test_url_mjpeg_stream_is_split_and_rate_limited(http_server):
    src = sources.UrlSource(http_server + "/mjpeg", fps=100)
    got = [g[0] for g in itertools.islice(src.frames(), 3)]
    src.close()
    assert all(g in IMGS[:3] for g in got) and len(got) == 3


def test_url_refuses_redirects_and_wrong_content(http_server):
    with pytest.raises(sources.SourceError, match="302|redirect|Found"):
        next(sources.UrlSource(http_server + "/elsewhere", fps=10).frames())
    with pytest.raises(sources.SourceError, match="content type"):
        next(sources.UrlSource(http_server + "/text", fps=10).frames())


def test_open_source_dispatch(tmp_path):
    import argparse
    ap = argparse.ArgumentParser()
    sources.add_source_args(ap)
    (tmp_path / "a.jpg").write_bytes(IMGS[0])
    assert isinstance(sources.open_source(ap.parse_args(["--source", "folder", "--folder",
                                                         str(tmp_path)])), sources.FolderSource)
    for bad in ([], ["--source", "folder"], ["--source", "url"],
                 ["--source", "folder", "--folder", str(tmp_path), "--fps", "0"],
                 ["--source", "folder", "--folder", str(tmp_path), "--fps", "nan"]):
        with pytest.raises(sources.SourceError):
            sources.open_source(ap.parse_args(bad))


# ---- snap ---------------------------------------------------------------------------------

def test_snap_saves_n_frames_in_a_timestamped_folder(tmp_path, monkeypatch, capsys):
    import snap
    src_dir = tmp_path / "in"
    src_dir.mkdir()
    for i in range(3):
        (src_dir / f"{i}.jpg").write_bytes(IMGS[i])
    monkeypatch.setattr(snap, "RECORDINGS", tmp_path / "rec")
    argv = ["--source", "folder", "--folder", str(src_dir), "--fps", "60", "--count", "5"]
    assert snap.main(argv) == 0
    (stamp,) = (tmp_path / "rec").iterdir()
    saved = sorted(stamp.glob("frame_*.jpg"))
    assert [p.name for p in saved] == [f"frame_{i:04d}.jpg" for i in range(1, 6)]
    assert [p.read_bytes() for p in saved] == [IMGS[0], IMGS[1], IMGS[2], IMGS[0], IMGS[1]]
    assert "saved 5 frame(s)" in capsys.readouterr().out


def test_snap_refuses_a_bad_count_and_recordings_are_git_ignored(tmp_path):
    import snap
    with pytest.raises(SystemExit):
        snap.main(["--source", "folder", "--folder", str(tmp_path), "--count", "0"])
    ignore = (Path(snap.__file__).parent / ".gitignore").read_text().split()
    assert "recordings/" in ignore
