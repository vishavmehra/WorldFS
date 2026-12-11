/* qnx/common/errmap.h -- the referee's check ids, in processing order, and their errno values.
 *
 * Order: docs/constraints.md 3.1 and design-doc 11.2. Errno per check: filesystem-spec 8.1
 * (constraint I-15). No QNX header: errno.h and the standard library only, so this builds on
 * the host. Header-only, so any process (tree, referee, plan) can include it with no link step.
 */
#ifndef WFS_ERRMAP_H
#define WFS_ERRMAP_H

#include <errno.h>
#include <stddef.h>

/* ---- Host-compat only; QNX defines these. -----------------------------------------------
 * The MinGW host lacks ESTALE. The fallback numbers follow Linux and collide with nothing
 * else the referee returns. Tests compare names (wfs_errno_name), never these numbers. */
#ifndef ESTALE
#define ESTALE 1116   /* not 116: ENETDOWN is 116 on the MinGW host; no host errno is this big */
#endif
// QNX 8.0 headers: ESTALE errno.h:162 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/e/errno.html] ESTALE exists in errno.h
#ifndef EHOSTUNREACH
#define EHOSTUNREACH 113
#endif
// QNX 8.0 headers: EHOSTUNREACH errno.h:200 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/e/errno.html] EHOSTUNREACH exists in errno.h
#ifndef ECANCELED
#define ECANCELED 125
#endif
// QNX 8.0 headers: ECANCELED errno.h:98 (built with qcc, not run). [docs https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/e/errno.html] ECANCELED exists in errno.h
#ifndef EMLINK
#define EMLINK 31
#endif
#ifndef ENOTEMPTY
#define ENOTEMPTY 39
#endif
#ifndef EROFS
#define EROFS 30
#endif
#ifndef EDQUOT
#define EDQUOT 49
#endif
// QNX 8.0 headers: EDQUOT errno.h:101 (built with qcc, not run). EDQUOT exists in errno.h as 49 "Disc quota exceeded"

/* The sixteen checks. The value is the check's number in design-doc 11.2, so the enum order
 * IS the processing order. Checks 3, 14 and 15 are judged elsewhere (tree and planner); they
 * keep their numbers so every process names a refusal the same way. */
typedef enum {
    WFS_CHECK_NONE = 0,
    WFS_CHECK_MODE = 1,
    WFS_CHECK_EXISTENCE = 2,
    WFS_CHECK_PERMISSION = 3,      /* wfs-tree */
    WFS_CHECK_FRESHNESS = 4,
    WFS_CHECK_AVAILABILITY = 5,
    WFS_CHECK_RULES = 6,
    WFS_CHECK_PAYLOAD = 7,
    WFS_CHECK_GRASPABLE = 8,
    WFS_CHECK_CLEAR = 9,
    WFS_CHECK_CAPACITY = 10,
    WFS_CHECK_LOAD = 11,
    WFS_CHECK_FIT = 12,
    WFS_CHECK_STABILITY = 13,
    WFS_CHECK_REACH = 14,          /* wfs-plan */
    WFS_CHECK_PATH = 15,           /* wfs-plan */
    WFS_CHECK_QUOTA = 16,          /* wfs-referee, last in its chain (P1-12, quota.h) */
    WFS_CHECK_COUNT = 17
} wfs_check_e;

/* DECISION FOR THE USER: the errno of the quota check. filesystem-spec 8.1 has no row for it.
 * EACCES is the row for "a site rule denies this caller" (FS-91). The alternative is EDQUOT
 * ("Disc quota exceeded", QNX errno.h:101), which needs a row in the spec, one in content.md
 * and one in the helper's errno table. Changing this one define switches the verdict, the audit
 * line and every test that names it. CONFIG-REQUEST: keep here or move to config.h. */
#define WFS_ERR_QUOTA       EACCES

/* Short names for the 16-byte check field of the judge reply, audit lines and events. */
static inline const char *wfs_check_name(wfs_check_e c) {
    static const char *const names[WFS_CHECK_COUNT] = {
        "none", "mode", "existence", "permission", "freshness", "availability", "rules",
        "payload", "graspable", "clear", "capacity", "load", "fit", "stability", "reach", "path",
        "quota"};
    return ((unsigned)c < WFS_CHECK_COUNT) ? names[c] : "none";
}

/* The errno a check returns, filesystem-spec 8.1. Two checks have a second errno in specific
 * situations; those are WFS_ERR_STOPPED and WFS_ERR_RULE_LIMIT below. */
static inline int wfs_check_errno(wfs_check_e c) {
    switch (c) {
    case WFS_CHECK_MODE:         return EROFS;
    case WFS_CHECK_EXISTENCE:    return ENOENT;
    case WFS_CHECK_PERMISSION:   return EACCES;
    case WFS_CHECK_FRESHNESS:    return ESTALE;
    case WFS_CHECK_AVAILABILITY: return EBUSY;
    case WFS_CHECK_RULES:        return EACCES;
    case WFS_CHECK_PAYLOAD:      return EFBIG;
    case WFS_CHECK_GRASPABLE:    return ERANGE;
    case WFS_CHECK_CLEAR:        return ENOTEMPTY;
    case WFS_CHECK_CAPACITY:     return ENOSPC;
    case WFS_CHECK_LOAD:         return ENOSPC;
    case WFS_CHECK_FIT:          return ENOSPC;
    case WFS_CHECK_STABILITY:    return ENOSPC;
    case WFS_CHECK_REACH:        return ERANGE;
    case WFS_CHECK_PATH:         return EHOSTUNREACH;
    case WFS_CHECK_QUOTA:        return WFS_ERR_QUOTA;
    default:                     return 0;
    }
}

/* Emergency stop latched: the mode check returns this instead of EROFS (spec 8.1: ECANCELED
 * is "world stopped"). A site `limit` rule that is exceeded returns ENOSPC from the load
 * check, a `deny` or closed zone returns EACCES from the rules check (content.md 4.2). */
#define WFS_ERR_STOPPED     ECANCELED
#define WFS_ERR_RULE_LIMIT  ENOSPC

/* Errno value to its symbolic name, for logs and for tests that must not compare raw numbers. */
static inline const char *wfs_errno_name(int err) {
    static const struct { int v; const char *n; } t[] = {
        {0, "OK"}, {EPERM, "EPERM"}, {ENOENT, "ENOENT"}, {EIO, "EIO"}, {EACCES, "EACCES"},
        {EBUSY, "EBUSY"}, {EEXIST, "EEXIST"}, {ENOTDIR, "ENOTDIR"}, {EINVAL, "EINVAL"},
        {EFBIG, "EFBIG"}, {ENOSPC, "ENOSPC"}, {EROFS, "EROFS"}, {EMLINK, "EMLINK"},
        {ERANGE, "ERANGE"}, {ENOTEMPTY, "ENOTEMPTY"}, {EHOSTUNREACH, "EHOSTUNREACH"},
        {ESTALE, "ESTALE"}, {ECANCELED, "ECANCELED"}, {EAGAIN, "EAGAIN"}, {EINTR, "EINTR"},
        {EDQUOT, "EDQUOT"}};
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        if (t[i].v == err) {
            return t[i].n;
        }
    }
    return "EUNKNOWN";
}

#endif /* WFS_ERRMAP_H */
