/* qnx/referee/quota_check.h -- check 16, the kilograms-per-hour quota (P1-12; quota.h). Header
 * only, included by checks.c, so no process or test needs another source file for it. Pure logic.
 * It only looks at the ledger (through rq->quota_look): the process that owns the ledger charges
 * it after a real move is approved, so a dry run (`wfs plan`) and a what-if never use an hour. */
#ifndef WFS_QUOTA_CHECK_H
#define WFS_QUOTA_CHECK_H

#include <stdio.h>

#include "judge.h"
#include "why.h"

static inline int chk_quota(judge_t *j, referee_verdict_t *v) {
    const referee_request_t *rq = j->rq;
    quota_verdict_t q;
    v->carried_kg = j->carried_kg;
    if (rq->quota == NULL || rq->quota_look == NULL) {
        return 0;                               /* no ledger: no quota */
    }
    /* now is the monotonic clock in nanoseconds; the ledger counts seconds. */
    int rc = rq->quota_look(rq->quota, rq->msg.uid, j->carried_kg, j->now / 1000000000ull, &q);
    if (rc == 0) {
        return 0;
    }
    v->err = wfs_check_errno(WFS_CHECK_QUOTA);
    v->check_id = WFS_CHECK_QUOTA;
    snprintf(v->check, sizeof v->check, "%s", wfs_check_name(WFS_CHECK_QUOTA));
    if (rc != WFS_ERR_QUOTA) {                  /* a mass that is not a number: fail closed */
        snprintf(v->why, sizeof v->why, "The quota check cannot read the mass of %s.\n",
                 j->obj->name);
        return v->err;
    }
    char who[24];
    snprintf(who, sizeof who, "uid %u", (unsigned)rq->msg.uid);
    why_format_quota(v->why, sizeof v->why, who, j->obj->name, q.used_kg, q.limit_kg, q.mass_kg);
    return v->err;
}

#endif /* WFS_QUOTA_CHECK_H */
