#!/bin/sh
# tools/offline_world.sh — a stand-in world tree for interface testing only.
# It is NOT WorldFS. Results from it must be labelled "stand-in tree".
# Source it (. tools/offline_world.sh) to get wmv; running it rebuilds the tree.
# A private mktemp directory, not a fixed /tmp path another user could pre-create (SEC-28).
# The path is in $W after sourcing and in the last line printed.
W=$(mktemp -d) && [ -d "$W" ] || { echo "offline_world: mktemp -d failed" >&2; return 1 2>/dev/null || exit 1; }
mkdir -p "$W/shelf" "$W/bench" "$W/orders/1042" "$W/orders/1043" "$W/.wfs"
for p in gear bearing vial solvent; do mkdir "$W/shelf/$p"; done
mkdir "$W/bench/motor"
: > "$W/.wfs/why"

# wmv: behaves like mv on the real system — waits, then moves or refuses.
wmv() {
    obj=$(basename "$1")
    case "$obj" in
        motor)   echo "mv: cannot move '$1': File too large" >&2
                 echo "motor is about 3.1 kg (estimated, treated as 4.7 kg). The arm's limit is 3.0 kg." > "$W/.wfs/why"; return 1 ;;
        solvent) echo "mv: cannot move '$1': Permission denied" >&2
                 echo "solvent belongs to stock:supervisor with mode 0770. You are $(id -un) (groups: stock)." > "$W/.wfs/why"; return 1 ;;
    esac
    sleep 8 && mv "$1" "$2" && : > "$W/.wfs/why"
}

echo "stand-in tree (not WorldFS) built at $W"
