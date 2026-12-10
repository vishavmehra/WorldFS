/* qnx/ask/runlist.h -- running the commands of a CMDS reply one after another (pure).
 *
 * SEC-91 (BUG-041). The reply is checked whole before anything runs, but the commands are run
 * one at a time, as the person who typed `wfs ask`, and each is judged by the tree and the
 * referee when it runs. So a refusal part-way leaves the commands before it applied: nothing can
 * undo a move that happened. The list stops at the first failure and says how far it got
 * ("2 of 3 done"), so the person knows what is already true. It never asks the model for another
 * way round, and never runs the commands after the failed one.
 *
 * No OS call: the runner is passed in, so the host test drives it with a scripted runner.
 */
#ifndef WFS_ASK_RUNLIST_H
#define WFS_ASK_RUNLIST_H

#include <stddef.h>

#include "grammar.h"

/* Runs one command; 0 on success, anything else is a failure (a refusal, a spawn error). */
typedef int (*ask_runner_fn)(const ask_cmd_t *c, void *ctx);

/* Runs cmds[0..n) in order through run. Stops at the first failure: that command and the ones
 * after it are not counted. *done is the number that succeeded. Returns 0 when all n succeeded,
 * -1 when it stopped early (the failed command is cmds[*done]) or on a NULL argument or n < 0
 * (then *done is 0 if done is not NULL). */
int ask_run_list(const ask_cmd_t *cmds, int n, ask_runner_fn run, void *ctx, int *done);

/* "<done> of <total> done", no newline. Returns the length, or -1 when buf is NULL, cap is too
 * small, or the numbers are not 0 <= done <= total. */
int ask_progress_text(char *buf, size_t cap, int done, int total);

#endif /* WFS_ASK_RUNLIST_H */
