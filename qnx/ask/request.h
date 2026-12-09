/* qnx/ask/request.h -- what wfs-ask sends to the coprocessor and how it reads the answer (pure).
 *
 * Everything here is text work and checks, no OS call. main.c does the file system (listing the
 * tree, stat, spawning the commands) and the socket; the socket calls this file makes are the
 * seam of ../eyes/sockio.h, so the host test drives them with a scripted stand-in.
 *
 * Wire (host/coproc/server.py, prompts.md 7): "ASK <user> <groups> <n>\n", then n bytes: the
 * listing, a blank line, "Request: <sentence>\n". Reply: "CMDS <k>\n" and k command lines, or
 * "CANNOT <reason>\n". The listing is the contract of grammar.h: one absolute path per line, a
 * place ends with "/", an object does not.
 */
#ifndef WFS_ASK_REQUEST_H
#define WFS_ASK_REQUEST_H

#include <stddef.h>
#include <stdint.h>

#include "grammar.h"

#define WFS_ASK_WORLD_PATH          "/world"      /* the mount point (FS-1), not a tunable */
/* CONFIG-REQUEST (all four): tunables, move to config.h */
#ifndef WFS_ASK_LISTING_MAX_BYTES
#define WFS_ASK_LISTING_MAX_BYTES   (12 * 1024)  /* bytes of listing sent */
#endif
#ifndef WFS_ASK_LIST_DEPTH_MAX
#define WFS_ASK_LIST_DEPTH_MAX      3            /* places, objects, one more */
#endif
#ifndef WFS_ASK_SENTENCE_MAX_BYTES
#define WFS_ASK_SENTENCE_MAX_BYTES  400          /* longest request sentence */
#endif
#ifndef WFS_ASK_HOST_DEFAULT
#define WFS_ASK_HOST_DEFAULT        "10.0.2.2"   /* env.template host_addr */
#endif
#ifndef WFS_ASK_PORT_DEFAULT
#define WFS_ASK_PORT_DEFAULT        47004        /* env.template coproc_port */
#endif
/* Pinned to host/coproc/server.py USER_RE and GROUPS_RE: a name is [a-z][a-z0-9_-]{0,31}, at most
 * 16 names in the groups. The values are what the prompt shows the model, nothing more. */
#define WFS_ASK_NAME_MAX            32
#define WFS_ASK_GROUPS_MAX          16

/* Room for the longest request: the head, the listing, the blank line and the sentence line. */
#define WFS_ASK_REQUEST_MAX         (WFS_ASK_LISTING_MAX_BYTES + WFS_ASK_SENTENCE_MAX_BYTES + 256)

typedef struct {
    const char *host;
    uint16_t port;
    int yes;
    const char *sentence;
} ask_opts_t;

/* [a-z][a-z0-9_-]{0,31}, exactly n bytes of s. */
int ask_name_ok(const char *s, size_t n);

/* A comma-separated list of 1..WFS_ASK_GROUPS_MAX names, each a name. */
int ask_groups_ok(const char *s);

/* Printable ASCII only, 1..WFS_ASK_SENTENCE_MAX_BYTES-1 bytes: a newline in the sentence would
 * put a second line into the payload. */
int ask_sentence_ok(const char *s);

/* wfs-ask [--host a] [--coproc-port n] [--yes] "<request>". The port is plain digits, 1..65535
 * (the draft's atoi took "70000" as 4464 and "abc" as 0). 0, or -1: usage. */
int ask_parse_args(int argc, char **argv, ask_opts_t *o);

/* Adds one line of the listing: path, and a "/" when it is a place (is_object 0). Returns 1, or
 * 0 when it does not fit in cap or the path has a byte that is not printable ASCII (a name the
 * tree allows cannot, so such a path is not offered to the model). *len is the used length. */
int ask_listing_add(char *listing, size_t *len, size_t cap, const char *path, int is_object);

/* The whole request into req. user and groups are checked names (ask_name_ok, ask_groups_ok).
 * Returns its length, or -1: a bad name, a bad sentence, or it does not fit. */
int ask_build_request(char *req, size_t cap, const char *user, const char *groups,
                      const char *listing, size_t listing_len, const char *sentence);

/* Reads "CMDS <k>" and its k command lines from fd into buf, each with its newline put back, so
 * that ask_parse_reply sees the wire text; or one "CANNOT ..." line. All inside one deadline (a
 * language model is slow, so it is WFS_ASK_TIMEOUT_MS from the request, not the coprocessor's
 * short one). This only counts lines; ask_parse_reply judges them. Returns the length, or -1: the
 * deadline, a close, an over-long line. */
int ask_read_reply(int fd, uint64_t deadline_ns, char *buf, size_t cap);

#endif /* WFS_ASK_REQUEST_H */
