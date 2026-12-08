#!/usr/bin/env python3
# tools/check_env.py — `make check-env`. Sketch from docs/env.template.md 11b.
# Port defaults are the values in docs/env.template.md section 2 (and .env.example).
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from host.common.env import load_env, get

load_env(os.path.join(ROOT, ".env"))
mode = get("WFS_COPROC_MODE", "replay", choices=("replay", "local", "hosted"))
DEFAULT_PORTS = {"WFS_PLANT_CMD_PORT": 47001, "WFS_PLANT_STATE_PORT": 47002,
                 "WFS_CAMERA_PORT": 47003, "WFS_COPROC_PORT": 47004, "WFS_DASH_PORT": 47080}
ports = {n: get(n, d, cast=int) for n, d in DEFAULT_PORTS.items()}
for n, p in ports.items():
    if not (1024 <= p <= 65535):
        raise SystemExit(f"{n} must be 1024 to 65535")
if len(set(ports.values())) != len(ports):
    raise SystemExit("ports must all differ")
if mode == "hosted":
    url = get("WFS_VLM_BASE_URL", "")
    if not get("WFS_VLM_API_KEY"):
        raise SystemExit("hosted mode needs WFS_VLM_API_KEY; or set WFS_COPROC_MODE=replay")
    if not url.startswith("https://"):
        raise SystemExit("refusing to send a key over a non-HTTPS URL")
print("environment ok:", mode)
