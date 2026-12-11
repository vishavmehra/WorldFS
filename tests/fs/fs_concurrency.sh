#!/bin/sh
# fs_concurrency.sh -- FS-113 to FS-123 of docs/filesystem-spec.md: reads during moves, the queue,
# staleness, restarts, a dying client, and the audit log.
# Scene: the warehouse scene (docs/walkthrough.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# Audit lines are those of content.md 7.2 ("<time> <user> <result> <op> <src> -> <dst> ... <ERRNO>"),
# which is what qnx/tree/audit.c writes; the spec's FS-121 line (uid= pid= op= verdict=) differs
# and the report lists that. Moves take about 8 s each; every check puts its objects back.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 113 123

G=$W/shelf/upper/gear
BR=$W/shelf/upper/bracket
SB=$W/shelf/upper/sensor-box
T1042=$W/orders/1042
T1043=$W/orders/1043
isnum() { m_re '^[0-9]+$' "$1"; }
wr() { _wp=$1; _wt=$2; shift 2; if [ -n "$WFS_AS_USER" ]; then PU ops write "$_wp" "'$_wt'" "$@"; else P write "$_wp" "$_wt" "$@"; fi; }
rdo() { if [ -n "$WFS_AS_USER" ]; then PU ops read "$1" 4000; else P read "$1" 4000; fi; }
clear_stop() { wr "$W/.wfs/estop" '0\n' trunc; rearm; }
# The final line of a background probe, and its end time (epoch ms).
final() { awk '/^(OK|ERR) /' "$1" | tail -n 1; }
tend() { final "$1" | awk '{ for (i = 1; i <= NF; i++) if (index($i, "t_end_ms=") == 1) print substr($i, 10) }'; }
# wait_all FILE...: until every background probe has its final line (a bound of three moves' worth).
wait_all() {
    _n=0
    while :; do
        _all=1
        for _f in "$@"; do bg_has "$_f" '^(OK|ERR) ' || _all=0; done
        if [ "$_all" = 1 ]; then return 0; fi
        if [ "$_n" -ge $((MOVE_TIMEOUT_S * 3)) ]; then return 1; fi
        nap 1; _n=$((_n + 1))
    done
}
# Put the three objects the queue checks use back on the shelf, wherever a move left them.
shelf_home() {
    for _o in gear bracket sensor-box; do
        for _p in orders/1043 orders/1042; do
            if [ -d "$W/$_p/$_o" ] && [ ! -d "$W/shelf/upper/$_o" ]; then mv_wait "$W/$_p/$_o" "$W/shelf/upper/$_o"; fi
        done
    done
    if [ -d "$T1042/gear.2" ]; then mv_wait "$T1042/gear.2" "$W/shelf/upper/gear.2"; fi
}
count_lines() { printf '%s\n' "$2" | grep -Eic "$1"; }

# FS-113: reads do not wait for a move. While a move runs, listings, stat and property reads all
# answer, and each in under READ_MAX_MS (five referee timeouts, config.h WFS_REFEREE_TIMEOUT_MS).
# At least six reads must have completed while the move was still going.
if need_act 113; then
    mv_start "$G" "$T1043/gear"; ob=$BGOUT
    nap 1
    during=0; n=0
    chk() {
        is_ok || BAD="$BAD [a read during a move gave: $R]"
        _d=$(fld dur_ms)
        if isnum "$_d" && [ "$_d" -le "$READ_MAX_MS" ]; then :; else BAD="$BAD [a read took '$_d' ms during a move, limit $READ_MAX_MS ms]"; fi
        during=$((during + 1))
    }
    while [ "$n" -lt 10 ] && ! bg_has "$ob" '^(OK|ERR) '; do
        P readdir "$W/shelf/upper"; chk
        P stat "$W/shelf/lower/vial"; chk
        P read "$W/shelf/lower/vial/.mass"; chk
        P read "$W/.wfs/status" 4000; chk
        n=$((n + 1))
    done
    wait_all "$ob" || BAD="$BAD [the move did not end]"
    shelf_home
    if [ "$during" -lt 6 ]; then t_skip 113 "the move ended before six reads were made ($during)"
    else verdict 113; fi
fi

# FS-114, FS-115: three moves are asked for one second apart (gear, bracket, sensor box). One arm
# does one at a time: each ends at least one move's time (MOVE_MIN_S) after the one before (FS-114),
# and in the order they were asked for (FS-115, arrival order at equal priority).
# The priority half of FS-115 needs callers of different priority; no helper offers that.
if need_act 114; then
    mv_start "$G" "$T1043/gear"; oa=$BGOUT; nap 1
    mv_start "$BR" "$T1043/bracket"; ob=$BGOUT; nap 1
    mv_start "$SB" "$T1043/sensor-box"; oc=$BGOUT
    wait_all "$oa" "$ob" "$oc" || BAD="$BAD [the moves did not all end]"
    ta=$(tend "$oa"); tb=$(tend "$ob"); tc=$(tend "$oc")
    ra=$(final "$oa"); rb=$(final "$ob"); rc=$(final "$oc")
    shelf_home
    if isnum "$ta" && isnum "$tb" && isnum "$tc" && m_re '^OK ' "$ra" && m_re '^OK ' "$rb" && m_re '^OK ' "$rc"; then
        gap=$((MOVE_MIN_S * 1000))
        if [ $((tb - ta)) -ge "$gap" ] && [ $((tc - tb)) -ge "$gap" ]; then t_pass 114
        else t_fail 114 "the moves ended $((tb - ta)) ms and $((tc - tb)) ms apart; one arm needs at least $gap ms between moves"; fi
        if [ "$ta" -lt "$tb" ] && [ "$tb" -lt "$tc" ]; then t_pass 115
        else t_fail 115 "asked for in the order gear, bracket, sensor box; they ended at $ta, $tb, $tc"; fi
    else
        t_fail 114 "the moves gave: $ra | $rb | $rc"; t_fail 115 "the moves gave: $ra | $rb | $rc"
    fi
else
    t_skip 115 "needs the wfs helper and mode act, as FS-114 does"
fi

# FS-116: a move that was planned while another was ahead is looked at again before it runs. Tote
# 1042 has room for one more gear and not two (walkthrough.md 1.4). Both gears are asked for together; the
# first fits, and the second must be refused ENOSPC on the re-check, not put into a full tote.
if need_act 116; then
    mv_start "$G" "$T1042/gear"; oa=$BGOUT; nap 1
    mv_start "$W/shelf/upper/gear.2" "$T1042/gear.2"; ob=$BGOUT
    wait_all "$oa" "$ob" || BAD="$BAD [the moves did not both end]"
    ra=$(final "$oa"); rb=$(final "$ob")
    shelf_home
    if ! m_re '^OK ' "$ra"; then t_skip 116 "the first gear did not fit tote 1042 either ($ra), so there is no second move to re-check"
    elif [ "$rb" = "ERR ENOSPC" ]; then t_pass 116
    else t_fail 116 "the second gear, asked for while the first was ahead, gave: $rb"; fi
fi

# FS-117: with the frames stopped for longer than the stale limit, writes (a move, a discard) are
# ESTALE while reads go on and .seen shows the age. The stop itself still works (D-97: an estop write
# of 1 is accepted when stale). STALE_WAIT_S is the limit (config.h WFS_STALE_LIMIT_NS) plus a second.
# NEEDS: WFS_PLANT freeze_frames and WFS_RESET.
if need_act 117 && need 117 WFS_PLANT "stop the frame stream (freeze_frames)" && need 117 WFS_RESET "restart it afterwards"; then
    plant freeze_frames >/dev/null 2>&1
    nap "$STALE_WAIT_S"
    acc_err ESTALE "a move with no frames" rename "$G" "$T1043/gear"
    acc_err ESTALE "a discard with no frames" unlink "$BR"
    acc_ok "a listing with no frames" readdir "$W/shelf/upper"
    acc_ok "a property read with no frames" read "$G/.mass"
    seen=$(awk '{ print $1 }' "$G/.seen" 2>/dev/null)
    if [ -n "$seen" ] && lt "$STALE_LIMIT_S" "$seen"; then :; else BAD="$BAD [.seen reads '$seen' s, over the $STALE_LIMIT_S s limit]"; fi
    wr "$W/.wfs/estop" '1\n' trunc; is_ok || BAD="$BAD [the stop was refused when stale: $R]"
    clear_stop
    reset_scene; set_mode act || :
    verdict 117
fi

# FS-118: after wfs-tree restarts, names, owners, modes and IDs are as before. A relabel and a
# mode change are made first so that something other than the scene's seed is remembered.
# NEEDS: WFS_PROC.
if need 118 WFS_PROC "restart wfs-tree"; then
    snap() {
        for _x in shelf/upper shelf/upper/gear shelf/upper/bracket shelf/upper/sensor-box shelf/lower orders/1042 bench bin; do
            P stat "$W/$_x"; printf '%s ino=%s uid=%s gid=%s mode=%s\n' "$_x" "$(fld ino)" "$(fld uid)" "$(fld gid)" "$(fld mode)"
        done
        kids "$W/shelf/upper" | awk '{ printf "%s ", $0 } END { print "" }'
    }
    mS=$(mode_of "$SB")
    P rename "$G" "$W/shelf/upper/sprocket"; chm "$SB" 0660
    before=$(snap)
    restart_proc wfs-tree
    after=$(snap)
    P rename "$W/shelf/upper/sprocket" "$G"; chm "$SB" "$mS"
    if [ "$before" = "$after" ]; then t_pass 118
    else t_fail 118 "before the restart: $(printf '%s' "$before" | awk '{ printf "%s; ", $0 }') after: $(printf '%s' "$after" | awk '{ printf "%s; ", $0 }')"; fi
fi

# FS-119: a client that dies while blocked in rename does not leave the arm holding the object. The
# probe is killed two seconds into a move; the move finishes by itself, the gear ends up resting in
# exactly one place, and the outcome is in the log. The wait is MOVE_TIMEOUT_S.
if need_act 119; then
    n0=$(log_lines)
    mv_start "$G" "$T1043/gear"
    nap 2
    kill -s KILL "$BGPID" 2>/dev/null
    n=0; where=""
    while [ "$n" -lt "$MOVE_TIMEOUT_S" ]; do
        where=""
        if [ -d "$T1043/gear" ]; then where=$T1043; elif [ -d "$G" ]; then where=$W/shelf/upper; fi
        if [ -n "$where" ]; then
            s=$(cat "$where/gear/.state" 2>/dev/null)
            case $s in held|moving|"") ;; *) break ;; esac
        fi
        nap 1; n=$((n + 1))
    done
    nap 2
    s=$(cat "$where/gear/.state" 2>/dev/null)
    new=$(log_new "$n0")
    shelf_home
    if [ -z "$where" ]; then t_fail 119 "the gear is in neither place $MOVE_TIMEOUT_S s after its client died"
    elif [ "$s" = held ] || [ "$s" = moving ] || [ -z "$s" ]; then t_fail 119 "the gear is '$s' in $where"
    elif ! log_has 'gear' "$new"; then t_fail 119 "no log line names the gear after the client died"
    else t_pass 119; fi
fi

# FS-120: every create, rename, unlink, link, chmod, chown, mode change, stop, re-arm and rules
# write is logged, allowed or refused. One of each is made; each must leave a line that names it.
# The op words are not fixed by content.md for all of these, so the lines are matched on the path,
# the result word and the errno name. The chown needs WFS_AS_USER (an operator); without it that
# line is not required.
n0=$(log_lines)
P open "$W/bench/newfile" wronly creat
P rename "$G" "$W/shelf/upper/gear-z"; P rename "$W/shelf/upper/gear-z" "$G"
P rename "$G" "$W/shelf/upper/Gear"
P unlink "$G/.mass"
P link "$G/.mass" "$W/bench/ln"
mS=$(mode_of "$SB"); chm "$SB" 0660; chm "$SB" "$mS"
P chmod "$G/.mass" 0600
nchown=0
if [ -n "$WFS_AS_USER" ]; then
    ou=$(st uid "$SB"); og=$(st gid "$SB")
    if own "$SB" "$ou" "$og"; then nchown=1; fi
fi
if have wfs; then set_mode simulate; set_mode act; fi
wr "$W/.wfs/estop" '1\n' trunc; clear_stop
rdo "$W/.wfs/rules"; orig=$(rst data)
case $orig in *"'"*) ;; *) wr "$W/.wfs/rules" "$orig" trunc; wr "$W/.wfs/rules" 'this is not a rule\n' trunc; wr "$W/.wfs/rules" "$orig" trunc ;; esac
nap 1
new=$(log_new "$n0")
if [ -z "$new" ]; then BAD="$BAD [the log gained no line; unreadable or not written]"; else
    log_has 'refused .*bench/newfile' "$new" || BAD="$BAD [no refused line for the create]"
    log_has ' ok .*gear-z' "$new" || BAD="$BAD [no ok line for the relabel]"
    log_has 'refused .*gear.*EINVAL' "$new" || BAD="$BAD [no refused line for the bad name]"
    [ "$(count_lines 'refused .*gear/\.mass.* EPERM' "$new")" -ge 2 ] || BAD="$BAD [fewer than two refused/EPERM lines for the unlink and the chmod of .mass]"
    log_has 'refused .*bench/ln.* EMLINK' "$new" || BAD="$BAD [no refused line for the link]"
    need_ok=2; [ "$nchown" = 1 ] && need_ok=4
    [ "$(count_lines ' ok .*sensor-box' "$new")" -ge "$need_ok" ] || BAD="$BAD [fewer than $need_ok ok lines for the chmod/chown of sensor-box]"
    if have wfs; then [ "$(count_lines 'mode' "$new")" -ge 2 ] || BAD="$BAD [fewer than two lines for the mode changes]"; fi
    [ "$(count_lines 'stop|clear|arm' "$new")" -ge 2 ] || BAD="$BAD [fewer than two lines for the stop and the re-arm]"
    case $orig in *"'"*) ;; *)
        log_has ' ok .*rules' "$new" || BAD="$BAD [no ok line for the rules write]"
        log_has 'refused .*rules' "$new" || BAD="$BAD [no refused line for the bad rules write]" ;; esac
fi
verdict 120

# FS-121: a line is "<ISO time with offset> <user> <ok|refused|failed> <op> <src> [-> <dst>]
# [<seconds> s] [<ERRNO>]" (content.md 7.2). The last 20 lines are all checked.
logcat | tail -n 20 | grep -Ev '^$' > "$TMP/lines"
if [ ! -s "$TMP/lines" ]; then t_skip 121 "the log has no readable line (it is 0440 operator:supervisor)"
else
    bad=$(grep -Ev '^[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}[+-][0-9]{2}:[0-9]{2} +[A-Za-z0-9._-]+ +(ok|refused|failed) +[A-Za-z-]+ +[^ ]+( -> [^ ]+)?( [0-9]+(\.[0-9])? s)?( E[A-Z]+)?$' "$TMP/lines" | head -n 3)
    if [ -z "$bad" ]; then t_pass 121; else t_fail 121 "lines that are not in the audit format: $bad"; fi
fi

# FS-122: the log is append-only through the filesystem: a write, a truncating write, an unlink and
# a chmod are refused, and the first line is still the first line afterwards.
h0=$(logcat | head -n 1)
wr "$W/.wfs/log" 'x\n' append; [ "$R" = "ERR EACCES" ] || BAD="$BAD [an append gave: $R]"
wr "$W/.wfs/log" 'x\n' trunc; [ "$R" = "ERR EACCES" ] || BAD="$BAD [a truncating write gave: $R]"
acc_err EPERM "unlink of the log" unlink "$W/.wfs/log"
acc_err EPERM "chmod of the log" chmod "$W/.wfs/log" 0666
h1=$(logcat | head -n 1)
[ -n "$h0" ] && [ "$h0" = "$h1" ] || BAD="$BAD [the first line of the log changed: '$h0' became '$h1']"
verdict 122

# FS-123: when the log cannot be written, the operation still works, and does not wait, and status
# shows a degraded flag. NEEDS: WFS_LOG_FAULT, a command that takes "on" and "off".
if need 123 WFS_LOG_FAULT "make the audit log unwritable (called with on, then off)"; then
    $WFS_LOG_FAULT on >/dev/null 2>&1
    P rename "$SB" "$SB.b"; r=$R; d=$(fld dur_ms)
    stat_txt=$(cat "$W/.wfs/status" 2>/dev/null)
    P rename "$SB.b" "$SB"
    $WFS_LOG_FAULT off >/dev/null 2>&1
    m_re '^OK ' "$r" || BAD="$BAD [a relabel with the log down gave: $r]"
    if isnum "$d" && [ "$d" -le "$RELABEL_MAX_MS" ]; then :; else BAD="$BAD [the relabel took '$d' ms with the log down, limit $RELABEL_MAX_MS ms]"; fi
    printf '%s\n' "$stat_txt" | grep -qi 'degraded' || BAD="$BAD [status has no degraded flag]"
    verdict 123
fi

t_done
