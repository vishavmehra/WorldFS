# What changed? (feature H7) Take a snapshot, work, take another, compare. tar and diff -r only.
#   snapshot_compare.sh snap DIR          copy every object's properties into the new folder DIR
#   snapshot_compare.sh diff DIR1 DIR2    list what differs; the status is diff's: 0 same, 1 changed
ROOT=${WFS_ROOT:-/world}
case $1 in
    snap)
        if [ -z "$2" ] || ! mkdir "$2"; then
            echo "usage: snapshot_compare.sh snap NEWDIR" >&2
            exit 3
        fi
        # The * leaves out .wfs, whose events file never ends. tar copies the property text; it cannot
        # put it back, because a restore into the workspace is refused, correctly.
        (cd "$ROOT" && tar cf - *) | (cd "$2" && tar xf -)
        # These two change with every camera frame, so they would show up as a change every time.
        find "$2" \( -name .seen -o -name .conf \) -exec rm -f {} \;
        ;;
    diff)
        if [ $# -ne 3 ]; then
            echo "usage: snapshot_compare.sh diff DIR1 DIR2" >&2
            exit 3
        fi
        diff -r "$2" "$3"
        ;;
    *)
        echo "usage: snapshot_compare.sh snap NEWDIR | diff DIR1 DIR2" >&2
        exit 3
        ;;
esac
