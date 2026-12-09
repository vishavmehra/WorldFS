"""The V4L2 mode of the ffmpeg frame source (a webcam on a Linux host, P1-13 hardware day).

No camera is opened and no ffmpeg runs: the command line is checked, and a stand-in script plays
the part of ffmpeg and writes recorded stills (synthetic noise images) as a pipe, the same way
tests/py/test_camera_sources.py does for DirectShow.
"""
import argparse
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host" / "camera"))
import sources  # noqa: E402
from test_camera_sources import IMGS  # noqa: E402


@pytest.fixture()
def exe(tmp_path, monkeypatch):
    p = tmp_path / "ffmpeg"
    p.write_bytes(b"")
    monkeypatch.setenv("WFS_FFMPEG", str(p))
    return p


def test_v4l2_command_line(exe):
    cmd = sources.FfmpegSource("/dev/video0", fps=5, api="v4l2").cmd
    assert cmd[0] == str(exe)
    assert cmd[cmd.index("-f") + 1] == "v4l2"
    assert cmd[cmd.index("-i") + 1] == "/dev/video0"
    assert cmd[cmd.index("-vf") + 1] == "scale=640:480,fps=5"
    assert cmd[-5:] == ["-f", "mjpeg", "-q:v", "5", "-"]
    assert "dshow" not in cmd


def test_dshow_stays_the_default_for_the_constructor(exe):
    assert "dshow" in sources.FfmpegSource("Integrated Camera").cmd


@pytest.mark.parametrize("dev", ["video=Cam", "/dev/sda", "/dev/video0;rm", "/dev/video", "-f",
                                 "/dev/video0 -i /etc/passwd", "../dev/video0", ""])
def test_v4l2_refuses_anything_that_is_not_a_video_node(exe, dev):
    with pytest.raises(sources.SourceError):
        sources.FfmpegSource(dev, api="v4l2")


def test_unknown_api_is_refused(exe):
    with pytest.raises(sources.SourceError, match="--api"):
        sources.FfmpegSource("/dev/video0", api="rtsp")


def test_open_source_takes_the_api_and_defaults_by_platform(exe, monkeypatch):
    ap = argparse.ArgumentParser()
    sources.add_source_args(ap)
    a = ap.parse_args(["--source", "ffmpeg", "--device", "/dev/video2", "--api", "v4l2"])
    assert sources.open_source(a).cmd[sources.open_source(a).cmd.index("-i") + 1] == "/dev/video2"
    monkeypatch.setattr(sys, "platform", "linux")
    assert sources.default_api() == "v4l2"
    monkeypatch.setattr(sys, "platform", "win32")
    assert sources.default_api() == "dshow"
    a = ap.parse_args(["--source", "ffmpeg", "--device", "Integrated Camera"])
    assert "dshow" in sources.open_source(a).cmd        # no --api: the platform decides


def test_list_devices_for_v4l2_reads_the_dev_nodes_and_needs_no_ffmpeg(monkeypatch):
    monkeypatch.setattr(sources.glob, "glob", lambda pat: ["/dev/video2", "/dev/video0"]
                        if pat == "/dev/video[0-9]*" else [])
    monkeypatch.delenv("WFS_FFMPEG", raising=False)
    monkeypatch.setattr(sources.shutil, "which", lambda name: None)
    assert sources.list_devices(api="v4l2") == ["/dev/video0", "/dev/video2"]


def test_a_v4l2_pipe_of_recorded_stills_comes_out_as_the_same_frames(tmp_path, exe):
    data = tmp_path / "clip.bin"
    data.write_bytes(b"".join(IMGS[:4]))
    script = tmp_path / "ffmpeg_stand_in.py"
    script.write_text("import sys, time\n"
                      f"d = open({str(data)!r}, 'rb').read()\n"
                      "for i in range(0, len(d), 131):\n"
                      "    sys.stdout.buffer.write(d[i:i + 131]); sys.stdout.buffer.flush()\n"
                      "    time.sleep(0.001)\n"
                      "sys.stderr.write('/dev/video0: No such file or directory')\n")
    src = sources.FfmpegSource("/dev/video0", api="v4l2")
    src.cmd = [sys.executable, str(script)]
    got = []
    with pytest.raises(sources.SourceError, match="No such file"):
        for jpeg, _t_ns in src.frames():
            got.append(jpeg)
    src.close()
    assert got == IMGS[:4]
