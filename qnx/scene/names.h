/* qnx/scene/names.h -- the persistent name table (technical-doc 3.5, decision D-32).
 *
 * One entry per object identity, so names, owners and modes survive a restart of wfs-scene
 * (FS-8, FS-36, FS-39, FS-118). Plain text, one line per identity:
 *
 *   # id  name       class     uid  gid  mode  user_named
 *   17    gear       gear      1001 100  0664  0
 *
 * This file is plain C stdio and buffers: it builds and tests on the host. The table is a fixed
 * array; nothing is allocated.
 */
#ifndef WFS_NAMES_H
#define WFS_NAMES_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

#define WFS_NAMES_MAX       (2 * WFS_MAX_OBJECTS)   /* identities remembered              */
#define WFS_NAMES_FILE_MAX  16384                   /* bytes of the text form, with room  */

#define NAMES_OK         0
#define NAMES_NOFILE     1      /* load: no file yet; the table is empty        */
#define NAMES_E_PARSE   (-1)    /* a line is malformed                          */
#define NAMES_E_FULL    (-2)    /* full; no entry may go (user-named or in the scene) */
#define NAMES_E_IO      (-3)    /* the file could not be read or written        */
#define NAMES_E_ARG     (-4)    /* bad argument, or text too large for the buffer */
#define NAMES_E_DUP     (-5)    /* another identity already holds this name (FS-7; SEC-13) */
#define NAMES_E_USERNAMED (-6)  /* a model's name may not replace a user's (FS-9; SEC-79) */

typedef struct {
    uint32_t id;                    /* the object's permanent id (FS-12)       */
    char     name[WFS_NAME_LEN];
    char     cls[WFS_CLASS_LEN];
    uint32_t uid, gid, mode;
    uint8_t  user_named;            /* 1: a person named it; a model may not rename it (FS-9) */
    uint8_t  _pad[3];
} wfs_name_entry_t;

typedef struct {
    uint32_t         n;
    wfs_name_entry_t e[WFS_NAMES_MAX];   /* oldest first */
} wfs_name_table_t;

void names_init(wfs_name_table_t *t);

const wfs_name_entry_t *names_find(const wfs_name_table_t *t, uint32_t id);

/* Inserts the entry, or replaces the one with the same id. The entry must pass the same checks
 * as a parsed line: otherwise NAMES_E_PARSE. A name that is empty, starts with '.' (FS-10), is
 * "by-class" or "by-color" (FS-5), or is not the FS-6 pattern is refused that way. A name another
 * identity already holds is NAMES_E_DUP (SEC-13): names are unique in the whole world (FS-7), so
 * they are unique within one parent too. Get a free name from names_make_name.
 *
 * A user-named entry (FS-9: the person's rename wins) is never replaced by one with
 * user_named 0: NAMES_E_USERNAMED, and the table is unchanged (SEC-79). A person may rename a
 * model's name, and may rename their own.
 *
 * names_set never makes room: a full table is NAMES_E_FULL for a new id. It cannot know which
 * objects are in the scene, and dropping the name of a live one breaks FS-8 (SEC-85). */
int names_set(wfs_name_table_t *t, const wfs_name_entry_t *e);

/* As names_set, but a full table drops the oldest entry that is neither user-named nor in
 * live[0..n_live), the ids of the objects in the scene now; NAMES_E_FULL if there is none and
 * the table is unchanged. A NULL live list with n_live 0 says the scene has none. */
int names_set_live(wfs_name_table_t *t, const wfs_name_entry_t *e, const uint32_t *live,
                   size_t n_live);

/* Parses text[0..len). Blank lines and lines starting with '#' are skipped. Returns the number
 * of entries, or NAMES_E_PARSE with *err_line set to the 1-based line; the table is then left
 * empty (a damaged file is not half trusted). Names and classes are checked against the name
 * pattern, so a hand-edited file cannot smuggle in "../x"; a reserved name or a name held by two
 * identities is a damaged line too. err_line may be NULL. */
int names_parse(wfs_name_table_t *t, const char *text, size_t len, int *err_line);

/* The one door to a new name (SEC-13). Turns a model label into a valid name that no other
 * identity in the table holds and that is not a reserved name: sanitised, then .2, .3 ... until
 * it is free. The entry with this id, if any, does not count (a rename may keep its name). Falls
 * back to the class, then to "unknown". out holds WFS_NAME_LEN bytes. Returns 0, or
 * NAMES_E_ARG for a NULL table or out. A name from here always passes names_set. */
int names_make_name(const wfs_name_table_t *t, uint32_t id, const char *label, size_t label_len,
                    const char *cls, char *out);

/* As names_make_name, and the names of the places and zones in the same directory as the
 * object, the entries of places[0..n_places) whose parent_id is parent_id (0 is the root), are
 * taken too. The resolver lets a place or zone beat an object of the same name, so an object
 * named "left" next to the zone bench/left could never be reached; it becomes "left.2" (SEC-81).
 * places may be NULL. */
int names_make_name_in(const wfs_name_table_t *t, uint32_t id, const char *label,
                       size_t label_len, const char *cls, const wfs_place_t *places,
                       uint32_t n_places, uint32_t parent_id, char *out);

/* ---- deterministic names at boot --------------------------------------------------------
 *
 * Every track confirmed within WFS_NAMES_SETTLE_MS of the scene's start is named as ONE batch,
 * when the window closes, in the order of the demo layout: its place's index in the places
 * list (the shelf before the orders), then its row (y, in bands of WFS_NAMES_ROW_M, so sensor
 * noise cannot swap two objects of one row), then x, then id. The first gear on the upper shelf
 * is then "gear" on every boot. A track confirmed after the window is named at once, in the
 * order it was confirmed, as before. The 3 s window is 9 times the 0.33 s a track needs to
 * confirm (WFS_TRACK_CONFIRM_HITS at WFS_CAM_FPS), enough for dropped frames and for a replayed
 * or local model to label every object; a live hosted model, which may take up to
 * WFS_COPROC_TIMEOUT_MS (5 s), would need the window raised to 5000. */
#define WFS_NAMES_SETTLE_MS  3000      /* CONFIG-REQUEST: move to config.h */
#define WFS_NAMES_ROW_M      0.02      /* CONFIG-REQUEST: move to config.h */
#define NAMES_NO_PLACE       UINT32_MAX

/* One confirmed track in the scene; it may already have a name. */
typedef struct {
    uint32_t    id;             /* the track's permanent id */
    const char *cls;            /* what the model called it; NULL or "" when it said nothing */
    uint32_t    place_rank;     /* index of its place in the places list, NAMES_NO_PLACE if none */
    double      x, y;           /* where it stands, metres, world frame (NaN sorts last) */
    uint64_t    confirmed_ns;   /* when its track was confirmed */
} names_cand_t;

/* Index in places[0..n) of the place with this id (an object's parent_id), or NAMES_NO_PLACE
 * for 0, an unknown id and a NULL list. */
uint32_t names_place_rank(const wfs_place_t *places, uint32_t n, uint32_t parent_id);

/* Names the candidates that are due at now_ns, into t, owned by uid, gid and mode. c lists every
 * track in the scene now, named or not: a candidate the table already names is skipped, and so
 * is one confirmed after now_ns. Those confirmed before start_ns + WFS_NAMES_SETTLE_MS wait
 * for the window to close; then they are named together in the batch order above. The rest are
 * named at once in the order (confirmed_ns, id). Returns how many were named, or NAMES_E_ARG
 * (NULL table, more than WFS_MAX_OBJECTS candidates), or the error names_set_live gave: the ones
 * named before it stay.
 *
 * A name is never reused (names_make_name), and it is never the name of a place or zone in the
 * object's own directory (names_make_name_in; places[0..n_places) is the place list that
 * place_rank indexes, NULL for none, SEC-81). When the table is full, only an entry whose id is
 * not in c is dropped to make room, so a live object never loses its name (SEC-85). */
int names_assign(wfs_name_table_t *t, const names_cand_t *c, size_t n, const wfs_place_t *places,
                 uint32_t n_places, uint64_t start_ns, uint64_t now_ns, uint32_t uid,
                 uint32_t gid, uint32_t mode);

/* Writes the text form, header line first. Returns its length, or -1 if buf is too small. */
int names_format(const wfs_name_table_t *t, char *buf, size_t n);

/* Atomic as far as the host allows: write path.tmp, then rename() it over path. */
int names_save(const wfs_name_table_t *t, const char *path);

/* Reads path. A missing file is NAMES_NOFILE with an empty table; a damaged one is
 * NAMES_E_PARSE (err_line as for names_parse). */
int names_load(wfs_name_table_t *t, const char *path, int *err_line);

#endif /* WFS_NAMES_H */
