#!/bin/sh
# fs_props.sh -- FS-73 to FS-80 of docs/filesystem-spec.md: property files, and streaming reads.
# Scene: the demo scene (docs/demo.md 1.2). NOT RUN on QNX yet. See lib.sh for the hooks.
# Formats are those of docs/content.md section 5 ("Formats are a contract"), which is what
# qnx/tree/props.c prints; spec 5.2 words some of them differently (.mass in grams with source=,
# .size as w= d= h=, .fragile as 0/1, .state resting). The report lists each difference.
D=${0%/*}; [ "$D" = "$0" ] && D=.
. "$D/lib.sh"
t_begin 73 80

G=$W/shelf/upper/gear
SB=$W/shelf/upper/sensor-box
EV=$W/.wfs/events
COLORS='black|white|grey|red|orange|yellow|green|blue|purple|pink|brown'   # D-72, spec 5.2

# val FILE: V is the text of a property file without its newline. Fails (and says why in VWHY) if
# the file is not one line of printable ASCII ending in a newline. The probe escapes a newline as
# \n and a backslash as \\, so one trailing \n and no other backslash means one clean line.
val() {
    P read "$1"
    is_ok || { VWHY="read: $R"; return 1; }
    _d=$(rst data)
    m_re '^[^\\]*\\n$' "$_d" || { VWHY="not one ASCII line ending in a newline: $_d"; return 1; }
    [ $((${#_d} - 1)) -le 255 ] || { VWHY="longer than 255 bytes"; return 1; }
    V=${_d%\\n}
}
# fmt_ok NAME VALUE: does the text have the format of its file (content.md 5; .pose, .shape and
# .confidence from the spec, which content.md does not list)?
fmt_ok() {
    case $1 in
    .pos)        m_re '^-?[0-9]+\.[0-9]{3} -?[0-9]+\.[0-9]{3} -?[0-9]+\.[0-9]{3}$' "$2" ;;
    .pose)       m_re '^x=-?[0-9]+\.[0-9]{3} y=-?[0-9]+\.[0-9]{3} z=-?[0-9]+\.[0-9]{3} roll=-?[0-9]+ pitch=-?[0-9]+ yaw=-?[0-9]+$' "$2" ;;
    .size)       m_re '^[0-9]+\.[0-9]{3} [0-9]+\.[0-9]{3} [0-9]+\.[0-9]{3}$' "$2" ;;
    .mass)       m_re '^[0-9]+\.[0-9]{3} kg \((estimated|measured)\)$' "$2" ;;
    .class)      m_re '^[a-z0-9][a-z0-9.-]*$' "$2" ;;
    .shape)      m_re '^(box|cylinder|sphere)$' "$2" ;;
    .color)      m_re "^($COLORS)\$" "$2" ;;
    .conf)       m_re '^(0\.[0-9]{2}|1\.00)$' "$2" ;;
    .confidence) m_re '^(0(\.[0-9]+)?|1(\.0+)?)$' "$2" ;;
    .fragile)    m_re '^(yes|no)$' "$2" ;;
    .state)      m_re '^(visible|held|moving|occluded)$' "$2" ;;
    .seen)       m_re '^[0-9]+\.[0-9] s$' "$2" ;;
    .status)     m_re '^(open|complete|short)$' "$2" ;;
    .min)        m_re '^[0-9]+$' "$2" ;;
    *)           return 0 ;;
    esac
}
# wr FILE TEXT [trunc|append]: a write as an operator when users exist, else as this caller.
# TEXT is passed with its backslash escapes for the probe, and quoted for the as_user shell.
wr() { _wp=$1; _wt=$2; shift 2; if [ -n "$WFS_AS_USER" ]; then PU ops write "$_wp" "'$_wt'" "$@"; else P write "$_wp" "$_wt" "$@"; fi; }
streaming_ready() { bg_line '^(WAITING|ERR) ?' 10 && bg_has "$BGOUT" '^WAITING'; }
# follow_until FILE CMD...: a blocking read at the end of FILE has to wait, and has to answer after
# CMD has changed the value. FDATA is the answer; FWHY says what went wrong.
follow_until() {
    _ff=$1; shift
    bg_start follow "$_ff"
    if ! streaming_ready; then FWHY="follow did not start: $(tail -n 1 "$BGOUT")"; return 1; fi
    nap 1
    if bg_has "$BGOUT" '^(OK|ERR) '; then FWHY="the read at the end returned at once: $(tail -n 1 "$BGOUT")"; return 1; fi
    "$@"
    if ! bg_wait 10; then FWHY="no answer within 10 s of the change"; return 1; fi
    case $R in OK*) ;; *) FWHY="the blocked read gave: $R"; return 1 ;; esac
    FDATA=$(rst data)
    if [ -z "$FDATA" ]; then FWHY="the answer was empty"; return 1; fi
    return 0
}
relabel_sb() { P rename "$SB" "$SB.b"; }
nudge_sb() { plant perturb sensor-box 0.03 0 >/dev/null 2>&1; }

# FS-73: every property is one line of ASCII ending in a newline, at most 255 bytes, in its
# file's format. Seven objects, every dot-file except .history and .image.jpg (spec 5.2 exceptions);
# the tote's .status and the bin's .min as well. Each object must have the nine files content.md 5
# names.
for o in shelf/upper/gear shelf/upper/bracket shelf/lower/vial shelf/lower/motor bench/apple bench/ball-bearing orders/1042/gear.3; do
    P readdir "$W/$o"; names=$(rst names)
    for nm in .pos .size .mass .class .color .conf .fragile .state .seen; do
        case " $names " in *" $nm "*) ;; *) BAD="$BAD [$o lacks $nm]" ;; esac
    done
    for f in $names; do
        case $f in .|..|.history|.image.jpg) continue ;; .*) ;; *) continue ;; esac
        if val "$W/$o/$f"; then
            fmt_ok "$f" "$V" || BAD="$BAD [$o/$f: '$V' is not in the format of $f]"
        else BAD="$BAD [$o/$f: $VWHY]"; fi
    done
done
for pf in orders/1043/.status bin/.min; do
    if [ -f "$W/$pf" ]; then
        if val "$W/$pf"; then fmt_ok "${pf#*/}" "$V" || BAD="$BAD [$pf: '$V']"; else BAD="$BAD [$pf: $VWHY]"; fi
    fi
done
verdict 73

# FS-74: a read at offset 0 returns the current value (as long as the file says its st_size is);
# a read at or past the end gives 0 bytes; and so does a second read after a full one, on a file
# that does not stream.
for f in .mass .class .color .size; do
    P read2 "$G/$f"; n=$(fld n); n2=$(fld n2); sz=$(st size "$G/$f")
    [ -n "$n" ] && [ "$n" -gt 0 ] || BAD="$BAD [$f: nothing at offset 0 ($R)]"
    [ "$n" = "$sz" ] || BAD="$BAD [$f: read $n bytes, st_size $sz]"
    [ "$n2" = 0 ] || BAD="$BAD [$f: a second read gave '$n2' bytes, not 0]"
    P read "$G/$f" 100 "$sz"; [ "$(rst data)" = "" ] && is_ok || BAD="$BAD [$f: a read at the end gave: $R]"
    P read "$G/$f" 100 $((sz + 50)); [ "$(rst data)" = "" ] && is_ok || BAD="$BAD [$f: a read past the end gave: $R]"
done
verdict 74

# FS-75: one open shows one value, taken at the first read. The sensor box's .fragile is read to
# the end, then the file is changed from outside, then the same descriptor is read again from the
# start: it must show the old text. NEEDS: a writable property (.fragile is writable, spec 5.2).
if val "$SB/.fragile"; then
    v0=$V
    case $v0 in yes) nv=no ;; no) nv=yes ;; 1) nv=0 ;; 0) nv=1 ;; *) nv="" ;; esac
    if [ -z "$nv" ]; then t_fail 75 ".fragile reads '$v0'"
    else
        bg_start reread "$SB/.fragile" 3
        nap 1
        wr "$SB/.fragile" "$nv\n" trunc
        bg_wait 15; r=$R; same=$(fld same)
        val "$SB/.fragile"; v1=$V
        wr "$SB/.fragile" "$v0\n" trunc
        if [ "$v1" != "$nv" ]; then t_skip 75 "the value did not change during the open (wrote '$nv', reads '$v1')"
        elif [ "$same" = 1 ]; then t_pass 75
        else t_fail 75 "the same open showed two values: $r"; fi
    fi
else t_fail 75 "cannot read .fragile: $VWHY"; fi

# FS-76: writes to read-only properties are EACCES, whoever asks. A caller who is neither the
# owner nor an operator is refused on a writable one (.mass) as well (NEEDS: WFS_AS_USER).
for f in .size .color .state .seen .conf "$(posefile "$G")"; do
    if [ -f "$G/$f" ]; then acc_err EACCES "write to $f" write "$G/$f" 'x\n' trunc
    else BAD="$BAD [gear has no $f]"; fi
done
[ -f "$W/orders/1043/.status" ] && acc_err EACCES "write to the tote's .status" write "$W/orders/1043/.status" 'open\n' trunc
if [ -n "$WFS_AS_USER" ]; then
    acc_errU EACCES "alex writes .mass" alex write "$G/.mass" "'0.200 kg (measured)\n'" trunc
fi
verdict 76

# FS-77: a read at the end of .pose, .state or .wfs/events, by a descriptor without O_NONBLOCK, waits
# for the next change and returns the new line. Events: a relabel makes a "rename" event (content.md
# 7.1 writes the kind in lower case, the spec's 6.2 in capitals; either matches here). .pose: a 3 cm
# nudge of the sensor box (NEEDS: WFS_PLANT). OP-2: the first read at the end gives 0 bytes once.
if follow_until "$EV" relabel_sb; then
    printf '%s\n' "$FDATA" | grep -qi 'renam' || BAD="$BAD [events answered, but not with the rename: $FDATA]"
else BAD="$BAD [events: $FWHY]"; fi
P rename "$SB.b" "$SB"
if [ -n "$WFS_PLANT" ] && [ -f "$SB/.pose" ]; then
    if follow_until "$SB/.pose" nudge_sb; then :; else BAD="$BAD [.pose: $FWHY]"; fi
    plant perturb sensor-box -0.03 0 >/dev/null 2>&1
fi
verdict 77

# FS-78: with O_NONBLOCK the same read is EAGAIN.
acc_err EAGAIN "events" nbread "$EV"
acc_err EAGAIN ".state" nbread "$G/.state"
[ -f "$SB/.pose" ] && acc_err EAGAIN ".pose" nbread "$SB/.pose"
verdict 78

# FS-79: poll and select say "readable" when the value changes (events, after a relabel). The probe
# waits up to 8 s. NOT on a host without poll: the probe prints ENOSYS and this is a SKIP.
bad79=""; skip79=""
for mth in poll select; do
    bg_start pollread "$EV" "$mth" 8000
    if streaming_ready; then
        relabel_sb; bg_wait 15; r=$R
        P rename "$SB.b" "$SB"
        case $r in *ready=1*) ;; *) bad79="$bad79 [$mth: $r]" ;; esac
    else
        case $(tail -n 1 "$BGOUT") in "ERR ENOSYS") skip79=1 ;; *) bad79="$bad79 [$mth did not start: $(tail -n 1 "$BGOUT")]" ;; esac
    fi
done
if [ -n "$bad79" ]; then t_fail 79 "$bad79"
elif [ -n "$skip79" ]; then t_skip 79 "poll or select is not available in this probe build"
else t_pass 79; fi

# FS-80: a blocked read is cancelled when the client is interrupted (the probe returns EINTR) or
# dies (the tree goes on answering, quickly).
bg_start follow "$EV"
if streaming_ready; then
    kill -s TERM "$BGPID" 2>/dev/null; bg_wait 5; r=$R
    [ "$r" = "ERR EINTR" ] || BAD="$BAD [an interrupted blocked read gave: $r]"
    bg_start follow "$EV"
    if streaming_ready; then
        kill -s KILL "$BGPID" 2>/dev/null; nap 1
        P readdir "$W/shelf/upper"; d=$(fld dur_ms)
        is_ok && [ -n "$d" ] && [ "$d" -le "$READ_MAX_MS" ] || BAD="$BAD [after a killed reader a listing gave: $R]"
        P stat "$EV"; is_ok || BAD="$BAD [events cannot be looked up again: $R]"
    else BAD="$BAD [the second follow did not start: $(tail -n 1 "$BGOUT")]"; fi
else BAD="$BAD [follow did not start: $(tail -n 1 "$BGOUT")]"; fi
verdict 80

t_done
