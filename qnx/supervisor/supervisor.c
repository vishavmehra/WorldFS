/* qnx/supervisor/supervisor.c -- starts the WorldFS processes in order and restarts the ones that
 * may be restarted. UNVERIFIED DRAFT (no QNX SDK was available).
 *
 * This is TIER B of technical-doc 7.2: "a parent supervisor process using waitpid", chosen over
 * the High Availability Manager because the HAM tools were not confirmed in the free packages
 * (U-06). A move to HAM (tier A) is a decision record and a rewrite of this one file; the
 * restart budget (restart_policy.c) is what both would share. Never silent: every start, death
 * and give-up is a line on stderr.
 *
 * Start-up order (technical-doc 7.3): armdrv, safety, ctrl, scene, eyes, referee, plan, tree.
 * Restart policy: scene, eyes, referee, plan and tree are restarted (architecture 5.4). armdrv,
 * safety and ctrl are NOT restarted by this process: a dead one latches the stop through the
 * heartbeat, and a person decides what to do next.
 *
 * Usage: wfs-supervisor [--bin <dir>]
 */
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "restart_policy.h"
#include "srv_glue.h"

/* CONFIG-REQUEST (both): tunables */
#define WFS_HA_BIN_DIR_DEFAULT   "/usr/local/bin"   /* where the image puts wfs-* */
#define WFS_HA_READY_TRIES       30                 /* seconds to wait for readiness */

typedef enum { READY_NAME, READY_PATH, READY_SLEEP } ready_e;

typedef struct {
    const char *prog;                           /* file name under the bin directory */
    int restart;                                /* 1: started again when it dies */
    ready_e how;
    const char *what;                           /* a registered name, or a path */
    pid_t pid;
    sup_history_t hist;
    int given_up;
} proc_t;

/* wfs-armdrv is only given a settle time: only the controller, the safety monitor and the arm
 * driver may name the arm device (I-4, c_single_door), and safety and ctrl retry opening it at
 * their own start-up (WFS_SAFETY_CONNECT_TRIES, WFS_CTRL_CONNECT_TRIES). */
static proc_t procs[] = {
    { "wfs-armdrv", 0, READY_SLEEP, NULL,          0, {{0}, 0}, 0 },
    { "wfs-safety", 0, READY_NAME,  WFS_NAME_SAFETY, 0, {{0}, 0}, 0 },
    { "wfs-ctrl",   0, READY_NAME,  WFS_NAME_CTRL,   0, {{0}, 0}, 0 },
    { "wfs-scene",  1, READY_NAME,  WFS_NAME_SCENE,  0, {{0}, 0}, 0 },
    { "wfs-eyes",   1, READY_SLEEP, NULL,            0, {{0}, 0}, 0 },
    { "wfs-referee", 1, READY_NAME, WFS_NAME_REFEREE, 0, {{0}, 0}, 0 },
    { "wfs-plan",   1, READY_NAME,  WFS_NAME_PLAN,   0, {{0}, 0}, 0 },
    { "wfs-tree",   1, READY_PATH,  "/world",        0, {{0}, 0}, 0 },
};
#define WFS_HA_NPROCS (sizeof procs / sizeof procs[0])   /* pure: element count of procs[] */

extern char **environ;
static const char *bin_dir = WFS_HA_BIN_DIR_DEFAULT;

static uint64_t now_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clock_gettime.html): clock_gettime(CLOCK_MONOTONIC)
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int start(proc_t *p) {
    char path[256];
    if (snprintf(path, sizeof path, "%s/%s", bin_dir, p->prog) >= (int)sizeof path) return -1;
    char *argv[] = { path, NULL };
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/posix_spawn.html): posix_spawn() starts a process image from the boot or target file
    // system
    int rc = posix_spawn(&p->pid, path, NULL, NULL, argv, environ);
    fprintf(stderr, "wfs-supervisor: start %s: %s\n", p->prog, rc == 0 ? "ok" : strerror(rc));
    return rc == 0 ? 0 : -1;
}

/* Wait until the process offers what the next one needs. 0 ready, -1 timed out. */
static int wait_ready(const proc_t *p) {
    for (int i = 0; i < WFS_HA_READY_TRIES; i++) {
        if (p->how == READY_SLEEP) { sleep(WFS_SRV_CONNECT_WAIT_S); return 0; }
        if (p->how == READY_PATH) {
            struct stat st;
            if (stat(p->what, &st) == 0) return 0;
        } else {
            // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/n/name_open.html): name_open() succeeds once the process has called name_attach()
            int coid = name_open(p->what, 0);
            if (coid != -1) { name_close(coid); return 0; }
        }
        sleep(WFS_SRV_CONNECT_WAIT_S);
    }
    return -1;
}

static int start_all(void) {
    for (size_t i = 0; i < WFS_HA_NPROCS; i++) {
        /* The tree always starts in mode observe and the stop latch starts set: an operator
         * switches to act and re-arms (technical-doc 7.3 step 8). */
        if (start(&procs[i]) != 0 || wait_ready(&procs[i]) != 0) {
            fprintf(stderr, "wfs-supervisor: %s did not come up; the rest is not started\n",
                    procs[i].prog);
            return -1;
        }
    }
    return 0;
}

static void on_death(pid_t pid, int status) {
    for (size_t i = 0; i < WFS_HA_NPROCS; i++) {
        proc_t *p = &procs[i];
        if (p->pid != pid) continue;
        p->pid = 0;
        fprintf(stderr, "wfs-supervisor: %s died (%s %d)\n", p->prog,
                WIFEXITED(status) ? "exit" : "signal",
                WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status));
        if (!p->restart) {
            fprintf(stderr, "wfs-supervisor: %s is not restarted here; the stop latch holds\n",
                    p->prog);
            return;
        }
        int delay_ms = sup_next_restart(&p->hist, now_ns());
        if (delay_ms < 0) {
            p->given_up = 1;                    /* tier C for this process, said out loud */
            fprintf(stderr, "wfs-supervisor: %s keeps dying: left down (see wfs status)\n",
                    p->prog);
            return;
        }
        // VERIFY IN QNX 8.0: usleep() or nanosleep() of a few hundred milliseconds in this process
        usleep((useconds_t)delay_ms * 1000u);
        start(p);
        return;
    }
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--bin") == 0) {
        bin_dir = argv[2];
    } else if (argc != 1) {
        fprintf(stderr, "usage: wfs-supervisor [--bin <dir>]\n");
        return EXIT_FAILURE;
    }
    if (start_all() != 0) return EXIT_FAILURE;
    for (;;) {
        int status = 0;
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/w/waitpid.html): waitpid(-1, ...) reports any child that exits, as for POSIX
        pid_t pid = waitpid(-1, &status, 0);
        if (pid > 0) on_death(pid, status);
        else if (errno != EINTR) return EXIT_FAILURE;
    }
}
