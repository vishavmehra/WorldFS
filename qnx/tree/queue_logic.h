/* qnx/tree/queue_logic.h -- the move queue and its exactly-once reply (pure; I-10, FS-114/115).
 *
 * A blocked rename is a "job". Each job owns one reply slot, created at submit. Only a terminal
 * transition (queue_finish) consumes the slot, and it hands back the reply token exactly once.
 * After that the job no longer exists, so a second reply attempt finds nothing and gets an
 * error. Job ids count up and skip 0 and any id a live job holds, so a stale id cannot hit a
 * newer job (the counter wraps after 2^32 submissions; SEC-29).
 *
 *   parked -> planning -> moving -> verifying -> done
 *   any live state -> refused | failed | cancelled   (done only from verifying: I-1)
 *
 * No allocation, no locks, no OS calls: the caller serialises access (one queue worker).
 * The QNX glue owns the real reply: it calls MsgReply with the token's client and errno.
 */
#ifndef WFS_QUEUE_LOGIC_H
#define WFS_QUEUE_LOGIC_H

#include <stdint.h>

#include "config.h"

typedef enum {
    JOB_NONE = 0,      /* not a live job (never existed, or already replied to) */
    JOB_PARKED,        /* waiting in the queue; the client is blocked          */
    JOB_PLANNING,
    JOB_MOVING,
    JOB_VERIFYING,
    JOB_DONE,          /* terminal: errnum 0                                   */
    JOB_REFUSED,       /* terminal: no motion happened                         */
    JOB_FAILED,        /* terminal: the move started and failed                */
    JOB_CANCELLED      /* terminal: stop, or the client gave up                */
} job_state_e;

#define QUEUE_REPLY      0     /* a reply token was produced                    */
#define QUEUE_NO_REPLY   1     /* terminal, but the client is gone: no reply    */
#define QUEUE_E_FULL    (-1)   /* WFS_QUEUE_MAX live jobs, or WFS_PARKED_MAX readers */
#define QUEUE_E_STATE   (-2)   /* illegal transition                            */
#define QUEUE_E_NOJOB   (-3)   /* no such live job (also: a second reply)       */
#define QUEUE_E_ARG     (-4)   /* bad argument, or errnum does not fit the state */

/* What the glue needs to answer the blocked client. */
typedef struct {
    int64_t client;            /* the opaque handle given at submit (a QNX rcvid) */
    int     errnum;            /* 0 or an errno value                             */
    uint32_t job_id;
} queue_reply_t;

typedef struct {
    uint32_t id;               /* 0 = free slot                                  */
    uint8_t  state;            /* job_state_e, live states only                  */
    uint8_t  orphaned;         /* the client is gone                             */
    uint8_t  _pad[2];
    int32_t  prio;             /* caller priority: larger goes first (FS-115)    */
    uint64_t seq;              /* arrival order; 64 bits, so it never wraps      */
    uint32_t object_id;        /* the object being moved, 0 if none              */
    int64_t  client;
} queue_job_t;

typedef struct {
    queue_job_t job[WFS_QUEUE_MAX];
    uint32_t next_id;
    uint64_t next_seq;
    uint32_t readers;          /* parked stream readers, at most WFS_PARKED_MAX  */
} wfs_queue_t;

void queue_init(wfs_queue_t *q);

/* Adds a parked job. Returns 0 and its id, or QUEUE_E_FULL. */
int queue_submit(wfs_queue_t *q, int64_t client, int prio, uint32_t object_id, uint32_t *job_id);

/* The job to start next: the parked job with the highest prio, then the earliest arrival, but
 * only when no job is planning, moving or verifying (FS-114). 0 if none. */
uint32_t queue_next(const wfs_queue_t *q);

/* One forward step: parked->planning->moving->verifying. */
int queue_advance(wfs_queue_t *q, uint32_t job_id, job_state_e to);

/* Terminal transition. terminal is DONE (errnum 0, from verifying only), or REFUSED, FAILED,
 * CANCELLED (errnum nonzero, from any live state). On QUEUE_REPLY, *reply is filled; on every
 * other result it is not touched. */
int queue_finish(wfs_queue_t *q, uint32_t job_id, job_state_e terminal, int errnum,
                 queue_reply_t *reply);

/* The client died or was interrupted: nobody is left to answer. The job carries on and ends
 * with QUEUE_NO_REPLY (FS-119: the move completes to a stable placement). */
int queue_orphan(wfs_queue_t *q, uint32_t job_id);

job_state_e queue_state(const wfs_queue_t *q, uint32_t job_id);
uint32_t queue_find_object(const wfs_queue_t *q, uint32_t object_id);  /* live job id, or 0 */
int queue_live(const wfs_queue_t *q);                                  /* live jobs         */
int queue_waiting(const wfs_queue_t *q);                               /* parked jobs       */

/* Blocked stream readers (tail -f): a counted limit, WFS_PARKED_MAX. */
int queue_reader_park(wfs_queue_t *q);
int queue_reader_unpark(wfs_queue_t *q);

#endif /* WFS_QUEUE_LOGIC_H */
