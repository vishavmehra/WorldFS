/* qnx/eyes/loop.c -- the OS side of the pipeline thread of wfs-eyes (glue).
 *
 * Everything that is not pure in the frame path is here: reading the arm pose out of wfs-safety's
 * mirror, the pulse to wfs-scene, and the loop that connects to the camera and feeds the frames
 * to eyes_run_frame (pipeline.c, pure and host-tested). The camera stream is reconnected for as
 * long as the process lives.
 */
#include <stdio.h>
#include <unistd.h>

#include "eyes_priv.h"
#include "prio.h"
#include "sockio.h"
#include "srv_glue.h"
#include "../safety/status.h"

int eyes_arm_pose_read(const eyes_ctx_t *c, double q[WFS_ARM_NJOINTS], uint64_t *t_pose_ns) {
    return wfs_safety_pose_load((const wfs_safety_status_t *)c->safety, q, t_pose_ns);
}

void eyes_pulse_scene(eyes_ctx_t *c) {
    if (c->scene_coid < 0) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_open.html): name_open() returns -1 at once if wfs-scene has not registered yet
        c->scene_coid = name_open(WFS_NAME_SCENE, 0);
        if (c->scene_coid < 0) return;
    }
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/m/msgsendpulse.html): MsgSendPulse(coid, priority, code, value) never blocks
    if (MsgSendPulse(c->scene_coid, WFS_PRIO_EYES, WFS_PULSE_FRAME, 0) == -1) {
        name_close(c->scene_coid);                  /* the scene restarted: find it again */
        c->scene_coid = -1;
    }
}

void *eyes_pipeline_thread(void *arg) {
    eyes_ctx_t *c = arg;
    static eyes_frame_t frame;
    for (;;) {
        int fd = eyes_intake_connect(c->host, c->camera_port);
        if (fd < 0) { sleep(WFS_EYES_RECONNECT_S); continue; }
        while (eyes_intake_read(fd, &frame) == 0) eyes_run_frame(c, &frame);
        eyes_tcp_close(fd);                       /* closed or violated the protocol: start over */
        fprintf(stderr, "wfs-eyes: camera stream ended, reconnecting\n");
        sleep(WFS_EYES_RECONNECT_S);
    }
    return NULL;
}
