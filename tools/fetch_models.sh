#!/bin/sh
# tools/fetch_models.sh — `make models`. Sparse-clones only MuJoCo Menagerie's franka_emika_panda
# into host/plant/models/menagerie (docs/assets.md 4.1). Does nothing when it is already there.
# Downloads nothing else. WFS_MODELS_DIR overrides the destination (used for testing).
#
# SEC-27: the clone is pinned to one commit, so a later change upstream cannot swap the arm model
# under us. The pin is recorded in docs/assets.md 4.1. The checkout must end on exactly that SHA or
# this script fails and removes the clone. WFS_MENAGERIE_PIN overrides it; set it to the empty
# string to follow the upstream default branch (the script then warns).
DEST="${WFS_MODELS_DIR:-host/plant/models/menagerie}"
URL="${WFS_MENAGERIE_URL:-https://github.com/google-deepmind/mujoco_menagerie.git}"
PIN="${WFS_MENAGERIE_PIN-526cc497b73413ecd990200b926be9357c6e6b26}"

warn_unpinned() {
    echo "models: WARNING: the model clone is UNPINNED (WFS_MENAGERIE_PIN is empty)." >&2
    echo "models: WARNING: it follows the upstream default branch; pin a checked SHA (SEC-27)." >&2
}

if [ -f "$DEST/franka_emika_panda/panda.xml" ]; then
    echo "models: already present at $DEST ($(du -sh "$DEST/franka_emika_panda" | cut -f1))"
    if [ -n "$PIN" ]; then
        have=$(git -C "$DEST" rev-parse HEAD 2>/dev/null)
        [ "$have" = "$PIN" ] || { echo "models: $DEST is at '$have', not the pin $PIN; remove it and rerun"; exit 1; }
    else warn_unpinned; fi
    exit 0
fi

if [ -e "$DEST" ]; then
    echo "models: $DEST exists but franka_emika_panda/panda.xml is missing; remove it and rerun"
    exit 1
fi

command -v git >/dev/null 2>&1 || { echo "models: git is required"; exit 1; }
mkdir -p "$(dirname "$DEST")"
git clone --filter=blob:none --sparse --no-checkout --depth 1 "$URL" "$DEST" || exit 1
git -C "$DEST" sparse-checkout set franka_emika_panda || exit 1
if [ -n "$PIN" ]; then
    git -C "$DEST" fetch --depth 1 origin "$PIN" || { rm -rf "$DEST"; exit 1; }
    git -C "$DEST" checkout -q --detach "$PIN" || { rm -rf "$DEST"; exit 1; }
else
    git -C "$DEST" checkout -q || exit 1
fi
got=$(git -C "$DEST" rev-parse HEAD)
if [ -n "$PIN" ] && [ "$got" != "$PIN" ]; then
    echo "models: the checkout is at $got, not the pin $PIN; removing it"
    rm -rf "$DEST"
    exit 1
fi
[ -n "$PIN" ] || warn_unpinned
echo "models: fetched franka_emika_panda into $DEST ($(du -sh "$DEST/franka_emika_panda" | cut -f1)), commit $got"
