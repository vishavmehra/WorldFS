/* qnx/ask/runlist.c -- see runlist.h. Pure. */
#include <stdio.h>

#include "runlist.h"

int ask_run_list(const ask_cmd_t *cmds, int n, ask_runner_fn run, void *ctx, int *done) {
    int ok = 0;
    if (done != NULL) *done = 0;
    if (cmds == NULL || run == NULL || n < 0 || done == NULL) return -1;
    for (int i = 0; i < n; i++) {
        if (run(&cmds[i], ctx) != 0) break;
        ok++;
    }
    *done = ok;
    return ok == n ? 0 : -1;
}

int ask_progress_text(char *buf, size_t cap, int done, int total) {
    if (buf == NULL || cap == 0 || done < 0 || total < done) return -1;
    int k = snprintf(buf, cap, "%d of %d done", done, total);
    if (k < 0 || (size_t)k >= cap) {
        buf[0] = '\0';
        return -1;
    }
    return k;
}
