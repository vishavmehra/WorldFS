/* qnx/common/conf.h -- read "key value" settings from a text buffer (pure).
 *
 * The file is /etc/worldfs.conf (docs/env.template.md 4.1): one "key value" per line. The
 * brief also accepts "key = value". The docs use no quotes, so this reader has none.
 *
 *   # a comment line
 *   mount            /world
 *   host_addr        10.0.2.2        # a comment after the value
 *   names_file     = /var/worldfs/names
 *
 * Key: letters, digits, '_', '.', '-'. Value: the rest of the line, trimmed (it may hold
 * spaces). '#' starts a comment at the start of a line or after white space; a '#' inside a
 * word stays in the value. A line that does not parse, or holds a NUL byte, is skipped. If a
 * key appears twice the FIRST line wins (the docs' sketch stops at the first match).
 * Start-up code only: never call it from a real-time loop.
 */
#ifndef WFS_CONF_H
#define WFS_CONF_H

#include <stddef.h>

#define CONF_OK        0
#define CONF_NOKEY    (-1)   /* the key is not in the buffer                          */
#define CONF_E_ARG    (-2)   /* NULL pointer or empty out buffer                      */
#define CONF_E_SIZE   (-3)   /* the value does not fit out; out is ""                 */
#define CONF_E_SYNTAX (-4)   /* conf_get_int: the value is not a whole number         */

/* Copies the value of key into out (NUL-terminated). */
int conf_get(const char *buf, size_t len, const char *key, char *out, size_t out_sz);

/* The value of key as a decimal integer (optional sign), checked for overflow. */
int conf_get_int(const char *buf, size_t len, const char *key, long *out);

/* Reads a whole file into buf (at most buf_sz bytes). Returns the length, or -1 if the file
 * cannot be read or is larger than buf_sz. */
long conf_read_file(const char *path, char *buf, size_t buf_sz);

#endif /* WFS_CONF_H */
