# host/common/env.py — loads .env and reads typed settings. Standard library only.
# Sketch from docs/env.template.md 11b. Used by tools/check_env.py; never by the QNX side.
import os, pathlib

SECRET_SUFFIXES = ("_KEY", "_TOKEN", "_SECRET")

def load_env(path=".env"):
    p = pathlib.Path(path)
    if p.exists():
        for raw in p.read_text(encoding="utf-8").splitlines():
            line = raw.split("#", 1)[0].strip()
            if not line or "=" not in line:
                continue
            k, v = line.split("=", 1)
            os.environ.setdefault(k.strip(), v.strip())   # real env wins

def get(name, default=None, choices=None, cast=str):
    v = os.environ.get(name, default)
    if v is None or v == "":
        return default
    v = cast(v)
    if choices and v not in choices:
        raise SystemExit(f"{name} must be one of: {', '.join(choices)}")
    return v

def describe(name):
    """For logs: never the value of a secret."""
    v = os.environ.get(name, "")
    if name.endswith(SECRET_SUFFIXES):
        return f"{name}=<set>" if v else f"{name}=<empty>"
    return f"{name}={v}"
