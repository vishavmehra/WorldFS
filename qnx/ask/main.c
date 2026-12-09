/* qnx/ask/main.c -- wfs-ask: a sentence in, commands out, run as the caller. Process glue: the file
 * system, the spawning of commands, the terminal. Built with qcc, not run.
 *
 * It has no special channel and no extra privilege (architecture 5.1): the commands it runs are
 * the ones a person could type, as the person who typed `wfs ask`, through the ordinary file
 * system, so permissions (tree) and physics (referee) judge every move.
 *
 * Flow (prompts.md 1.3 and section 10): list /world, ask the coprocessor, check the WHOLE reply
 * against the whitelist and the listing (ask_parse_reply, grammar.c: SEC-71) and every path
 * against the file system, dry-run the moves with `wfs plan`, show the commands, ask for a yes
 * (unless --yes), run them one by one, and on the first refusal stop, print the reason and say
 * "n of k done" (SEC-91: what ran before the refusal stays applied). It never asks the model for
 * another way round.
 *
 * The request text, the checks of what goes into it, and the reading of the reply are in
 * request.c (pure, host-tested). Usage: wfs-ask [--host <addr>] [--coproc-port <n>] [--yes]
 * "<sentence>". Linked with ../eyes/coproc_client.c, sockline.c and io.c (the socket).
 */
#include <dirent.h>
#include <errno.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "grammar.h"
#include "request.h"
#include "runlist.h"
#include "../eyes/eyes.h"
#include "../eyes/sockio.h"

extern char **environ;

static char listing[WFS_ASK_LISTING_MAX_BYTES];
static size_t listing_len;
static ask_reply_t reply;

/* ---- the listing ------------------------------------------------------------------------- */

/* An object is a directory with a .class property (filesystem-spec 5); a place has none. If that
 * is wrong for some directory the listing calls an object a place or the other way round, and
 * ask_parse_reply then refuses the commands that need the other kind: it fails closed. */
static int is_object(const char *dir) {
    char prop[WFS_ASK_PATH_MAX + 8];
    struct stat st;
    snprintf(prop, sizeof prop, "%s/.class", dir);
    return stat(prop, &st) == 0;
}

static void list_dir(const char *dir, int depth) {
    // VERIFY IN QNX 8.0: opendir()/readdir() on a resource-manager directory returns the entries
    DIR *d = opendir(dir);
    if (d == NULL) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;      /* properties and the control directory */
        char path[WFS_ASK_PATH_MAX];
        struct stat st;
        int n = snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (n <= 0 || n >= (int)sizeof path || stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            continue;                   /* too long for a name we allow, or not a directory */
        }
        if (!ask_listing_add(listing, &listing_len, sizeof listing, path, is_object(path))) {
            continue;                   /* no room, or a name that is not printable ASCII */
        }
        if (depth + 1 < WFS_ASK_LIST_DEPTH_MAX) list_dir(path, depth + 1);
    }
    closedir(d);
}

/* ---- who is asking ------------------------------------------------------------------------ */

/* <pwd.h> and <grp.h> are not on the include allowlist, so the names come from the environment
 * and fall back to fixed words when they do not fit what the server accepts. */
static const char *who(void) {
    // VERIFY IN QNX 8.0: getenv("USER") and getenv("LOGNAME") are set in the shell that runs this
    const char *u = getenv("USER");
    if (u == NULL || !ask_name_ok(u, strlen(u))) u = getenv("LOGNAME");
    return u != NULL && ask_name_ok(u, strlen(u)) ? u : "user";
}

static const char *which_groups(void) {
    // VERIFY IN QNX 8.0: WFS_GROUPS is an invented variable; there is no <grp.h> to ask instead
    const char *g = getenv("WFS_GROUPS");
    return g != NULL && ask_groups_ok(g) ? g : "users";
}

/* ---- checks against the file system ------------------------------------------------------- */

static int exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int paths_exist(const ask_cmd_t *c) {
    if (!exists(c->a)) return 0;
    if (c->kind == ASK_PLAN) return exists(c->b);
    if (c->kind != ASK_MV) return 1;
    char dst[WFS_ASK_PATH_MAX];
    struct stat st;
    snprintf(dst, sizeof dst, "%s", c->b);
    dst[strlen(dst) - 1] = '\0';                /* the trailing slash */
    return stat(dst, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---- running ----------------------------------------------------------------------------- */

static int run(char *const argv[]) {
    pid_t pid;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/posix_spawn.html): posix_spawnp() with NULL file actions and attributes, in this environment
    if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ) != 0) return -1;
    int status = 0;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/w/waitpid.html): waitpid() returns the child's wait status
    if (waitpid(pid, &status, 0) != pid) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* dry = 1: a move is only planned (`wfs plan`), the read-only commands are not run at all. */
static int run_cmd(const ask_cmd_t *c, int dry) {
    char *a = (char *)c->a, *b = (char *)c->b;
    if (c->kind == ASK_PLAN || (c->kind == ASK_MV && dry)) {
        char *plan[] = { "wfs", "plan", a, b, NULL };
        return run(plan);
    }
    if (dry) return 0;
    if (c->kind == ASK_MV) { char *mv[] = { "mv", a, b, NULL }; return run(mv); }
    char *one[] = { c->kind == ASK_LS ? "ls" : "cat", a, NULL };
    return run(one);
}

static void print_cmd(const ask_cmd_t *c) {
    switch (c->kind) {
    case ASK_MV:   printf("mv %s %s\n", c->a, c->b); break;
    case ASK_LS:   printf("ls %s\n", c->a); break;
    case ASK_CAT:  printf("cat %s\n", c->a); break;
    default:       printf("wfs plan %s %s\n", c->a, c->b); break;
    }
}

static void show_refusal(const ask_cmd_t *c) {
    fprintf(stderr, "wfs-ask: refused: %s\n", c->a);
    char *why[] = { "wfs", "why", NULL };
    run(why);                                   /* the system's own sentence, always shown */
}

static int yes_please(void) {
    char buf[16];
    printf("proceed? [y/N] ");
    fflush(stdout);
    return fgets(buf, sizeof buf, stdin) != NULL && (buf[0] == 'y' || buf[0] == 'Y');
}

/* ---- the reply --------------------------------------------------------------------------- */

/* Ask, then check the whole reply. Returns the number of commands in reply.cmd, or -1 after
 * saying why. A CANNOT is printed and is not a failure of the reply, but nothing runs. */
static int get_plan(const ask_opts_t *o) {
    static char text[WFS_ASK_REPLY_MAX];
    static char req[WFS_ASK_REQUEST_MAX];
    uint64_t deadline = eyes_now_ns() + (uint64_t)WFS_ASK_TIMEOUT_MS * 1000000ULL;
    int rl = ask_build_request(req, sizeof req, who(), which_groups(), listing, listing_len,
                               o->sentence);
    if (rl < 0) { fprintf(stderr, "wfs-ask: the request does not fit\n"); return -1; }
    int fd = eyes_coproc_connect(o->host, o->port);
    if (fd < 0) { fprintf(stderr, "wfs-ask: cannot reach the coprocessor\n"); return -1; }
    int len = -1;
    if (eyes_tcp_send_all(fd, req, (size_t)rl, deadline) == 0) {
        len = ask_read_reply(fd, deadline, text, sizeof text);
    }
    eyes_tcp_close(fd);
    if (len < 0) { fprintf(stderr, "wfs-ask: the coprocessor did not answer\n"); return -1; }
    const char *why = NULL;
    if (ask_parse_reply(text, (size_t)len, listing, listing_len, &reply, &why) != 0) {
        fprintf(stderr, "wfs-ask: rejected the whole reply (%s)\n", why);
        return -1;
    }
    if (reply.kind == ASK_REPLY_CANNOT) { printf("cannot: %s\n", reply.reason); return -1; }
    for (int i = 0; i < reply.n; i++) {
        if (!paths_exist(&reply.cmd[i])) {
            fprintf(stderr, "wfs-ask: rejected the whole reply (no such path): %s\n",
                    reply.cmd[i].a);
            return -1;
        }
    }
    return reply.n;
}

/* The runner ask_run_list calls: one command, its refusal shown at once. In a dry run the command
 * is printed first, as the list of what would happen. */
static int run_listed(const ask_cmd_t *c, void *ctx) {
    int dry = *(const int *)ctx;
    if (dry) print_cmd(c);
    if (run_cmd(c, dry) == 0) return 0;
    show_refusal(c);
    return 1;
}

/* How far the real run got, so the person knows what is already true (SEC-91). */
static void say_progress(int done, int n) {
    char text[32];
    if (ask_progress_text(text, sizeof text, done, n) > 0) printf("wfs-ask: %s\n", text);
}

int main(int argc, char **argv) {
    ask_opts_t o;
    if (ask_parse_args(argc, argv, &o) != 0) {
        fprintf(stderr, "usage: wfs-ask [--host a] [--coproc-port n] [--yes] \"<request>\"\n");
        return EXIT_FAILURE;
    }
    list_dir(WFS_ASK_WORLD_PATH, 0);
    int n = get_plan(&o);
    if (n < 0) return EXIT_FAILURE;
    int done = 0, dry = 1;
    /* A dry run applies nothing: a refusal ends it and no progress is reported. */
    if (ask_run_list(reply.cmd, n, run_listed, &dry, &done) != 0) return EXIT_FAILURE;
    printf("dry run: all approved\n");
    if (!o.yes && !yes_please()) return EXIT_SUCCESS;
    /* The commands run one after another, as the caller. The first failure stops the list; the
     * commands before it are applied and cannot be undone, so say how many. */
    dry = 0;
    int rc = ask_run_list(reply.cmd, n, run_listed, &dry, &done);
    say_progress(done, n);
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
