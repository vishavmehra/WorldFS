"""Test setup: make host/plant importable and find the arm model.

The arm model is third-party and not in git (assets.md 4.1). A lane worktree does not have it, so
when it is missing here, point WFS_ARM_MODEL_DIR at the one in the main checkout (read only).
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ARM_DIR = Path("host/plant/models/menagerie/franka_emika_panda")

sys.path.insert(0, str(ROOT / "host" / "plant"))


def _main_checkout():
    try:
        out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                             cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None
    return Path(out).parent


if not os.environ.get("WFS_ARM_MODEL_DIR") and not (ROOT / ARM_DIR / "panda.xml").is_file():
    main = _main_checkout()
    if main and (main / ARM_DIR / "panda.xml").is_file():
        os.environ["WFS_ARM_MODEL_DIR"] = str(main / ARM_DIR)
