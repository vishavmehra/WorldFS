#!/bin/sh
# tools/fetch_models.sh — `make models`. Sparse-clones only MuJoCo Menagerie's franka_emika_panda
# into host/plant/models/menagerie (docs/assets.md 4.1). Does nothing when it is already there.
# Downloads nothing else. WFS_MODELS_DIR overrides the destination (used for testing).
DEST="${WFS_MODELS_DIR:-host/plant/models/menagerie}"
URL="https://github.com/google-deepmind/mujoco_menagerie.git"

if [ -f "$DEST/franka_emika_panda/panda.xml" ]; then
    echo "models: already present at $DEST ($(du -sh "$DEST/franka_emika_panda" | cut -f1))"
    exit 0
fi

if [ -e "$DEST" ]; then
    echo "models: $DEST exists but franka_emika_panda/panda.xml is missing; remove it and rerun"
    exit 1
fi

command -v git >/dev/null 2>&1 || { echo "models: git is required"; exit 1; }
mkdir -p "$(dirname "$DEST")"
git clone --filter=blob:none --sparse --depth 1 "$URL" "$DEST" || exit 1
git -C "$DEST" sparse-checkout set franka_emika_panda || exit 1
echo "models: fetched franka_emika_panda into $DEST ($(du -sh "$DEST/franka_emika_panda" | cut -f1))"
