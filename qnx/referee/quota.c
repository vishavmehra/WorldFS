/* qnx/referee/quota.c -- kilograms moved per hour per user (pure; see quota.h). */
#include "quota.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "why.h"

#define EPS 1e-9      /* a move that adds up to exactly the limit is allowed */

static uint64_t minute_of(uint64_t now_s) {
    return now_s / WFS_QUOTA_BUCKET_S;
}

/* The minute the window ends in. The clock may step back (a re-sync, a restart of the time
 * source); the ledger then keeps the newest minute it has seen, so nothing it charged ages out
 * early. */
static uint64_t current_minute(const quota_ledger_t *l, uint64_t now_s) {
    uint64_t m = minute_of(now_s);
    return m > l->newest ? m : l->newest;
}

void quota_init(quota_ledger_t *l, double default_kg_per_hour) {
    if (l == NULL) {
        return;
    }
    memset(l, 0, sizeof *l);
    l->default_kg = (isfinite(default_kg_per_hour) && default_kg_per_hour > 0.0)
                        ? default_kg_per_hour : 0.0;
}

/* Kilograms of u in the window that ends in minute cur. */
static double window_kg(const quota_user_t *u, uint64_t cur) {
    double sum = 0.0;
    for (int s = 0; s < WFS_QUOTA_BUCKETS; s++) {
        if (u->idx[s] <= cur && cur - u->idx[s] < WFS_QUOTA_BUCKETS) {
            sum += u->kg[s];
        }
    }
    return sum;
}

static const quota_user_t *find_user(const quota_ledger_t *l, uint32_t uid) {
    for (int i = 0; i < WFS_QUOTA_USERS_MAX; i++) {
        if (l->u[i].in_use && l->u[i].uid == uid) {
            return &l->u[i];
        }
    }
    return NULL;
}

/* The slot of uid, or a free one, or one whose whole window has aged out and that has no limit of
 * its own (reclaimed). NULL when every slot is busy. A new slot is zeroed. */
static quota_user_t *slot_for(quota_ledger_t *l, uint32_t uid, uint64_t cur) {
    quota_user_t *spare = NULL;
    for (int i = 0; i < WFS_QUOTA_USERS_MAX; i++) {
        quota_user_t *u = &l->u[i];
        if (u->in_use && u->uid == uid) {
            return u;
        }
        if (spare == NULL && (!u->in_use || (!u->has_limit && window_kg(u, cur) <= 0.0))) {
            spare = u;
        }
    }
    if (spare != NULL) {
        memset(spare, 0, sizeof *spare);
        spare->in_use = 1;
        spare->uid = uid;
    }
    return spare;
}

int quota_set_limit(quota_ledger_t *l, uint32_t uid, double kg_per_hour) {
    if (l == NULL || !isfinite(kg_per_hour) || kg_per_hour < 0.0) {
        return -1;
    }
    quota_user_t *u = slot_for(l, uid, current_minute(l, 0));
    if (u == NULL) {
        return -1;
    }
    u->has_limit = 1;
    u->limit_kg = kg_per_hour;
    return 0;
}

static double limit_of(const quota_ledger_t *l, const quota_user_t *u) {
    return (u != NULL && u->has_limit) ? u->limit_kg : l->default_kg;
}

double quota_used(const quota_ledger_t *l, uint32_t uid, uint64_t now_s) {
    const quota_user_t *u = (l != NULL) ? find_user(l, uid) : NULL;
    return u != NULL ? window_kg(u, current_minute(l, now_s)) : 0.0;
}

/* Seconds from now until the oldest buckets have left enough for mass to fit, or 0 if it never
 * will. A bucket of minute m is out of the window at the start of minute m + WFS_QUOTA_BUCKETS,
 * so the bucket that is `age` minutes old leaves at the start of minute cur - age + BUCKETS. */
static uint32_t retry_after(const quota_user_t *u, uint64_t cur, uint64_t now_s, double used,
                            double mass, double limit) {
    double freed = 0.0;
    if (mass > limit + EPS) {
        return 0;
    }
    for (int age = WFS_QUOTA_BUCKETS - 1; age >= 0; age--) {
        for (int s = 0; s < WFS_QUOTA_BUCKETS; s++) {
            if (u->idx[s] <= cur && cur - u->idx[s] == (uint64_t)age) {
                freed += u->kg[s];
            }
        }
        if (freed > 0.0 && used - freed + mass <= limit + EPS) {
            uint64_t out_at = (cur - (uint64_t)age + WFS_QUOTA_BUCKETS) * WFS_QUOTA_BUCKET_S;
            return out_at > now_s ? (uint32_t)(out_at - now_s) : 1u;
        }
    }
    return 0;
}

int quota_check(const quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t now_s,
                quota_verdict_t *v) {
    quota_verdict_t local;
    quota_verdict_t *r = (v != NULL) ? v : &local;
    memset(r, 0, sizeof *r);
    if (l == NULL || !isfinite(mass_kg) || mass_kg < 0.0) {
        return EINVAL;
    }
    const quota_user_t *u = find_user(l, uid);
    uint64_t cur = current_minute(l, now_s);
    r->mass_kg = mass_kg;
    r->limit_kg = limit_of(l, u);
    r->used_kg = (u != NULL) ? window_kg(u, cur) : 0.0;
    if (r->limit_kg <= 0.0 || r->used_kg + mass_kg <= r->limit_kg + EPS) {
        return 0;
    }
    r->refused = 1;
    r->never = mass_kg > r->limit_kg + EPS;
    r->retry_s = (u != NULL) ? retry_after(u, cur, now_s, r->used_kg, mass_kg, r->limit_kg) : 0;
    return WFS_ERR_QUOTA;
}

int quota_charge(quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t now_s,
                 quota_verdict_t *v) {
    quota_verdict_t local;
    quota_verdict_t *r = (v != NULL) ? v : &local;
    int rc = quota_check(l, uid, mass_kg, now_s, r);
    if (rc != 0) {
        return rc;
    }
    if (r->limit_kg <= 0.0) {
        return 0;                          /* no quota for this user: nothing to account for */
    }
    uint64_t cur = current_minute(l, now_s);
    quota_user_t *u = slot_for(l, uid, cur);
    if (u == NULL) {                       /* no room to remember a new user: do not guess */
        r->refused = 1;
        r->full = 1;
        return WFS_ERR_QUOTA;
    }
    int s = (int)(cur % WFS_QUOTA_BUCKETS);
    if (u->idx[s] != cur) {
        u->idx[s] = cur;                   /* the slot held an old minute: it starts again */
        u->kg[s] = 0.0;
    }
    u->kg[s] += mass_kg;
    l->newest = cur;
    return 0;
}

int quota_refund(quota_ledger_t *l, uint32_t uid, double mass_kg, uint64_t charged_at_s,
                 uint64_t now_s) {
    quota_user_t *u = NULL;
    uint64_t cur, m = minute_of(charged_at_s);
    if (l == NULL || !isfinite(mass_kg) || mass_kg < 0.0) {
        return -1;
    }
    for (int i = 0; i < WFS_QUOTA_USERS_MAX && u == NULL; i++) {
        if (l->u[i].in_use && l->u[i].uid == uid) {
            u = &l->u[i];
        }
    }
    cur = current_minute(l, now_s);
    if (u == NULL || m > cur || cur - m >= WFS_QUOTA_BUCKETS ||
        u->idx[m % WFS_QUOTA_BUCKETS] != m) {
        return -1;
    }
    double *kg = &u->kg[m % WFS_QUOTA_BUCKETS];
    *kg = (*kg > mass_kg) ? *kg - mass_kg : 0.0;
    return 0;
}

int quota_format_why(char *buf, size_t len, const char *user, const char *obj,
                     const quota_verdict_t *v) {
    char used[24], limit[24], mass[24];
    if (buf == NULL || len == 0 || user == NULL || obj == NULL || v == NULL) {
        return -1;
    }
    if (v->full) {
        /* PLACEHOLDER sentence: content.md 4.2 has no row for it. */
        return snprintf(buf, len, "The quota ledger holds %d users who have all moved parts in "
                        "the last hour. Try again later.\n", WFS_QUOTA_USERS_MAX);
    }
    why_format_number(used, sizeof used, v->used_kg);
    why_format_number(limit, sizeof limit, v->limit_kg);
    why_format_number(mass, sizeof mass, v->mass_kg);
    /* PLACEHOLDER sentence: content.md 4.2 has no row for a quota refusal. */
    return snprintf(buf, len, "%s has moved %s kg in the last hour. The limit is %s kg an hour and "
                    "%s adds %s kg.\n", user, used, limit, obj, mass);
}
