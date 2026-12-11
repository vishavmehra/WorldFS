#!/bin/sh
# ports/mujoco-qnx/make_bundle.sh <out.tar> -- pack the WorldFS arm scene and everything it loads, so
# mjtest can run it on a machine that has none of the repository (the QNX guest).
#
# The scene file pulls in the arm model and the object meshes by relative path, so the tar keeps
# the repository layout. The scene is stored under the plain name data/scene.xml (same bytes, same
# folder, so its relative paths still resolve):
#   data/scene.xml
#   host/plant/assets/                       (object meshes and textures, in git)
#   host/plant/models/menagerie/<arm model>  (not in git; `make models` fetches it)
#
# WFS_MODELS_DIR overrides where the arm model comes from (default host/plant/models/menagerie).
# POSIX sh; reads the repository, writes only <out.tar>.
set -eu
out=${1:?usage: make_bundle.sh <out.tar>}
root=$(cd "$(dirname "$0")/../.." && pwd)
models=${WFS_MODELS_DIR:-$root/host/plant/models/menagerie}
panda=$models/franka_emika_panda

[ -f "$root/data/warehouse_scene.xml" ] || { echo "make_bundle: no scene file under $root/data" >&2; exit 1; }
[ -f "$panda/panda.xml" ] || { echo "make_bundle: no $panda/panda.xml; run 'make models' or set WFS_MODELS_DIR" >&2; exit 1; }

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/data" "$stage/host/plant/models/menagerie/franka_emika_panda"
cp "$root/data/warehouse_scene.xml" "$stage/data/scene.xml"
cp -r "$root/host/plant/assets" "$stage/host/plant/"
rm -f "$stage/host/plant/assets/make_assets.py" "$stage/host/plant/assets/make_textures.py"
cp "$panda/panda.xml" "$stage/host/plant/models/menagerie/franka_emika_panda/"
cp -r "$panda/assets" "$stage/host/plant/models/menagerie/franka_emika_panda/"
# The arm model has its own licence file; ship it with the bundle.
[ -f "$panda/LICENSE" ] && cp "$panda/LICENSE" "$stage/host/plant/models/menagerie/franka_emika_panda/"
tar -C "$stage" -cf "$out" .
echo "make_bundle: wrote $out ($(wc -c < "$out") bytes)"
