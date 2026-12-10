/* qnx/tree/tl_path.c -- the plain text of a path for the audit line and .history (pure).
 *
 * The resolver decides what a path means; this only makes the text the user typed into the text
 * the logs keep, so "orders//1042/./gear" and "orders/1042/gear" read the same line.
 */
#include <errno.h>
#include <string.h>

#include "tree_api.h"

int tl_path_clean(const char *path, char *out, size_t cap) {
    size_t n = 0;

    if (path == NULL || out == NULL || cap == 0) {
        return EINVAL;
    }
    out[0] = '\0';
    while (*path != '\0') {
        const char *e;
        size_t len;

        while (*path == '/') {
            path++;
        }
        if (*path == '\0') {
            break;
        }
        e = strchr(path, '/');
        len = e != NULL ? (size_t)(e - path) : strlen(path);
        if (len == 1 && path[0] == '.') {
            /* stays where it is */
        } else if (len == 2 && path[0] == '.' && path[1] == '.') {
            char *slash = strrchr(out, '/');
            if (n == 0) {
                return EINVAL;                      /* above the root */
            }
            n = slash != NULL ? (size_t)(slash - out) : 0u;
            out[n] = '\0';
        } else {
            size_t need = n + (n > 0 ? 1u : 0u) + len + 1u;
            if (need > cap) {
                out[0] = '\0';
                return EINVAL;
            }
            if (n > 0) {
                out[n++] = '/';
            }
            memcpy(out + n, path, len);
            n += len;
            out[n] = '\0';
        }
        path += len;
    }
    return 0;
}

int tl_path_split(const char *clean, char *parent, size_t pcap, char *leaf, size_t lcap) {
    const char *slash;
    size_t plen;

    if (parent == NULL || leaf == NULL || pcap == 0 || lcap == 0) {
        return EINVAL;
    }
    parent[0] = '\0';                  /* callers that ignore an EINVAL still read empty strings */
    leaf[0] = '\0';
    if (clean == NULL || clean[0] == '\0') {
        return EINVAL;
    }
    slash = strrchr(clean, '/');
    plen = slash != NULL ? (size_t)(slash - clean) : 0u;
    if (plen >= pcap || strlen(slash != NULL ? slash + 1 : clean) >= lcap) {
        return EINVAL;
    }
    memcpy(parent, clean, plen);
    parent[plen] = '\0';
    strcpy(leaf, slash != NULL ? slash + 1 : clean);
    return 0;
}
