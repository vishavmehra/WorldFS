/* qnx/tree/audit.h -- one line of /world/.wfs/log (pure; docs/content.md section 7.2).
 *
 *   <ISO date-time with offset> <user> <result> <op> <src> -> <dst> [<duration> s] [<errno name>]
 *
 * The result word is padded to 7 and the user to 6, so the columns line up (content.md). The
 * line has no trailing newline. Control bytes in any field become '?' (log injection).
 *
 * NOTE: filesystem-spec FS-121 and technical-doc 3.6 give a different line format
 * (uid=... pid=... op=... verdict=...). This module follows content.md, as the lane brief says.
 */
#ifndef WFS_AUDIT_H
#define WFS_AUDIT_H

#include <stddef.h>

#include <errno.h>
#ifndef ESTALE
/* Host build only: MinGW has no ESTALE and every small number is taken. QNX defines it. */
#define ESTALE 1116
#endif

typedef struct {
    int year, mon, day;       /* mon 1..12, day 1..31 */
    int hour, min, sec;
    int utc_off_min;          /* +330 for +05:30 */
} wfs_civil_t;

typedef enum { AUDIT_OK, AUDIT_REFUSED, AUDIT_FAILED } audit_result_e;

typedef struct {
    wfs_civil_t    when;
    const char    *user;      /* login name                          */
    audit_result_e result;
    const char    *op;        /* "mv", "rm", "chmod", ...            */
    const char    *src;       /* path below /world, no leading slash */
    const char    *dst;       /* NULL or "" when the op has none     */
    double         dur_s;     /* negative: not shown                 */
    const char    *errname;   /* "EFBIG" ...; NULL or "" when none   */
} audit_rec_t;

/* Formats rec into buf (n bytes, NUL-terminated). Returns the length stored; a line too long
 * for buf is cut, never overrun. Returns 0 and writes "" for bad arguments. */
int audit_format(char *buf, size_t n, const audit_rec_t *rec);

/* "ok", "refused", "failed". */
const char *audit_result_word(audit_result_e result);

/* The errno name for every code in filesystem-spec 8.1 ("EFBIG"); NULL if not one of them. */
const char *audit_errno_name(int err);

#endif /* WFS_AUDIT_H */
