# WorldFS — Filesystem Specification

| Field | Value |
| --- | --- |
| Document | `docs/filesystem-spec.md` |
| Project | WorldFS: the physical world as a QNX filesystem |
| Status | Draft 1, 2026-12-08. Specification version 1. Not yet implemented |
| Owner / authority | The user. This is the contract. If `wfs-tree` behaves differently, the code is wrong |
| Edit policy | Change only with a decision record. Bump the specification version on any behaviour change |
| Related | `design-doc.md`, `technical-doc.md`, `flow.md`, `content.md`, `testing.md`, `constraints.md` |

---

# 0. Purpose

## 0.1 Why this document exists

The promise of WorldFS is that existing programs work unchanged. Existing programs rely on exact behaviour: which error comes back, what `stat` reports, whether a rename is atomic. If that behaviour is decided ad hoc, handler by handler, by different models in different sessions:

- `ls -l` shows nonsense sizes because `stat` was written before "size is mass" was agreed.
- A file manager hangs because a directory read returned entries in a changing order.
- A script loops forever because an error code changed between two refusals of the same thing.

This document fixes the behaviour of every operation, once.

## 0.2 How to read it

- "MUST" is a requirement with a test. "SHOULD" is the intended behaviour; deviations need a note in `decisions.md`.
- errno names are POSIX names. The message a user sees is the system's standard text for that errno.
- Every requirement has an ID `FS-n` used by the tests in `testing.md`.

## 0.3 Design rules behind the spec

| Rule | Consequence |
| --- | --- |
| Every operation keeps its ordinary meaning | No operation does something a Unix user would not predict |
| The tree is a view, never a cache | Every answer comes from the current scene |
| A write succeeds only when verified | `rename` blocks until the camera confirms |
| Refusals are standard errors with a separate full reason | errno for programs; `.wfs/why` for people |
| Reads never block on motion | Monitoring always works |

---

# 1. Namespace

## 1.1 Mount

- **FS-1** `wfs-tree` MUST attach at `/world` as a directory resource manager owning the whole subtree.
- **FS-2** `/world` MUST NOT exist until every dependency is ready (scene mapped, referee and planner reachable), and MUST disappear if `wfs-tree` exits.
- **FS-3** The mount MUST start in mode `observe`.

## 1.2 Node types

| Type | Appears as | `st_mode` type | Created by | Removed by |
| --- | --- | --- | --- | --- |
| Root | `/world` | directory | Mount | Unmount |
| Place | directory | directory | Scene configuration; `mkdir` for zones | `rmdir` for empty zones only |
| Object | directory | directory | Perception only | Perception only (lost); never by a file operation |
| Property | regular file, name starts with `.` | regular | Exists with its object | With its object |
| View directory | directory (`by-class`, `by-color`) | directory | Mount | Never |
| View entry | symbolic link | symlink | Computed | Computed |
| User link | symbolic link | symlink | `ln -s` | `rm` on the link |
| Control directory | `/world/.wfs` | directory | Mount | Never |
| Control file | regular file | regular | Mount | Never |
| `lost+found` | directory | directory | Mount | Never |

## 1.3 Top-level layout

```
/world/
  <place>/...            one directory per configured place
  lost+found/            objects supported by no known place
  by-class/<class>/      links to every object of that class
  by-color/<color>/      links to every object of that colour
  .wfs/                  control files
```

- **FS-4** The set of top-level places comes from the scene configuration and MUST be stable across restarts.
- **FS-5** `lost+found`, `by-class`, `by-color` and `.wfs` MUST always exist.

## 1.4 Names

- **FS-6** A name MUST match `[a-z0-9][a-z0-9.-]{0,47}`.
- **FS-7** An object's default name is its sanitised class; the second and later objects of a class in the whole world get `.2`, `.3`, and so on.
- **FS-8** A name, once assigned, MUST stay with the object's identity through moves, occlusion and restarts of any process.
- **FS-9** A user rename MUST take precedence over any later model label.
- **FS-10** Names beginning with `.` are reserved for properties and control entries; a user rename to such a name MUST fail with `EINVAL`.
- **FS-11** An object not yet named MUST appear as `unknown.N`.

## 1.5 Identity

- **FS-12** Every object and place has a permanent 32-bit ID, reported as `st_ino`.
- **FS-13** `st_ino` MUST NOT change for the life of the object, including across a successful `rename`.
- **FS-14** IDs MUST NOT be reused within one run of `wfs-scene`.

---

# 2. Directory operations

## 2.1 Listing (`readdir`)

- **FS-15** Listing a place or object MUST return its contained objects and zones, sorted by name.
- **FS-16** `.` and `..` MUST be returned.
- **FS-17** Property files MUST be returned (they begin with `.`, so plain `ls` hides them and `ls -a` shows them).
- **FS-18** Each listing MUST be taken from a single scene snapshot. Entries MUST NOT appear twice or be skipped because the scene changed mid-listing.
- **FS-19** A listing MUST complete in under 1 ms for up to 64 entries.
- **FS-20** Listing requires read permission on the directory; otherwise `EACCES`.

## 2.2 Lookup

- **FS-21** Path resolution MUST use the same snapshot for every component of one request.
- **FS-22** Traversing a directory requires search (execute) permission on it; otherwise `EACCES`.
- **FS-23** A path through a user symbolic link to an object MUST resolve to the object's current location.

## 2.3 `mkdir`

- **FS-24** `mkdir` inside a place that is a surface MUST create a zone with a default region (the largest free rectangle), owned by the caller, mode from the request masked by `0775`.
- **FS-25** `mkdir` inside an object, a container, `lost+found` or `.wfs` MUST fail with `EPERM`. `mkdir` inside a view (any depth below `/world/by-class/` or `/world/by-color/`) MUST fail with `EROFS` (D-96).
- **FS-26** `mkdir` requires write permission on the parent place.

## 2.4 `rmdir`

- **FS-27** `rmdir` on an empty zone MUST remove it.
- **FS-28** `rmdir` on a non-empty zone MUST fail with `ENOTEMPTY`.
- **FS-29** `rmdir` on an object, a configured place, a view directory itself or a control directory MUST fail with `EPERM`. `rmdir` of a directory inside a view MUST fail with `EROFS` (D-96). (In P0 an object is discarded by `wfs rm <object>` or `mv <object> /world/bin/`, never by `rmdir`; see 4.3 and D-116.)

---

# 3. Attributes

## 3.1 `stat`

| Field | Object | Place | Property file | Control file |
| --- | --- | --- | --- | --- |
| `st_ino` | Object ID | Place ID | Derived from object ID and property index | Fixed per file |
| `st_mode` | Directory + permission bits | Directory + permission bits | Regular + `0444` or `0664` | Regular + per file |
| `st_nlink` | 2 + number of contained objects | 2 + contained | 1 | 1 |
| `st_uid`, `st_gid` | Owner, group | Owner, group | Same as the object | `root`/`operator` |
| `st_size` | Mass in grams, rounded | Sum of contained masses in grams | Length of the text in bytes | Length of current text |
| `st_mtime` | Last moved more than 1 cm | Last time contents changed | Last time the value changed | Last write |
| `st_atime` | Last confirmed by the camera | Same | Same as object | Last read |
| `st_ctime` | First seen | Created | First seen | Mount time |
| `st_blksize` | 512 | 512 | 512 | 512 |
| `st_blocks` | `st_size` rounded up to 512 | Same | Same | Same |

- **FS-30** `st_size` of an object MUST be its mass in grams as currently estimated.
- **FS-31** `st_mtime` MUST change only when the object's position changes by more than the move threshold.
- **FS-32** `st_atime` MUST reflect the last camera confirmation, not file access.
- **FS-33** `stat` MUST complete in under 50 microseconds median.

**Why `st_atime` is "last seen":** "access time" becomes "the last time the world was accessed for this thing". It makes `find -amin +1` mean "not seen for over a minute".

## 3.2 `chmod`

- **FS-34** `chmod` MUST be allowed for the owner and for members of `operator`; otherwise `EPERM`.
- **FS-35** The new mode MUST take effect on the next request.
- **FS-36** The mode MUST persist across restarts (name table).
- **FS-37** `chmod` on a property file, view or control file MUST fail with `EPERM`.

## 3.3 `chown`

- **FS-38** `chown` MUST be allowed only for `operator` members (and root); otherwise `EPERM`.
- **FS-39** Ownership MUST persist across restarts.

## 3.4 `utime` / `touch` on an existing node

- **FS-40** MUST request an immediate re-observation of the object and return after the next frame.
- **FS-41** If the object is confirmed, return 0 and update `st_atime`. If not visible, return `ESTALE`.
- **FS-42** MUST NOT set arbitrary times; the supplied times are ignored.

## 3.5 Permission semantics

| Bit | Object | Place |
| --- | --- | --- |
| r | Read properties | List contents |
| w | Move, rename, discard | Add or remove contents |
| x | Traverse into it | Traverse; **the arm may enter its volume** |
| sticky | — | Only an object's owner (or the place's owner, or `operator`) may remove it |

- **FS-43** Moving an object requires `w` on the object, `w` on the source parent and `w` on the destination parent.
- **FS-44** If the source parent has the sticky bit, the caller MUST also own the object or the parent, or be in `operator`. Otherwise the refusal is `EACCES` (FS-91), not `EPERM` (D-115).
- **FS-45** A planned path MUST NOT pass through the volume of any place lacking `x` for the caller. If no other path exists: `EHOSTUNREACH`.
- **FS-46** Credentials MUST be the caller's real uid, gid and supplementary groups from the message.

---

# 4. Operations that change the world

## 4.1 `rename` — different parents (a physical move)

- **FS-47** MUST run the fixed sequence: resolve → permission → referee → plan → queue → execute → verify → reply.
- **FS-48** MUST block the caller until the outcome is known, unless the caller is interrupted.
- **FS-49** MUST return 0 only after the camera has confirmed the object at the destination within the verify tolerance.
- **FS-50** On any refusal before execution, MUST cause zero joint motion.
- **FS-51** On failure during execution, MUST leave the object at a stable location, re-observe, and return the failure errno with the tree showing the true state.
- **FS-52** The destination path's final component, if it differs from the object's name, MUST also rename the object (move and relabel in one call), subject to FS-6 and FS-10.
- **FS-53** If the destination names an existing object, MUST fail with `EEXIST`. (There is no "overwrite" of matter.)
- **FS-54** The destination parent MUST be a place or a container object; otherwise `ENOTDIR`. A `rename` whose source or destination lies inside a view MUST fail with `EROFS` (D-96). A move into the object itself is judged first (FS-55).
- **FS-55** Moving an object into itself or its own contents MUST fail with `EINVAL`, also when the object is not a container (so that FS-54 would say `ENOTDIR`). FS-55 is judged before FS-54 (D-115).

## 4.2 `rename` — same parent (relabel)

- **FS-56** MUST change the name only; no referee, no motion.
- **FS-57** Requires `w` on the object and on the parent.
- **FS-58** MUST mark the name as user-assigned.

## 4.3 `unlink` on an object (discard)

- **FS-59** MUST behave as a move to `/world/bin`, with the same checks and blocking.
  *VERIFY IN QNX 8.0: whether the resource manager can tell rmdir() from unlink() in the connect unlink handler. If it cannot, both are EPERM on an object in P0.*
- **FS-60** If no `bin` place exists, MUST fail with `EROFS`.
- **FS-61** `unlink` on a user symbolic link MUST remove the link only.
- **FS-62** `unlink` on a property or control file MUST fail with `EPERM`. `unlink` of an entry inside a view MUST fail with `EROFS` (D-96).

Note (D-116): `rm -r` is not a discard path in P0. Standard `rm` refuses a directory without `-r`, and objects are directories. `rmdir` on an object fails with `EPERM` (FS-29), so `rm -r <object>` and `rm -r /world/shelf` fail on the first object and bin nothing. A recursive walk of `/world` cannot be made safe until we have seen how the QNX `rm` utility walks our tree (OP-1, now P1), and a typo such as `rm -r /world/shelf` must never bin a shelf of objects one by one. In P0 the documented discard commands are `wfs rm <object>` and `mv <object> /world/bin/`: one explicit command, one object, with the same checks and the same physical move (FS-59). Discarding a loaded container requires emptying it or moving it to the bin with `mv`.

## 4.4 Creation

- **FS-63** `open` with `O_CREAT` for a non-existent name inside `/world` (outside `.wfs` and outside views) MUST fail with `EPERM`. Inside a view it MUST fail with `EROFS` (D-96).
- **FS-64** `mknod` for anything but a zone directory MUST fail with `EPERM`.
- **FS-65** Hard `link` MUST fail with `EMLINK`.
- **FS-66** These refusals MUST be audit-logged.

## 4.5 Symbolic links

- **FS-67** `symlink` whose target is an object under `/world` MAY be created in a place or zone the caller can write, or anywhere outside `/world` (outside is the ordinary filesystem's business).
- **FS-68** A link created inside `/world` MUST be stored by object ID, and `readlink` MUST return the object's current absolute path.
- **FS-69** If the object is lost, `readlink` MUST return the last known path and opening through it MUST fail with `ENOENT`.

## 4.6 Locks

- **FS-70** An advisory exclusive lock on an object directory MUST cause other callers' `rename`/`unlink` on that object to fail with `EBUSY`.
- **FS-71** The lock MUST be released on unlock or on the holder's last close, including when the holder dies.
- **FS-72** A shared lock has no effect on moves.

---

# 5. Property files

## 5.1 General

- **FS-73** Every property MUST be a single line of ASCII text ending in a newline, at most 255 bytes.
- **FS-74** A read at offset 0 MUST return the current value; a read at or past the end MUST return 0 bytes (end of file) for a non-streaming open.
- **FS-75** The value returned across one `open`…`close` MUST be consistent: taken at the first read.
- **FS-76** Writes to read-only properties MUST fail with `EACCES`.

## 5.2 Catalogue

| File | Format | Example | Writable | Notes |
| --- | --- | --- | --- | --- |
| `.class` | `<class>` | `gear` | Yes (`operator` only; D-105) | Sanitised on write. Referee rules decide on it, so an owner may not change it (SEC-03) |
| `.pos` | `x y z` in metres, three decimals, space-separated | `0.412 -0.180 0.335` | No | Base frame. Format of content.md 5 (D-115) |
| `.pose` | `x=<m> y=<m> z=<m> roll=<deg> pitch=<deg> yaw=<deg>` | `x=0.412 y=-0.087 z=0.031 roll=0 pitch=0 yaw=37` | No | Spec-only name: the position with the orientation. Base frame; 3 decimals for metres, integers for degrees. Content.md 5 does not list it, so this format stays |
| `.size` | `x y z` in metres, three decimals | `0.060 0.060 0.020` | No | Full bounding extents of the fitted primitive (D-88). Format of content.md 5 (D-115) |
| `.shape` | `box` / `cylinder` / `sphere` | `cylinder` | No | |
| `.mass` | `<kg, three decimals> kg (<estimated\|measured>)` | `0.310 kg (estimated)` | Yes | Format of content.md 5 (D-115). `estimated` covers the earlier sources `prior` and `vlm`. A write sets `measured` only for `operator`; else rejected |
| `.color` | `<name>` | `grey` | No | One lower-case word of the 11 basic colour names |
| `.conf` | `<0..1>`, two decimals | `0.91` | No | Label confidence. Format of content.md 5 (D-115) |
| `.confidence` | Same text as `.conf` | `0.91` | No | Spec-only name for the same value |
| `.seen` | `<seconds, one decimal> s` | `0.1 s` | No | Since last confirmation. Format of content.md 5 (D-115) |
| `.state` | `visible` / `held` / `moving` / `occluded` / `lost` | `visible` | No | `visible` is the spec's earlier `resting` (glossary 3.1); `lost` is new. Format of content.md 5 (D-115) |
| `.fragile` | `yes` / `no` | `no` | Yes (`operator` only; D-105) | The referee reads it, so an owner may not change it (SEC-03). Format of content.md 5 (D-115) |
| `.history` | One line per past move, newest last | `2026-12-14T10:22:31Z shelf/upper -> orders/1043 uid=1001` | No | Multi-line; the one exception to 5.1 |
| `.image.jpg` | JPEG bytes | — | No | Binary; the other exception |
| `.picklist` (order totes only) | One class per line | `gear` | Yes (`operator`, `supervisor`) | Multi-line |
| `.status` (order totes only) | `open` / `complete` / `short` | `open` | No | Computed on read |
| `.min` (bins only) | `<count>` | `2` | Yes | Low-stock threshold |

Amendment (D-115): where content.md section 5 gives a format ("Formats are a contract"), that format is the contract: `.pos`, `.size`, `.mass`, `.class`, `.color`, `.conf`, `.fragile`, `.state`, `.seen`. The rows above for those names changed from the earlier spec text; `.pose`, `.shape` and `.confidence` stay as the spec had them.

- **FS-124** When an object's height is not a measurement (the scene block field `height_unknown` is 1: a camera without depth gave where the object stands and how wide it is, not how tall), `.size` MUST show the word `unknown` in place of its third value (the height), and wherever the tree shows the object's centre z (`.pos` and `.pose`) it MUST show `unknown` in place of z. Examples: `0.060 0.060 unknown`, `0.412 -0.180 unknown`, `x=0.412 y=-0.087 z=unknown roll=0 pitch=0 yaw=37`. The orientation fields are unchanged. No file may show the placeholder height the scene block carries, and the centre z is the bottom plus half that unknown height (D-117). Routed to L6.

Amendment (D-105, security finding SEC-03): `.class` and `.fragile` are writable by `operator` only. The referee's rules and checks decide on them, so an owner who could write them could relabel an object past a deny rule. A caller who is not in `operator` is refused like any other write the caller may not make (FS-76, `EACCES`). The `.mass` rule is unchanged.

## 5.3 Streaming reads

- **FS-77** A read at end of file on `.pose`, `.state` or `.wfs/events` by a descriptor opened without `O_NONBLOCK` and positioned by a `tail -f`-style reader MUST block until the value changes, then return the new line.
- **FS-78** With `O_NONBLOCK`, MUST return `EAGAIN`.
- **FS-79** `poll`/`select` for readability MUST become ready when the value changes.
- **FS-80** A blocked read MUST be cancelled cleanly if the client is interrupted or dies.

*(Open point OP-2: how to distinguish a plain `cat`, which must see end of file, from `tail -f`, which keeps reading. Leaning: `cat` reads until a zero-length read; return 0 once per open after the first full read, then block on later reads. Verify with the QNX `tail`.)*

---

# 6. Control files (`/world/.wfs/`)

| File | Mode | Read returns | Write accepts | Who may write |
| --- | --- | --- | --- | --- |
| `status` | 0444 | Mode; safety state; each process's health; queue length; scene age | — | — |
| `mode` | 0664 | `observe` / `simulate` / `act` | One of those words | `operator` |
| `estop` | 0666 | `0` or `1` | `1` to stop (anyone); `0` to re-arm (`operator`) | See left |
| `why` | 0444 | The caller's own last refusal, one sentence | — | — |
| `plan` | 0666 | The caller's own last dry-run result | A command line: `mv <src> <dst>` or `rm <path>`, paths relative to `/world` | Anyone with the permissions the command would need |
| `rules` | 0664 | The active rules text | New rules text (whole file) | `operator` |
| `events` | 0444 | Endless stream, one event per line | — | — |
| `log` | 0440 | The audit log | — | — (readable by `operator`, `supervisor`) |
| `timing` | 0444 | Control-loop statistics | — | — |
| `version` | 0444 | Specification version, build identifier | — | — |

- **FS-81** A write of `1` to `estop` MUST be accepted from any user who can traverse `.wfs`, in any mode.
- **FS-82** The stop MUST be handled at the calling thread's priority.
- **FS-83** `why` and `plan` MUST be per-caller (keyed by uid): one user never sees another's.
- **FS-84** A failed `rules` write MUST leave the previous rules active and MUST report the failing line number through `why`.
- **FS-85** `mode` MUST refuse `act` with `EBUSY` while the safety latch is stopped and not re-armed.

## 6.1 `status` format

The format is that of content.md 6.1 (D-115):

```
WorldFS 0.1.0   mode: act   stop: clear
arm     idle at home                loop 1000 Hz  worst late 41 us  overruns 0
scene   7 objects, 0.07 s old       camera 15 fps
queue   0 waiting
last    10:41:07 ok   mv shelf/gear -> orders/1042   8.2 s   by vishav
```

The label column is eight characters. `us` stands for microseconds, so the text survives any terminal encoding. Values shown illustrate the format; they are not measurements.

The table in section 6 also asks `status` for each process's health and FS-123 for a degraded flag. Content.md 6.1 does not show a line for either, so their shape is open (OP-8).

## 6.2 `events` format

The format and the kinds are those of content.md 7.1 (D-115). One line per change, for `tail -f`:

```
<HH:MM:SS.mmm> <kind> <subject> [<detail>]
```

The time is local time. Kinds are lower case.

| Kind | Emitted when |
| --- | --- |
| `appear` | A new object is confirmed |
| `vanish` | An object is lost |
| `moved` | An object arrives under a different parent (`moved shelf/gear -> orders/1042`) |
| `nudged` | An object's position changes without changing parent (`nudged bench/apple 0.04 m`) |
| `renamed` | An object's name changes |
| `state` | An object's state word changes |
| `mode` | The mode is set |
| `stop` | The emergency stop is set |
| `clear` | The emergency stop is cleared |
| `proc` | A process restarted |
| `refused` | A write was refused: the path, then the errno name (`refused bench/motor EFBIG`) |

These replace the earlier spec kinds `MOVE`, `LEAVE`, `ARRIVE`, `RENAME`, `REFUSED`, `STOP` and `ARM`. The earlier kinds `LOW` (a bin fell below its `.min`), `SHORT` (a complete order lost an item) and `STALE` / `FRESH` (perception stopped or resumed) have no kind in content.md 7.1, and `qnx/tree/events.c` has none. They stay requirements for later and need a lower-case kind in content.md 7.1 first (OP-7).

## 6.3 `timing` format

The format is that of content.md 6.6 (D-115): `key value` per line, so `awk` can read it.

```
period_us 1000
samples 600000
median_us 18
p99_us 44
p999_us 71
max_us 163
overruns 0
where host
window_max_us 163
```

D-124 adds `where` (host, qemu or target; absent means the dashboard says "origin not stated") and `window_max_us` (the worst lateness since the previous read). wfs-tree computes `window_max_us` from the timing ring on read, so wfs-ctrl is unchanged. Implementation owner: L6, later.

Values shown are illustrative of the format, not measurements. The earlier spec form was one line of `key=value` pairs and also carried `work_med_us` and `work_max_us`; content.md 6.6 has no key for work time (OP-8).

---

# 7. Views

- **FS-86** `/world/by-class/<class>/` MUST contain one symbolic link per object of that class, named as the object, pointing to its current path.
- **FS-87** `/world/by-color/<color>/` likewise.
- **FS-88** Views MUST be computed on each read.
- **FS-89** Views are read-only: any change inside them MUST fail with `EROFS`. The changes covered are create, symlink, mkdir, rmdir, unlink, rename from or into, chmod and chown (D-96). `link()` keeps `EMLINK` everywhere (FS-65). The view directory itself keeps the fixed-directory rows (FS-29).

---

# 8. Error codes

## 8.1 Table

| Situation | errno | Requirement |
| --- | --- | --- |
| Path component does not exist | `ENOENT` | FS-90 |
| Caller lacks a needed permission; or a `deny` rule matches | `EACCES` | FS-91 |
| Creating or copying matter; changing what may never be changed | `EPERM` | FS-92 |
| Hard link | `EMLINK` | FS-93 |
| Destination name exists | `EEXIST` | FS-94 |
| Destination parent is not a place or container | `ENOTDIR` | FS-95 |
| Bad name; moving into itself; malformed control write | `EINVAL` | FS-96 |
| Over payload | `EFBIG` | FS-97 |
| Fragile object over the fragile mass cap | `EFBIG` | FS-126 |
| No free footprint; over load limit; does not fit; unstable there | `ENOSPC` | FS-98 |
| No joint solution; not graspable | `ERANGE` | FS-99 |
| No collision-free path; no grasp found | `EHOSTUNREACH` | FS-100, FS-125 |
| Carries objects that would fall; non-empty zone | `ENOTEMPTY` | FS-101 |
| Held, moving, locked; arming refused | `EBUSY` | FS-102 |
| Not confirmed recently | `ESTALE` | FS-103 |
| Grasp failed; slip; result not verified; internal service failure | `EIO` | FS-104 |
| Emergency stop during the operation; world stopped | `ECANCELED` | FS-105 |
| World in `observe`; views; no bin | `EROFS` | FS-106 |
| Non-blocking caller would have to wait | `EAGAIN` | FS-107 |
| Interrupted while waiting | `EINTR` | FS-108 |

## 8.2 Rules

- **FS-109** The same request in the same scene state MUST return the same errno.
- **FS-110** When several checks would fail, the errno MUST be that of the first failing check in the fixed order. Within the referee's payload step, the fragile-mass check (FS-126) comes immediately after the payload-limit check (FS-97) and before the graspable check; both refuse with `EFBIG` (D-122).
- **FS-111** Every refusal MUST set the caller's `why` text and emit a `refused` event (6.2).
- **FS-112** `why` text MUST give the fact and the limit with their numbers and units, and the rule number if a site rule decided it. The wording is content.md 4.2 (D-75, D-115); it does not have to name the check.
- **FS-125** `EHOSTUNREACH`: the planner found no grasp, or no collision-free path; the `why` names which (D-118). An object that is too wide for the gripper is a different refusal and stays `ERANGE` (FS-99, D-74).
- **FS-126** `EFBIG`: a fragile object heavier than `WFS_FRAGILE_MASS_MAX_KG` MUST be refused (D-119, D-122). The `why` says the object is fragile, gives its mass in grams and gives the cap in grams (content.md 4.2).

## 8.3 `why` sentence patterns

The sentences are those of content.md 4.2 (D-75, D-115), and the pattern table that stood here is withdrawn. Each row there names an errno. Where that errno differs from section 8.1, section 8.1 wins (D-74), and content.md 4.2 is corrected to match.

---

# 9. Consistency and concurrency

- **FS-113** Reads MUST be served from the shared scene without waiting for any move.
- **FS-114** At most one physical move executes at a time.
- **FS-115** Waiting moves MUST be ordered by caller priority, then arrival.
- **FS-116** A move planned while another was ahead of it MUST be re-checked against the current scene before execution, and re-planned once if needed.
- **FS-117** If the scene's last frame is older than the staleness limit, all writes MUST fail with `ESTALE`, except a write of 1 to `estop` (FS-81); reads continue.
- **FS-118** After `wfs-tree` restarts, names, owners, modes and IDs MUST be as before.
- **FS-119** A client killed while blocked in `rename` MUST NOT leave the arm holding an object: the move completes to a stable placement, and the outcome is logged.

---

# 10. Audit log

- **FS-120** Every create, rename, unlink, link, chmod, chown, mode change, stop, re-arm and rules write MUST be logged, whether allowed or refused.
- **FS-121** Line format is that of content.md 7.2 (D-115): `<ISO date-time with offset> <user> <result> <op> <src> -> <dst> [<duration> s] [<errno name>]`. `<result>` is `ok`, `refused` or `failed`. The line carries the login name, not the uid or pid, and no rule id: the rule number is in the caller's `why` (FS-112).
- **FS-122** The log MUST be append-only through the filesystem.
- **FS-123** A log write failure MUST NOT block or fail the operation; it sets a degraded flag in `status`.

---

# 11. Compatibility notes for common tools

Expected behaviour. Each is to be confirmed on QNX 8.0 and recorded in `handover.md`.

| Tool | Expected | Risk |
| --- | --- | --- |
| `ls`, `ls -l`, `ls -a`, `ls -lt` | Work | None expected |
| `cat` on a property | Prints one line and exits | OP-2 |
| `tail -f` on `.pose`, `events` | Streams | OP-2; depends on how `tail` polls |
| `mv` across places | One `rename` | **U-01** |
| `mv a b` same directory | Relabel | — |
| `mv place/* dest/` | One `rename` per object, in shell order | Long-running; each blocks |
| `wfs rm object` / `mv object /world/bin/` | Discard | D-116 |
| `cp` out of `/world` | Copies property text and thumbnails | — |
| `cp` into `/world` | `EPERM` on the first create | Message wording varies by tool |
| `find` with `-name`, `-size`, `-newer`, `-type` | Work | `-size` units: use `-size +Nc` semantics carefully; document in the cookbook |
| `du -s` | Sum of masses, in blocks | Block rounding; `wfs inventory` gives exact grams |
| `df /world/<place>` | Free area and load via `statvfs` | P1 unless trivial |
| `grep -r` | Reads every property | Skips `.image.jpg` with `--include` |
| `tar c` | Archives property text | Restoring into `/world` is refused, correctly |
| `diff -r` | Compares two snapshots | — |
| `chmod`, `chown` | Work | — |
| `ln -s` | Works | — |
| `flock` | Works | Confirm the utility exists on QNX 8.0 |
| A graphical file manager | Listing and drag between folders | **U-03**: may copy-then-delete, or create temporary files |
| Python `os.rename`, `os.listdir`, `open().read()` | Work | — |

---

# 12. `statvfs` (P1)

| Field | Place meaning |
| --- | --- |
| `f_blocks` | Load limit in grams / 512 |
| `f_bfree`, `f_bavail` | Remaining load |
| `f_files` | Surface area in cm² |
| `f_ffree` | Free area in cm² |

---

# 13. Specification versioning

| Version | Date | Change |
| --- | --- | --- |
| 1 | 2026-12-08 | First draft |
| 1, amended in place | 2026-12-08 to 09 | D-96 and D-97 (FS-25, 29, 54, 62, 63, 89, 117), D-105 (5.2), D-115 (formats and wording reconciled with content.md; see `diff.md`), D-116 (FS-29, FS-59, the note under FS-62: discard is `wfs rm` or `mv`, `rmdir` on an object is `EPERM`), D-117 (FS-124: `.size`, `.pos` and `.pose` show `unknown` for an unknown height), D-118 (FS-125: `EHOSTUNREACH` covers no grasp and no path), D-122 (FS-126: `EFBIG` for a fragile object over the fragile mass cap, checked immediately after the payload limit; FS-110 says so). The version number was not bumped |

- `.wfs/version` reports the specification version the build implements.
- A behaviour change bumps the version and adds a row here and a decision record.

---

# 14. Open points

| ID | Question | Leaning | Blocks |
| --- | --- | --- | --- |
| OP-1 | **P1.** How does QNX `rm -r` walk an object directory with property files? It may try to unlink each property first. `rm -r` is not a discard path in P0 (D-116) | Make property unlink return success silently when the parent is being discarded in the same pass; or keep `wfs rm` as the only path | B6 (P1) |
| OP-2 | End-of-file versus streaming on property reads | Return end of file once per open, then block | A1 |
| OP-3 | Should `rename` onto an existing empty tote be allowed (as replacing it)? | No. `EEXIST` | — |
| OP-4 | Does a zone created by `mkdir` need a way to set its region? | A writable `.region` file, P1 | A7 |
| OP-5 | What does a file manager do on drag: rename, or copy and delete? | Unknown (U-03) | M1 |
| OP-6 | Should `.history` be bounded? | Last 100 lines | — |
| OP-7 | Event kinds `low`, `short`, `stale` and `fresh` are required by feature W4 and flow.md (and stood in the earlier 6.2) but have no kind in content.md 7.1 or in `qnx/tree/events.c` | Add them to content.md 7.1 in lower case, then to the code | W4 |
| OP-8 | `status` has no line for each process's health or the degraded flag (FS-123); `timing` has no key for work time | Add lines and keys to content.md 6.1 and 6.6 first | — |
| OP-9 | FS-29 says `rmdir` on an object fails with `EPERM`; the note under FS-62 said `unlink` and `rmdir` on an empty object directory discard it, so that `rm -r` works (OP-1). **Closed:** FS-29 wins for P0 (D-116) | `rmdir` on an object is `EPERM`; discard is `wfs rm` or `mv` to the bin | — |
| OP-10 | content.md 4.2 "No grasp" gives `EHOSTUNREACH`; section 8.1 mapped it only to "no collision-free path". **Closed:** `EHOSTUNREACH` covers both planning failures, and the `why` tells them apart (D-118, FS-125) | One errno for both; the sentence differs | — |
| OP-11 | `.pose` also carries a z value, which is the same unknown centre when `height_unknown` is 1. **Closed:** wherever the tree shows the centre z, `.pose` included, it shows `unknown`; the orientation fields are unchanged (D-117 extension, FS-124) | `z=unknown` in `.pose` | — |
| OP-12 | D-119 makes the referee refuse a fragile object heavier than `WFS_FRAGILE_MASS_MAX_KG` (0.5 kg). Neither section 8.1 nor content.md 4.2 had a row for it. **Closed:** `EFBIG`, with a `why` that gives the mass and the cap in grams (D-122, FS-126; content.md 4.2 has the sentence). L5 implements it | Same errno as "Over payload"; the two are told apart by the `why` | — |
| OP-13 | Eyes detections are not clamped to `WFS_SAFE_WORKSPACE_MIN` and `WFS_SAFE_WORKSPACE_MAX`. L13 found 43 of 62,766 fuzzed detections outside the box (0.07%). A `git grep` on main finds the bound only in `qnx/common/config.h` and the docs, so no code owns it | Proposed owner: the tracker (L4) drops or flags a detection outside the box. **Needs a ruling** | — |

---

# 15. Worked examples

## 15.1 A successful move

```
$ ls -l /world/shelf/upper
drwxrwxr-x  2 alex mover  90 Dec 14 10:02 bracket
drwxrwxr-x  2 alex mover 140 Dec 14 10:02 gear
$ mv /world/shelf/upper/gear /world/orders/1043/
$ echo $?
0
$ ls /world/orders/1043
gear
$ stat -c %i /world/orders/1043/gear     # same inode as before the move
17
```

(Output is the intended form, not a capture. `stat` option syntax on QNX to be confirmed.)

## 15.2 A refusal and its reason

```
$ mv /world/shelf/lower/motor /world/orders/1043/
mv: /world/shelf/lower/motor: File too large
$ cat /world/.wfs/why
Refused: motor is 3.10 kg (source: prior, margin 50%); limit at that reach is 2.20 kg.
```

## 15.3 Good and bad implementation choices

| Situation | Bad | Good |
| --- | --- | --- |
| Object not seen for 3 s; a read arrives | Return `ESTALE` | Return the last value; `.seen` shows 3.0 |
| Same, but a write | Proceed with old data | `ESTALE` |
| Payload and permission both fail | Return whichever was coded first | Permission (`EACCES`): it is earlier in the fixed order |
| Grasp slips | Return 0 because "the command was executed" | `EIO`; tree corrected |
| Model renames `gear` to `cog` after the user renamed it `sprocket` | Name becomes `cog` | Stays `sprocket` |

---

# 16. Instructions for AI agents

- Implement requirements by ID. Put the ID in a comment above the code that satisfies it: `/* FS-49 */`.
- Do not invent behaviour for a case this spec does not cover. Add an open point and ask.
- A change that alters behaviour bumps the spec version; do not do it without a decision record.
- The errno table is protected by a contract test. Do not "improve" a mapping.
- When testing with a real tool reveals different behaviour from section 11, record it in `handover.md` and here.

---

# Related documents

| Document | Why you would open it |
| --- | --- |
| `design-doc.md` | Why each operation means what it means |
| `technical-doc.md` | Handler table and data structures |
| `flow.md` | The sequence behind each operation |
| `content.md` | The catalogue of commands, messages and rule verbs |
| `testing.md` | The test for each `FS-n` |
| `constraints.md` | Invariants this spec implements |
| `decisions.md` | Why objects are directories, why size is mass |
