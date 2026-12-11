#!/bin/sh
# fs_namespace.sh -- FS-1 to FS-14 of docs/filesystem-spec.md: mount, node types, names, identity.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 1 14

PLACES="bench shelf/lower shelf/upper orders/1042 orders/1043 orders/1044 inbox bin"
top0=$(kids "$W/" | sort | awk '{ printf "%s ", $0 }')

# FS-1: wfs-tree owns /world as a directory and serves the whole subtree below it.
P stat "$W"; t1=$(fld type)
P readdir "$W/shelf/upper"
if [ "$t1" = d ] && is_ok; then t_pass 1
else t_fail 1 "type of $W is '$t1', readdir of shelf/upper gave: $R"; fi

# FS-2: /world is gone while wfs-tree is not running and comes back when it is.
# NEEDS: WFS_PROC (stop and start wfs-tree). "Not there before every dependency is ready" is a
# boot-order fact: tests/lib/boot.sh has to watch the mount appear after the scene is mapped; this
# script checks only that the mount goes away and comes back.
fresh=0
if need 2 WFS_PROC "stop and start wfs-tree"; then
    proc_do stop wfs-tree
    if wait_gone "$W" "$RESTART_WAIT_S"; then g=1; else g=0; fi
    proc_do start wfs-tree
    if wait_dir "$W/.wfs" "$RESTART_WAIT_S"; then b=1; else b=0; fi
    fresh=1
    if [ "$g" = 1 ] && [ "$b" = 1 ]; then t_pass 2
    else t_fail 2 "after stopping wfs-tree the mount was gone=$g; after starting it again it was back=$b"; fi
fi

# FS-3: a fresh mount starts in observe. MODE0 was read before t_begin set the mode.
if [ "$fresh" = 1 ]; then m3=$(get_mode); elif [ "$MODE0" = observe ]; then m3=observe; else m3=""; fi
if [ "$m3" = observe ]; then t_pass 3
elif [ -n "$m3" ]; then t_fail 3 "mode of a fresh mount is '$m3', not observe"
else t_skip 3 "the mode was '$MODE0' at the start; needs a fresh mount (WFS_PROC restart)"; fi
set_mode act || :

# FS-4: the top-level places come from the scene and are stable across a restart.
top1=$(kids "$W/" | sort | awk '{ printf "%s ", $0 }')
want4="bench bin by-class by-color inbox lost+found orders shelf "
if [ "$top0" != "$want4" ]; then t_fail 4 "top level is '$top0', scene has '$want4'"
elif [ "$fresh" != 1 ]; then t_skip 4 "the top level matches the scene; stability across a restart needs WFS_PROC"
elif [ "$top1" = "$top0" ]; then t_pass 4
else t_fail 4 "top level '$top0' became '$top1' across a restart"; fi

# FS-5: lost+found, by-class, by-color and .wfs always exist.
for n in lost+found by-class by-color .wfs; do
    P stat "$W/$n"; [ "$(fld type)" = d ] || BAD="$BAD $n"
done
if [ -z "$BAD" ]; then t_pass 5; else t_fail 5 "not a directory or missing:$BAD"; fi
BAD=""

# FS-6: every name matches [a-z0-9][a-z0-9.-]{0,47}; a bad name is refused with EINVAL (FS-96).
for p in "" $PLACES; do
    for n in $(kids "$W/$p"); do
        case $n in lost+found|by-class|by-color) continue ;; esac     # reserved top-level names
        m_re '^[a-z0-9][a-z0-9.-]{0,47}$' "$n" || BAD="$BAD $p/$n"
    done
done
if [ -n "$BAD" ]; then BAD=" [names outside the pattern:$BAD]"; fi
long=$(awk 'BEGIN { for (i = 0; i < 49; i++) s = s "a"; print s }')
acc_err EINVAL "upper case" rename "$W/shelf/upper/gear" "$W/shelf/upper/Gear"
acc_err EINVAL "49 characters" rename "$W/shelf/upper/gear" "$W/shelf/upper/$long"
acc_err EINVAL "space" rename "$W/shelf/upper/gear" "$W/shelf/upper/a b"
verdict 6

# FS-7: the default name is the class; the second and later of a class get .2, .3 and so on,
# counted over the whole world (gear.3 to gear.7 are in the tote, warehouse.yaml).
for p in shelf/upper/gear shelf/upper/gear.2 orders/1042/gear.3 orders/1042/gear.4 \
         orders/1042/gear.5 orders/1042/gear.6 orders/1042/gear.7 shelf/upper/bracket; do
    [ -d "$W/$p" ] || BAD="$BAD $p"
done
[ -d "$W/shelf/upper/bracket.2" ] && BAD="$BAD bracket.2-exists"
if [ -z "$BAD" ]; then t_pass 7; else t_fail 7 "expected objects missing or extra:$BAD"; fi
BAD=""

# FS-8 and FS-13 (across a move): a move keeps the name and the inode.
if need_act 8; then
    i0=$(st ino "$W/shelf/upper/bracket")
    mv_wait "$W/shelf/upper/bracket" "$W/orders/1043/bracket"; r=$R
    i1=$(st ino "$W/orders/1043/bracket")
    mv_wait "$W/orders/1043/bracket" "$W/shelf/upper/bracket"
    if ! m_re '^OK ' "$r"; then
        t_fail 8 "the move did not succeed: $r"; mv13="the move did not succeed: $r"
    else
        if [ -n "$i1" ]; then t_pass 8; else t_fail 8 "bracket has another name in orders/1043"; fi
        if [ "$i0" = "$i1" ]; then mv13=""; else mv13="inode $i0 before the move, '$i1' after"; fi
    fi
else
    mv13=skip
fi

# FS-9: a user rename takes precedence over a later model label. The replay coprocessor answers
# again when wfs-eyes and wfs-scene restart; the user's name must survive that.
# NEEDS: WFS_PROC (restart wfs-eyes and wfs-scene).
if need 9 WFS_PROC "restart wfs-eyes and wfs-scene so the model labels again"; then
    acc_ok "relabel" rename "$W/shelf/upper/gear" "$W/shelf/upper/sprocket"
    proc_do restart wfs-eyes; restart_proc wfs-scene
    [ -d "$W/shelf/upper/sprocket" ] || BAD="$BAD [sprocket is gone]"
    [ -d "$W/shelf/upper/gear" ] && BAD="$BAD [the model label gear came back]"
    P rename "$W/shelf/upper/sprocket" "$W/shelf/upper/gear"
    verdict 9
fi

# FS-10: names that start with a dot are reserved; a rename to one is EINVAL.
acc_err EINVAL ".hidden" rename "$W/shelf/upper/gear" "$W/shelf/upper/.hidden"
acc_err EINVAL ".pose" rename "$W/shelf/upper/gear" "$W/shelf/upper/.pose"
verdict 10

# FS-11: an object that has no name yet appears as unknown.N.
unk=""; bad=""
for p in $PLACES lost+found; do
    for n in $(kids "$W/$p"); do
        case $n in unknown*) unk="$unk $p/$n"; m_re '^unknown\.[0-9]+$' "$n" || bad="$bad $p/$n" ;; esac
    done
done
if [ -z "$unk" ]; then t_skip 11 "the warehouse scene has no unnamed object; needs a scene where the label is withheld"
elif [ -z "$bad" ]; then t_pass 11
else t_fail 11 "unnamed objects not called unknown.N:$bad"; fi

# FS-12: every object and place has a permanent 32-bit ID, shown as st_ino.
for p in bench shelf/upper shelf/upper/gear orders/1042 orders/1042/gear.3 bin; do
    i=$(st ino "$W/$p")
    m_re '^[0-9]+$' "$i" && [ "$i" -ge 1 ] && [ "$i" -le 4294967295 ] || BAD="$BAD $p=$i"
done
if [ -z "$BAD" ]; then t_pass 12; else t_fail 12 "no ID in 1..4294967295:$BAD"; fi
BAD=""

# FS-13 (relabel): st_ino does not change when a rename only changes the name.
i0=$(st ino "$W/shelf/upper/gear")
P rename "$W/shelf/upper/gear" "$W/shelf/upper/sprocket"; r=$R
i1=$(st ino "$W/shelf/upper/sprocket")
P rename "$W/shelf/upper/sprocket" "$W/shelf/upper/gear"
if ! m_re '^OK ' "$r" || [ "$i0" != "$i1" ]; then t_fail 13 "relabel gave '$r'; inode $i0 became '$i1'"
elif [ "$mv13" = skip ]; then t_skip 13 "a relabel keeps the inode; the move part needs mode act"
elif [ -n "$mv13" ]; then t_fail 13 "$mv13"
else t_pass 13; fi

# FS-14: IDs are not reused. Reuse needs an object to be lost and another to appear, which the
# shell cannot make happen; this checks the part it can: no two live nodes share an ID.
all="shelf orders $PLACES"
for p in $PLACES; do
    for n in $(kids "$W/$p"); do [ -d "$W/$p/$n" ] && all="$all $p/$n"; done
done
dups=$(for p in $all; do echo "$(st ino "$W/$p") $p"; done | sort | awk '{ n[$1]++; p[$1] = p[$1] " " $2 } END { for (i in n) if (n[i] > 1) print i ":" p[i] }')
if [ -z "$dups" ]; then t_pass 14; else t_fail 14 "two nodes share an ID: $dups"; fi

t_done
