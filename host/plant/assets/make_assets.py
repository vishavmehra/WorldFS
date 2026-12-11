"""Model the warehouse scene's visual meshes in Blender and write one OBJ per part into this folder.

    python host/plant/assets/make_assets.py [scene.yaml] [--only name ...]

The sizes come from host/plant/scene.py and the scene YAML, so a mesh always matches the
collision shape the plant uses. Blender runs headless: no add-on, no display. The meshes are
procedural and carry no text or brand marks. Set $BLENDER to the executable if it is not in the
default place. Textures are made by make_textures.py. The meshes are visual only: the plant
never collides with them.
"""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))        # host/plant
sys.path.insert(0, str(HERE.parent.parent / "common"))
import cfg  # noqa: E402
import scene  # noqa: E402

BLENDER = os.environ.get("BLENDER", "C:/Program Files/Blender Foundation/Blender 5.2/blender.exe")
MAX_BYTES = 1_000_000   # the repo's per-file limit (the pre-commit hook)


def main(argv):
    only = argv[argv.index("--only") + 1:] if "--only" in argv else []
    args = [a for a in argv[1:argv.index("--only") if "--only" in argv else None]]
    yaml_path = Path(args[0]) if args else cfg.REPO / "tests" / "scenes" / "warehouse.yaml"
    spec = scene.asset_spec(scene.load_yaml(yaml_path))
    with tempfile.TemporaryDirectory() as tmp:
        spec_file = Path(tmp) / "spec.json"
        spec_file.write_text(json.dumps(spec, indent=1))
        cmd = [BLENDER, "--background", "--factory-startup", "--python",
               str(HERE / "blender" / "build.py"), "--", str(spec_file), str(HERE), *only]
        print(" ".join(cmd))
        rc = subprocess.run(cmd).returncode
    if rc:
        return rc
    big = [f for f in HERE.glob("*.obj") if f.stat().st_size > MAX_BYTES]
    for f in big:
        print(f"TOO BIG {f.name}: {f.stat().st_size} bytes", file=sys.stderr)
    return 1 if big else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
