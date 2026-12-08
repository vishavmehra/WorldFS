"""Numbers from qnx/common/config.h, read at import time.

CLAUDE.md 4.2: every tunable number lives in config.h. The host side reads the same file instead
of retyping values, so the plant and the QNX processes cannot drift apart.
Only plain numeric `#define WFS_*` lines are read; arrays and expressions are ignored.
"""
import re
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CONFIG_H = REPO / "qnx" / "common" / "config.h"

_DEFINE = re.compile(r"^\s*#define\s+(WFS_\w+)\s+(-?[0-9][0-9.eE+-]*)[uUlL]*\b", re.M)


def load(path=CONFIG_H):
    out = {}
    for name, text in _DEFINE.findall(Path(path).read_text()):
        out[name] = float(text) if any(c in text for c in ".eE") else int(text)
    return out


CONFIG = load()


def get(name):
    try:
        return CONFIG[name]
    except KeyError:
        raise KeyError(f"{name} is not a numeric #define in {CONFIG_H}") from None
