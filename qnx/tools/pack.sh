#!/bin/sh
# pack.sh ORDERS_CSV -- pack every order in the file.
#
# Each line of the file is "order,class", for example "1043,gear". For each line the script takes
# the first free part of that class off the shelves and moves it into the order's tote. The move is
# an ordinary mv: the arm does the work, and WorldFS may refuse.
#
# A refused move prints the reason and the script carries on with the next line.
# Exit status: 0 when every line was packed, 1 when any line was not, 2 for a usage error.
ROOT=${WFS_ROOT:-/world}

if [ $# -ne 1 ] || [ ! -r "$1" ]; then
    echo "usage: pack.sh ORDERS_CSV" >&2
    exit 2
fi

# first_free CLASS: print "<number> <name> <place>" of the first free part of the class on any shelf.
# A part is named <class> or <class>.<n> (gear, gear.2, gear.3). The first is the lowest number,
# with the bare name counting as 0, so gear comes before gear.2 and gear.2 before gear.10.
first_free() {
    [ -n "$1" ] || return
    for place in "$ROOT"/shelf/*; do
        for part in "$place/$1" "$place/$1".*; do
            [ -d "$part" ] || continue
            rest=${part##*/}
            rest=${rest#"$1"}
            case $rest in
                "") num=0 ;;                    # gear
                . | .*[!0-9]*) continue ;;      # gear. or gear.x is some other part
                .*) num=${rest#.} ;;            # gear.2
                *) continue ;;                  # gearbox is some other class
            esac
            echo "$num ${part##*/} ${place##*/}"
        done
    done | LC_ALL=C sort -n | head -n 1
}

failed=0
while IFS=, read -r order class; do
    case $order in "" | order | "#"*) continue ;; esac    # blank line, header, comment

    pick=$(first_free "$class")      # "<number> <name> <place>"
    if [ -z "$pick" ]; then
        echo "$order $class: none left on the shelves"
        failed=1
        continue
    fi
    pick=${pick#* }
    part=${pick% *}
    place=${pick#* }

    if msg=$(mv "$ROOT/shelf/$place/$part" "$ROOT/orders/$order/$part" 2>&1); then
        echo "$order $class: packed shelf/$place/$part"
    else
        echo "$order $class: not packed, $(wfs errno "$msg"): $(wfs why)"
        failed=1
    fi
done < "$1"

exit $failed
