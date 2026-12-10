/* qnx/referee/quota.h -- kilograms moved per hour per user (P1-12, pure).
 *
 * docs/features.md P1-12 says "Kilograms moved per hour per user. Fair sharing". The design:
 *
 *   - A sliding window of WFS_QUOTA_WINDOW_S seconds, kept as WFS_QUOTA_BUCKETS one-minute
 *     buckets per user. The window is the current minute and the 60 before it (61 buckets), so a
 *     charge counts for between 3601 and 3660 seconds: the ledger can only OVER-count by up to
 *     one minute and never lets a user move more than the limit in any real hour. (With 60
 *     buckets it would UNDER-count by up to a minute; the model check in the test found that.)
 *     Fixed memory, no allocation, no clock read: the caller passes time.
 *   - The unit is the raw mass of what the arm carries (the object and what is in it), not the
 *     referee's treated mass: it is "kilograms moved", and the margins are for the payload check.
 *   - A limit of 0 is "no quota". Every user has the default limit unless quota_set_limit()
 *     gave that uid its own (0 there too: operators, say). The limit is the most the window may
 *     hold, so a move is refused when used + mass would be MORE than the limit.
 *   - quota_check() only looks (a dry run, `wfs plan`). quota_charge() checks and charges in one
 *     step, which the tree calls when it queues a real move: charging at queue time, not at the
 *     end, stops a user from queueing twenty moves that each saw an empty ledger. quota_refund()
 *     gives the kilograms back when a charged move never happened (refused later, cancelled, or
 *     failed before the arm left).
 *   - Where it runs: it is the 16th check, WFS_CHECK_QUOTA, last in wfs-referee's chain
 *     (quota_check.c), so a move that is physically impossible says so first; the fixed order
 *     of FS-110 is not changed for the 15 that exist. The tree charges the ledger when it
 *     queues the move (quota_charge); the referee only looks.
 *
 * Errno: filesystem-spec 8.1 has no row for it. WFS_ERR_QUOTA (errmap.h) is EACCES, the row for
 * "a site rule denies this caller" (FS-91). DECISION FOR THE USER: EDQUOT ("Disc quota
 * exceeded", QNX errno.h:101) would need a row in the spec, one in content.md and one in the
 * helper's errno table. Changing the one define in errmap.h switches it.
 */
#ifndef WFS_QUOTA_H
#define WFS_QUOTA_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>

#include "errmap.h"     /* WFS_ERR_QUOTA, WFS_CHECK_QUOTA */

/* CONFIG-REQUEST: move to config.h. The window, in seconds: one hour. */
#define WFS_QUOTA_WINDOW_S   3600
/* CONFIG-REQUEST: move to config.h. One bucket, in seconds: a charge ages out within a bucket
 * after the exact hour. WFS_QUOTA_WINDOW_S must be a whole number of buckets. */
#define WFS_QUOTA_BUCKET_S   60
/* CONFIG-REQUEST: move to config.h. Users with a charge in the window or their own limit at
 * once. WFS_CTL_CALLERS_MAX is 16 for the same reason: a bench has a handful of users. */
#define WFS_QUOTA_USERS_MAX  16
/* The errno of a refusal, WFS_ERR_QUOTA, is defined in errmap.h with the other checks. */
/* The check name for the verdict, the audit line and the events. */
#define WFS_QUOTA_CHECK_NAME "quota"

/* One more than the window holds, so the oldest bucket always covers the whole exact window. */
#define WFS_QUOTA_BUCKETS    (WFS_QUOTA_WINDOW_S / WFS_QUOTA_BUCKET_S + 1)
_Static_assert(WFS_QUOTA_WINDOW_S % WFS_QUOTA_BUCKET_S == 0, "the window is whole buckets");

typedef struct {
    uint32_t uid;
    uint8_t  in_use;
    uint8_t  has_limit;               /* 1: limit_kg is this user's own                    */
    uint8_t  _pad[2];
    double   limit_kg;                /* the user's own limit, when has_limit; 0 = none    */
    uint64_t idx[WFS_QUOTA_BUCKETS];  /* minute number a bucket holds                      */
    double   kg[WFS_QUOTA_BUCKETS];   /* kilograms charged in that minute                  */
} quota_user_t;

typedef struct {
    double       default_kg;          /* limit of a user without their own; 0 = none       */
    uint64_t     newest;              /* newest minute charged: the clock never goes back  */
    quota_user_t u[WFS_QUOTA_USERS_MAX];
} quota_ledger_t;

typedef struct {
    int      refused;                 /* 1: the move is over the limit (or the ledger is full) */
    int      full;                    /* 1: refused because no slot was left for a new user    */
    int      never;                   /* 1: refused and the move alone is over the limit       */
    double   used_kg;                 /* moved in the window so far                            */
    double   limit_kg;                /* the limit that applied; 0 = none                      */
    double   mass_kg;                 /* what this move adds                                   */
    uint32_t retry_s;                 /* seconds until it would fit, if it ever will; else 0   */
} quota_verdict_t;

/* An empty ledger. default_kg_per_hour 0 means "no quota unless a uid has its own". A negative
 * or NaN default is read as 0 (no quota): a bad number must not lock everyone out. */
void quota_init(quota_ledger_t *l, double default_kg_per_hour);

/* Gives uid its own limit (0 = none). Returns 0, or -1 for a NULL ledger, a negative, NaN or
 * infinite limit, or no slot left for a new uid. A slot with its own limit is never reclaimed. */
int quota_set_limit(quota_ledger_t *l, uint32_t uid, double kg_per_hour);

/* Kilograms moved by uid in the window ending at now_s (seconds on any steady clock; the same
 * clock for every call). 0 for an unknown uid or a NULL ledger. */
double quota_used(const quota_ledger_t *l, uint32_t uid, uint64_t now_s);

/* Would mass_kg fit? Changes nothing. Returns 0, or WFS_ERR_QUOTA (v->refused set), or EINVAL
 * for a NULL argument or a mass that is negative, NaN or infinite. v may be NULL. */
int quota_check(const quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t now_s,
                quota_verdict_t *v);

/* quota_check(), and when it passes, charges mass_kg to uid at now_s. A new user needs a slot:
 * when none is free or reclaimable the move is refused with v->full set. Same returns. */
int quota_charge(quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t now_s,
                 quota_verdict_t *v);

/* Takes mass_kg back from the bucket that now charged_at_s fell in, if that minute is still
 * in the window; never below zero. Returns 0, or -1 when there was nothing to take it from. */
int quota_refund(quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t charged_at_s,
                 uint64_t now_s);

/* The refusal sentence of content.md 4.1's shape, for the caller's `why`:
 *   "<user> has moved <used> kg in the last hour. The limit is <limit> kg an hour and <obj>
 *    adds <mass> kg.\n"
 * PLACEHOLDER: content.md 4.2 has no row for a quota refusal; this is the sentence I propose.
 * A full ledger has its own PLACEHOLDER sentence. Returns the length, or -1 for NULL arguments. */
int quota_format_why(char *buf, size_t len, const char *user, const char *obj,
                     const quota_verdict_t *v);

#endif /* WFS_QUOTA_H */
