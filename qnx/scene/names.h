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
#define NAMES_E_FULL    (-2)    /* every entry is user-named; none may be evicted */
#define NAMES_E_IO      (-3)    /* the file could not be read or written        */
#define NAMES_E_ARG     (-4)    /* bad argument, or text too large for the buffer */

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

/* Inserts the entry, or replaces the one with the same id. When the table is full the oldest
 * entry that is not user-named is dropped to make room; NAMES_E_FULL if there is none.
 * The entry must pass the same checks as a parsed line: otherwise NAMES_E_PARSE. */
int names_set(wfs_name_table_t *t, const wfs_name_entry_t *e);

/* Parses text[0..len). Blank lines and lines starting with '#' are skipped. Returns the number
 * of entries, or NAMES_E_PARSE with *err_line set to the 1-based line; the table is then left
 * empty (a damaged file is not half trusted). Names and classes are checked against the name
 * pattern, so a hand-edited file cannot smuggle in "../x". err_line may be NULL. */
int names_parse(wfs_name_table_t *t, const char *text, size_t len, int *err_line);

/* Writes the text form, header line first. Returns its length, or -1 if buf is too small. */
int names_format(const wfs_name_table_t *t, char *buf, size_t n);

/* Atomic as far as the host allows: write path.tmp, then rename() it over path. */
int names_save(const wfs_name_table_t *t, const char *path);

/* Reads path. A missing file is NAMES_NOFILE with an empty table; a damaged one is
 * NAMES_E_PARSE (err_line as for names_parse). */
int names_load(wfs_name_table_t *t, const char *path, int *err_line);

#endif /* WFS_NAMES_H */
