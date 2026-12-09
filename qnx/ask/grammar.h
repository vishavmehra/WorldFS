/* qnx/ask/grammar.h -- the whitelist for what wfs-ask may run (pure: no OS call, no allocation).
 *
 * prompts.md RP-3 and section 7: the coprocessor answers an ASK with "CMDS <k>" and k command
 * lines, or "CANNOT <reason>". The answer is untrusted text. Every line must match one of the
 * four forms EXACTLY, and every path must be one the request's listing showed (SEC-71), or the
 * WHOLE reply is rejected and nothing runs. Anything unclear is a rejection (fail closed).
 *
 *   mv  /world/<path> /world/<path>/        destination ends with a slash
 *   ls  /world/<path>
 *   cat /world/<path>
 *   wfs plan /world/<path> /world/<path>
 *
 * A path: "/world/" then components of [a-z0-9._-] separated by single slashes; no "." or ".."
 * component; nothing under /world/.wfs; at most WFS_ASK_PATH_MAX - 1 characters.
 *
 * The listing (SEC-71) is the text wfs-ask put above the request in the ASK payload: one absolute
 * path per line, "\n" terminated. A PLACE ends with "/" ("/world/orders/1042/"), an OBJECT does
 * not ("/world/shelf/gear"). Pass only those lines, not the "Request:" line. Rules, exact string
 * compare, no prefix match:
 *   mv, wfs plan   the source must be a listed object; the destination a listed place
 *   ls, cat        the path must be a listed object or place (a property file is not listed, so
 *                  `cat` of one is refused until the listing carries it)
 * Nothing here checks that a path exists now (the tree does that) or that a move is allowed.
 */
#ifndef WFS_ASK_GRAMMAR_H
#define WFS_ASK_GRAMMAR_H

#include <stddef.h>

#include "config.h"                        /* WFS_ASK_MAX_CMDS lives there, not here */

/* Pure protocol constants (buffer sizes of the line grammar), not tunables. The reason limit is
 * host/coproc/hosted.py MAX_REASON_CHARS. CONFIG-REQUEST: list these three in
 * docs/config-thresholds.md as fixed protocol values (no change to config.h). */
#define WFS_ASK_PATH_MAX    256
#define WFS_ASK_LINE_MAX    600
#define WFS_ASK_REASON_MAX  100
/* "CMDS 20\n" plus WFS_ASK_MAX_CMDS lines of WFS_ASK_LINE_MAX and a newline each. */
#define WFS_ASK_REPLY_MAX   (16 + WFS_ASK_MAX_CMDS * (WFS_ASK_LINE_MAX + 1))

typedef enum { ASK_BAD = 0, ASK_MV, ASK_LS, ASK_CAT, ASK_PLAN } ask_kind_e;

typedef struct {
    ask_kind_e kind;
    char a[WFS_ASK_PATH_MAX];              /* the one path, or the source */
    char b[WFS_ASK_PATH_MAX];              /* the destination (mv, plan), else "" */
} ask_cmd_t;

/* Parse one reply line. Returns 0 and fills *out, or -1 with a short reason in *why (a string
 * literal). The line is not modified and need not end in a newline. why may be NULL. A NULL line
 * or a NULL out is a rejection too (-1), never a crash. The model's refusal "CANNOT <reason>" is
 * only read by ask_parse_reply(), which holds the one rule for it (SEC-86). */
int ask_parse_line(const char *line, ask_cmd_t *out, const char **why);

/* 0 when every path of c is listed as the header describes, else -1 with *why. */
int ask_cmd_in_listing(const ask_cmd_t *c, const char *listing, size_t listing_len,
                       const char **why);

typedef enum { ASK_REPLY_BAD = 0, ASK_REPLY_CMDS, ASK_REPLY_CANNOT } ask_reply_kind_e;

typedef struct {
    ask_reply_kind_e kind;
    int n;                                 /* CMDS: how many entries of cmd[] are filled */
    ask_cmd_t cmd[WFS_ASK_MAX_CMDS];
    char reason[WFS_ASK_REASON_MAX + 1];   /* CANNOT: printable ASCII, no edge spaces */
} ask_reply_t;

/* The whole coprocessor reply (reply[0..len), the wire text with its newlines) against the
 * listing. Returns 0 and fills *out (kind CMDS or CANNOT), or -1 with *why, and then *out is
 * all zero, so a caller cannot run half of a bad reply. Rejected: an empty reply; any byte that
 * is not printable ASCII or "\n" (CR, TAB, NUL, 0x80 and up); a missing final newline; an empty
 * line; a line over WFS_ASK_LINE_MAX; a head that is not "CMDS <k>" with k in 1..WFS_ASK_MAX_CMDS
 * in plain decimal, or "CANNOT <reason>"; fewer or more than k command lines; a CANNOT with a
 * second line; any command that fails ask_parse_line() or ask_cmd_in_listing(). why may be NULL. */
int ask_parse_reply(const char *reply, size_t len, const char *listing, size_t listing_len,
                    ask_reply_t *out, const char **why);

#endif /* WFS_ASK_GRAMMAR_H */
