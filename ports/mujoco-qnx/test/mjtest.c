/* ports/mujoco-qnx/test/mjtest.c -- headless MuJoCo check for the QNX port (P1-18).
 *
 * Loads a model with mj_loadXML, resets to keyframe 0 when the model has one, steps N times with
 * the keyframe's controls held, then prints every qpos and qvel with %.17g so a host run of the
 * same model can be compared number by number (ports/mujoco-qnx/mjref.py).
 *
 *   mjtest <model.xml> [steps]        steps defaults to 1000
 *
 * Output lines: "version", "model", "steps", "qpos <i> <value>", "qvel <i> <value>", "wall_s".
 * "wall_s" is wall-clock time for the step loop only. It is a measurement of whatever machine ran
 * the program (here: QEMU, or the Windows host); it is not a QNX timing claim.
 * Plain C11 on purpose: the port's public C API is the only thing the WorldFS core would ever see.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <mujoco/mujoco.h>

static double now_s(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <model.xml> [steps]\n", argv[0]);
        return 2;
    }
    long steps = 1000;
    if (argc > 2) {
        char *end = NULL;
        steps = strtol(argv[2], &end, 10);
        if (*end != '\0' || steps < 0) {
            fprintf(stderr, "mjtest: bad step count '%s'\n", argv[2]);
            return 2;
        }
    }

    char err[1024] = "";
    mjModel *m = mj_loadXML(argv[1], NULL, err, (int)sizeof err);
    if (m == NULL) {
        fprintf(stderr, "mjtest: mj_loadXML failed: %s\n", err);
        return 1;
    }
    mjData *d = mj_makeData(m);
    if (d == NULL) {
        fprintf(stderr, "mjtest: mj_makeData failed\n");
        mj_deleteModel(m);
        return 1;
    }
    if (m->nkey > 0) {
        mj_resetDataKeyframe(m, d, 0);
    }

    double t0 = now_s();
    for (long i = 0; i < steps; i++) {
        mj_step(m, d);
    }
    double wall_s = now_s() - t0;

    printf("version %s\n", mj_versionString());
    printf("model nq=%d nv=%d nu=%d nbody=%d ngeom=%d nmesh=%d nkey=%d dt=%.17g\n", (int)m->nq,
           (int)m->nv, (int)m->nu, (int)m->nbody, (int)m->ngeom, (int)m->nmesh, (int)m->nkey,
           (double)m->opt.timestep);
    printf("steps %ld time %.17g ncon %d\n", steps, (double)d->time, (int)d->ncon);
    for (int i = 0; i < m->nq; i++) {
        printf("qpos %d %.17g\n", i, (double)d->qpos[i]);
    }
    for (int i = 0; i < m->nv; i++) {
        printf("qvel %d %.17g\n", i, (double)d->qvel[i]);
    }
    printf("wall_s %.6f\n", wall_s);

    mj_deleteData(d);
    mj_deleteModel(m);
    return 0;
}
