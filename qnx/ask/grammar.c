/* qnx/ask/grammar.c -- see grammar.h. Pure: no OS call, no allocation. */
#include "grammar.h"

#include <string.h>

#define WFS_ASK_PATH_PREFIX "/world/"   /* pure constant: every accepted path starts here */

static int path_char_ok(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
           c == '-';
}

/* tok[0..len) must be a world path. keep_slash: it must end with '/'. */
static int path_ok(const char *tok, size_t len, int want_trailing_slash, const char **why) {
    if (len >= WFS_ASK_PATH_MAX) { *why = "path too long"; return 0; }
    if (len <= sizeof WFS_ASK_PATH_PREFIX - 1 ||
        strncmp(tok, WFS_ASK_PATH_PREFIX, sizeof WFS_ASK_PATH_PREFIX - 1) != 0) {
        *why = "path is not under /world/";
        return 0;
    }
    int trailing = tok[len - 1] == '/';
    if (trailing != want_trailing_slash) {
        *why = want_trailing_slash ? "destination must end with a slash"
                                   : "unexpected trailing slash";
        return 0;
    }
    size_t end = trailing ? len - 1 : len;
    size_t comp = sizeof WFS_ASK_PATH_PREFIX - 1;       /* start of the current component */
    for (size_t i = comp; i <= end; i++) {
        if (i < end && path_char_ok(tok[i])) continue;
        size_t clen = i - comp;
        if (clen == 0) { *why = "empty path component"; return 0; }
        if ((clen == 1 && tok[comp] == '.') ||
            (clen == 2 && tok[comp] == '.' && tok[comp + 1] == '.')) {
            *why = "dot component in path";
            return 0;
        }
        if (comp == sizeof WFS_ASK_PATH_PREFIX - 1 && clen >= 4 &&
            strncmp(&tok[comp], ".wfs", 4) == 0) {
            *why = "control files are not for the agent";
            return 0;
        }
        if (i < end && tok[i] != '/') { *why = "character not allowed in a path"; return 0; }
        comp = i + 1;
    }
    return 1;
}

/* Split on single spaces into at most 4 tokens. -1 on a control byte, a double space, a leading
 * or trailing space, or too many tokens. */
static int split(const char *line, const char *tok[4], size_t len[4]) {
    int n = 0;
    size_t i = 0, total = strnlen(line, WFS_ASK_LINE_MAX + 1);
    if (total == 0 || total > WFS_ASK_LINE_MAX) return -1;
    if (line[total - 1] == '\n') total--;
    while (i < total) {
        if (n == 4) return -1;
        size_t s = i;
        while (i < total && line[i] != ' ') {
            if ((unsigned char)line[i] < 0x21 || (unsigned char)line[i] > 0x7e) return -1;
            i++;
        }
        if (i == s) return -1;                         /* empty token: leading or double space */
        tok[n] = &line[s];
        len[n++] = i - s;
        if (i < total) i++;                            /* the single space */
        if (i == total && line[total - 1] == ' ') return -1;
    }
    return n;
}

static void put(char *dst, const char *tok, size_t len) {
    memcpy(dst, tok, len);
    dst[len] = '\0';
}

int ask_parse_line(const char *line, ask_cmd_t *out, const char **why) {
    const char *tok[4];
    size_t len[4];
    memset(out, 0, sizeof *out);
    *why = "not a whitelisted command";                 /* replaced by a path_ok() reason */
    int n = split(line, tok, len);
    if (n < 2) return -1;
    int mv = len[0] == 2 && memcmp(tok[0], "mv", 2) == 0;
    int ls = len[0] == 2 && memcmp(tok[0], "ls", 2) == 0;
    int cat = len[0] == 3 && memcmp(tok[0], "cat", 3) == 0;
    int plan = len[0] == 3 && memcmp(tok[0], "wfs", 3) == 0 && n == 4 && len[1] == 4 &&
               memcmp(tok[1], "plan", 4) == 0;
    if (mv && n == 3 && path_ok(tok[1], len[1], 0, why) && path_ok(tok[2], len[2], 1, why)) {
        out->kind = ASK_MV;
        put(out->a, tok[1], len[1]);
        put(out->b, tok[2], len[2]);
        return 0;
    }
    if ((ls || cat) && n == 2 && path_ok(tok[1], len[1], 0, why)) {
        out->kind = ls ? ASK_LS : ASK_CAT;
        put(out->a, tok[1], len[1]);
        return 0;
    }
    if (plan && path_ok(tok[2], len[2], 0, why) && path_ok(tok[3], len[3], 0, why)) {
        out->kind = ASK_PLAN;
        put(out->a, tok[2], len[2]);
        put(out->b, tok[3], len[3]);
        return 0;
    }
    return -1;
}

int ask_is_cannot(const char *line, const char **reason) {
    if (strncmp(line, "CANNOT:", 7) != 0) return 0;
    *reason = line + 7 + (line[7] == ' ');
    return 1;
}

/* ---- the listing (SEC-71) ----------------------------------------------------------------- */

#define ENTRY_OBJECT 1       /* a listed line equal to the path */
#define ENTRY_PLACE  2       /* a listed line equal to the path plus "/" */

/* Is path (a command path; a trailing slash is ignored) listed as an entry of one of the kinds
 * in want? Whole lines, exact bytes: "/world/shelf/ge" never matches "/world/shelf/gear". */
static int listed(const char *listing, size_t llen, const char *path, int want) {
    size_t m = strlen(path);
    if (m > 0 && path[m - 1] == '/') m--;
    size_t pos = 0;
    while (pos < llen) {
        const char *nl = memchr(listing + pos, '\n', llen - pos);
        size_t end = nl != NULL ? (size_t)(nl - listing) : llen;
        const char *line = listing + pos;
        size_t n = end - pos;
        if ((want & ENTRY_OBJECT) && n == m && memcmp(line, path, m) == 0) return 1;
        if ((want & ENTRY_PLACE) && n == m + 1 && line[m] == '/' && memcmp(line, path, m) == 0) {
            return 1;
        }
        pos = end + 1;
    }
    return 0;
}

int ask_cmd_in_listing(const ask_cmd_t *c, const char *listing, size_t listing_len,
                       const char **why) {
    const char *dummy;
    if (why == NULL) why = &dummy;
    if (listing == NULL) listing_len = 0;                 /* no listing: nothing is listed */
    switch (c->kind) {
        case ASK_MV:
        case ASK_PLAN:
            if (!listed(listing, listing_len, c->a, ENTRY_OBJECT)) {
                *why = "source is not a listed object";
                return -1;
            }
            if (!listed(listing, listing_len, c->b, ENTRY_PLACE)) {
                *why = "destination is not a listed place";
                return -1;
            }
            return 0;
        case ASK_LS:
        case ASK_CAT:
            if (!listed(listing, listing_len, c->a, ENTRY_OBJECT | ENTRY_PLACE)) {
                *why = "path is not in the listing";
                return -1;
            }
            return 0;
        default:
            *why = "not a command";
            return -1;
    }
}

/* ---- the whole reply ---------------------------------------------------------------------- */

/* Bytes and lines, before anything is read as text: printable ASCII and "\n" only, every line
 * non-empty, short, and ended by a newline. A CR, a TAB or a NUL is a control byte, so CRLF fails
 * here. */
static int shape_ok(const char *r, size_t len, const char **why) {
    size_t run = 0;
    if (len == 0) { *why = "empty reply"; return 0; }
    if (len > WFS_ASK_REPLY_MAX) { *why = "reply too long"; return 0; }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)r[i];
        if (c == '\n') {
            if (run == 0) { *why = "empty line in the reply"; return 0; }
            run = 0;
        } else if (c < 0x20 || c > 0x7e) {
            *why = "control or non-ASCII byte in the reply";
            return 0;
        } else if (++run > WFS_ASK_LINE_MAX) {
            *why = "line too long";
            return 0;
        }
    }
    if (run != 0) { *why = "reply does not end with a newline"; return 0; }
    return 1;
}

/* "CMDS <k>" with k plain decimal 1..WFS_ASK_MAX_CMDS (no sign, no leading zero), else -1. */
static int head_count(const char *line, size_t len) {
    int k = 0;
    if (len < 6 || len > 8 || memcmp(line, "CMDS ", 5) != 0) return -1;
    if (line[5] < '1' || line[5] > '9') return -1;
    for (size_t i = 5; i < len; i++) {
        if (line[i] < '0' || line[i] > '9') return -1;
        k = k * 10 + (line[i] - '0');
    }
    return k <= WFS_ASK_MAX_CMDS ? k : -1;
}

/* "CANNOT <reason>": 1 reason of 1..WFS_ASK_REASON_MAX characters with no space at either end. */
static int cannot_head(const char *line, size_t len, char *reason) {
    if (len < 8 || len - 7 > WFS_ASK_REASON_MAX || memcmp(line, "CANNOT ", 7) != 0) return 0;
    if (line[7] == ' ' || line[len - 1] == ' ') return 0;
    memcpy(reason, line + 7, len - 7);
    reason[len - 7] = '\0';
    return 1;
}

static int fail(ask_reply_t *out, const char **why, const char *msg) {
    memset(out, 0, sizeof *out);
    *why = msg;
    return -1;
}

int ask_parse_reply(const char *reply, size_t len, const char *listing, size_t listing_len,
                    ask_reply_t *out, const char **why) {
    const char *dummy;
    if (out == NULL) return -1;
    if (why == NULL) why = &dummy;
    memset(out, 0, sizeof *out);
    *why = "bad reply";
    if (reply == NULL || !shape_ok(reply, len, why)) return fail(out, why, *why);

    size_t pos = 0;
    int k = -1;
    for (int line_no = 0; pos < len; line_no++) {
        const char *line = reply + pos;
        size_t n = (size_t)((const char *)memchr(line, '\n', len - pos) - line);
        pos += n + 1;
        if (line_no == 0) {
            if (cannot_head(line, n, out->reason)) {
                if (pos != len) return fail(out, why, "text after CANNOT");
                out->kind = ASK_REPLY_CANNOT;
                return 0;
            }
            k = head_count(line, n);
            if (k < 0) return fail(out, why, "head is not CMDS <k> or CANNOT <reason>");
            continue;
        }
        if (line_no > k) return fail(out, why, "more lines than the head says");
        char buf[WFS_ASK_LINE_MAX + 1];
        memcpy(buf, line, n);
        buf[n] = '\0';
        ask_cmd_t *c = &out->cmd[line_no - 1];
        if (ask_parse_line(buf, c, why) != 0 ||
            ask_cmd_in_listing(c, listing, listing_len, why) != 0) {
            return fail(out, why, *why);
        }
    }
    if (out->cmd[k - 1].kind == ASK_BAD) return fail(out, why, "fewer lines than the head says");
    out->kind = ASK_REPLY_CMDS;
    out->n = k;
    return 0;
}
