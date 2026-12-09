/* qnx/whatif/whatif_move.c -- a judged move inside /whatif (see whatif.h). Pure logic; links the
 * referee (qnx/referee/checks.c and what it needs). */
#include <errno.h>
#include <string.h>

#include "whatif.h"

int whatif_judge_move(wfs_whatif_t *w, const wfs_scene_t *base, uint64_t now_ns,
                      const referee_request_t *rq, const wfs_rules_t *rules,
                      placement_grid_t *grid, const char *new_name, wfs_scene_t *view_buf,
                      referee_verdict_t *v) {
    if (w == NULL || base == NULL || rq == NULL || grid == NULL || view_buf == NULL ||
        v == NULL) {
        if (v != NULL) {
            memset(v, 0, sizeof *v);
            v->err = EINVAL;
        }
        return EINVAL;
    }
    whatif_view(w, base, view_buf);
    int has_name = new_name != NULL && new_name[0] != '\0';
    if (has_name) {
        int rc = whatif_name_check(view_buf, rq->msg.object_id, rq->msg.dst_id, new_name);
        if (rc != 0) {
            memset(v, 0, sizeof *v);          /* the tree's rename path words this refusal */
            v->err = rc;
            return rc;
        }
    }
    referee_request_t local = *rq;
    local.world.act = 1;                      /* a copy that moves nothing is always open */
    local.world.stopped = 0;
    local.world.busy = 0;
    local.world.active_job_id = 0;
    int err = referee_judge(view_buf, &local, now_ns, rules, grid, v);
    if (err == 0 && !(rq->msg.flags & WFS_REQ_F_DRY_RUN)) {
        err = whatif_set_move(w, rq->msg.object_id, rq->msg.dst_id, &v->placement, new_name);
        if (err != 0) {
            v->err = err;
        }
    }
    return v->err;
}
