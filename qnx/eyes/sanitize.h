/* qnx/eyes/sanitize.h -- model label -> safe file name (pure).
 *
 * PROTECTED contract (docs/constraints.md I-11, technical-doc 5.18). A label comes from a model
 * and is untrusted: it must never reach a path, a shell or a format string as it is.
 *
 * Every function here writes only to the caller's buffer, calls nothing but libc string
 * helpers and allocates nothing. The guard is tests/contracts/c_sanitize.c.
 */
#ifndef WFS_SANITIZE_H
#define WFS_SANITIZE_H

#include <stddef.h>

#include "config.h"
#include "shm.h"

/* Joins a base name and its number: gear, gear.2, gear.3 (FS-7: the second and later objects of
 * a class get .2, .3). sanitize_label never emits '.', so a numbered name cannot equal the
 * base name of another label. */
#define WFS_NAME_SUFFIX_SEP '.'

/* A suffix is the separator plus at most 10 digits. The base is at most WFS_LABEL_MAX, so a
 * numbered name always fits and never needs truncating. */
_Static_assert(WFS_LABEL_MAX + 1 + 10 <= WFS_NAME_LEN - 1, "label plus suffix must fit a name");

/* Lower-cases in[0..in_len) and keeps a-z 0-9. Every other byte (dot, slash, control byte,
 * NUL, any byte of 0x80 or above) becomes one hyphen; hyphens never repeat and never lead or
 * trail. Result is at most WFS_LABEL_MAX characters and fits out_sz including the NUL.
 * Returns the length. 0 means nothing usable was left (out is ""). */
size_t sanitize_label(const char *in, size_t in_len, char *out, size_t out_sz);

/* 1 if name has 1..max_len characters, starts with [a-z0-9] and continues with [a-z0-9.-]
 * (FS-6). Used by the tests and by the name-table parser to refuse a hostile file. */
int sanitize_name_ok(const char *name, size_t max_len);

/* 1 if name is one the tree keeps for itself at the top level. */
int sanitize_is_reserved(const char *name);

/* Label to a unique, valid name. Falls back to cls (sanitised), then to "unknown". Appends
 * .2, .3 ... until the name differs from every string in existing[] (NULL entries are
 * ignored) and from the reserved names. out holds WFS_NAME_LEN bytes.
 * Returns 0, or -1 if out is NULL. Otherwise out always holds a valid, unique name. */
int sanitize_make_name(const char *label, size_t label_len, const char *cls,
                       const char *const *existing, size_t n_existing, char *out);

#endif /* WFS_SANITIZE_H */
