#!/bin/sh
# tools/check_models.sh -- is the arm model present? Read-only. Fresh worktrees need `make models`.
# Looks where host/plant/scene.py looks: $WFS_ARM_MODEL_DIR/panda.xml, else the in-repo default.
cd "$(dirname "$0")/.." || exit 2
dir="${WFS_ARM_MODEL_DIR:-host/plant/models/menagerie/franka_emika_panda}"
if [ -f "$dir/panda.xml" ]; then
    echo "PASS arm model present: $dir/panda.xml"
    exit 0
fi
echo "FAIL arm model missing: $dir/panda.xml"
echo "run make models first (or set WFS_ARM_MODEL_DIR to the folder that holds panda.xml)"
exit 1
