/* qnx/ask/request.c -- the request wfs-ask sends and the reply it reads (pure; request.h). */
#include <stdio.h>
#include <string.h>

#include "request.h"
#include "../eyes/sockio.h"

int ask_name_ok(const char *s, size_t n) {
    if (n == 0 || n > WFS_ASK_NAME_MAX || s[0] < 'a' || s[0] > 'z') return 0;
    for (size_t i = 1; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

int ask_groups_ok(const char *s) {
    for (int parts = 1; parts <= WFS_ASK_GROUPS_MAX; parts++) {
        size_t n = strcspn(s, ",");
        if (!ask_name_ok(s, n)) return 0;
        if (s[n] == '\0') return 1;
        s += n + 1;
    }
    return 0;
}

int ask_sentence_ok(const char *s) {
    size_t n = strlen(s);
    if (n == 0 || n >= WFS_ASK_SENTENCE_MAX_BYTES) return 0;
    for (size_t i = 0; i < n; i++) {
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7e) return 0;
    }
    return 1;
}

/* Plain decimal digits, 1..65535, nothing else. */
static int parse_port(const char *s, uint16_t *out) {
    unsigned long v = 0;
    size_t n = strlen(s);
    if (n == 0 || n > 5) return -1;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (unsigned long)(s[i] - '0');
    }
    if (v == 0 || v > 65535) return -1;
    *out = (uint16_t)v;
    return 0;
}

int ask_parse_args(int argc, char **argv, ask_opts_t *o) {
    o->host = WFS_ASK_HOST_DEFAULT;
    o->port = WFS_ASK_PORT_DEFAULT;
    o->yes = 0;
    o->sentence = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--yes") == 0) {
            o->yes = 1;
        } else if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) {
            o->host = argv[++i];
        } else if (strcmp(argv[i], "--coproc-port") == 0 && i + 1 < argc) {
            if (parse_port(argv[++i], &o->port) != 0) return -1;
        } else if (o->sentence == NULL && argv[i][0] != '-') {
            o->sentence = argv[i];
        } else {
            return -1;
        }
    }
    return o->sentence != NULL && ask_sentence_ok(o->sentence) ? 0 : -1;
}

int ask_listing_add(char *listing, size_t *len, size_t cap, const char *path, int is_object) {
    size_t n = strlen(path);
    for (size_t i = 0; i < n; i++) {
        if ((unsigned char)path[i] < 0x21 || (unsigned char)path[i] > 0x7e) return 0;
    }
    if (n == 0 || *len + n + 3 >= cap) return 0;
    memcpy(listing + *len, path, n);
    *len += n;
    if (!is_object) listing[(*len)++] = '/';
    listing[(*len)++] = '\n';
    return 1;
}

int ask_build_request(char *req, size_t cap, const char *user, const char *groups,
                      const char *listing, size_t listing_len, const char *sentence) {
    char tail[WFS_ASK_SENTENCE_MAX_BYTES + 32];
    if (!ask_name_ok(user, strlen(user)) || !ask_groups_ok(groups) || !ask_sentence_ok(sentence)) {
        return -1;
    }
    int t = snprintf(tail, sizeof tail, "\nRequest: %s\n", sentence);
    if (t <= 0 || (size_t)t >= sizeof tail) return -1;
    int h = snprintf(req, cap, "ASK %s %s %zu\n", user, groups, listing_len + (size_t)t);
    if (h <= 0 || (size_t)h + listing_len + (size_t)t >= cap) return -1;
    memcpy(req + h, listing, listing_len);
    memcpy(req + h + listing_len, tail, (size_t)t);
    return h + (int)listing_len + t;
}

/* How many lines follow the head: the k of "CMDS <k>" (plain digits, 1..WFS_ASK_MAX_CMDS), else
 * 0. This only says how many lines to wait for; ask_parse_reply judges the head. */
static int lines_after(const char *head, int n) {
    int k = 0;
    if (n < 6 || n > 8 || memcmp(head, "CMDS ", 5) != 0) return 0;
    for (int i = 5; i < n; i++) {
        if (head[i] < '0' || head[i] > '9') return 0;
        k = k * 10 + (head[i] - '0');
    }
    return k <= WFS_ASK_MAX_CMDS ? k : 0;
}

int ask_read_reply(int fd, uint64_t deadline_ns, char *buf, size_t cap) {
    size_t len = 0;
    for (int i = 0, want = 1; i < want; i++) {
        if (cap - len < WFS_ASK_LINE_MAX + 2) return -1;
        int n = eyes_tcp_read_line(fd, buf + len, WFS_ASK_LINE_MAX + 1, deadline_ns);
        if (n < 0) return -1;
        if (i == 0) want += lines_after(buf + len, n);
        len += (size_t)n;
        buf[len++] = '\n';
    }
    return (int)len;
}
