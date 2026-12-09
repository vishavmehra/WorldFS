"""Numbers from qnx/common/config.h, read at import time.

CLAUDE.md 4.2: every tunable number lives in config.h. The host side reads the same file instead
of retyping values, so the plant and the QNX processes cannot drift apart.
Plain numeric `#define WFS_*` lines are read by get(); the `static const double WFS_*[] = {...};`
arrays by get_array(). Expressions are ignored.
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
_ARRAY = r"static\s+const\s+double\s+%s\s*\[[^\]]*\]\s*=\s*\{([^}]*)\}"


def get(name):
    try:
        return CONFIG[name]
    except KeyError:
        raise KeyError(f"{name} is not a numeric #define in {CONFIG_H}") from None


def get_array(name, path=CONFIG_H):
    """The numbers of `static const double <name>[...] = { ... };` in config.h, as a tuple."""
    m = re.search(_ARRAY % re.escape(name), Path(path).read_text())
    if m is None:
        raise KeyError(f"{name} is not a static const double array in {path}")
    return tuple(float(v) for v in m.group(1).split(",") if v.strip())
