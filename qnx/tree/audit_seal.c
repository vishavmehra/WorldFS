/* qnx/tree/audit_seal.c -- seals wfs-tree's audit lines and keeps the last tag (see audit_seal.h).
 * Pure C11 and stdio: no QNX call. */
#include "audit_seal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SEAL_LINE_BUF (WFS_AUDIT_SEAL_LINE_MAX + AUDIT_CHAIN_FIELD_LEN + 2)
#define SEAL_NAME_BUF (WFS_AUDIT_SEAL_PATH_MAX + 48)

enum { SCAN_NONE, SCAN_GOOD, SCAN_UNSEALED, SCAN_BROKEN };

/* Of two states the one that matters more: they are in order of how much the caller must say. */
static int worse(int a, int b) {
    return a > b ? a : b;
}

/* The chain at the moment, with the key pointing into s (the struct may have been moved). */
static void chain_use_key(const audit_seal_t *s, audit_chain_t *c) {
    c->key = s->key_len > 0 ? s->key : NULL;
    c->key_len = s->key_len;
}

/* Reads the key file into s. A missing file is a plain chain and fine; one that is there but
 * empty, too big or unreadable is AUDIT_SEAL_KEY_BAD. */
static int load_key(audit_seal_t *s, const char *key_path) {
    const char *env = getenv("WFS_AUDIT_KEY");
    FILE *f;
    size_t n;
    s->key_len = 0;
    if (key_path == NULL || key_path[0] == '\0') {
        key_path = (env != NULL && env[0] != '\0') ? env : WFS_AUDIT_KEY_FILE_DEFAULT;
    }
    f = fopen(key_path, "rb");
    if (f == NULL) {
        return errno == ENOENT ? AUDIT_SEAL_OK : AUDIT_SEAL_KEY_BAD;
    }
    n = fread(s->key, 1, sizeof s->key, f);
    if (n == sizeof s->key && fgetc(f) != EOF) {
        n = 0;                                  /* longer than the verifier will read */
    }
    fclose(f);
    if (n == 0) {
        memset(s->key, 0, sizeof s->key);
        return AUDIT_SEAL_KEY_BAD;
    }
    s->key_len = n;
    return AUDIT_SEAL_OK;
}

/* The tag record beside the log, if there is a good one. */
static int read_tag(const char *tag_path, uint8_t tag[SHA256_DIGEST_LEN], uint64_t *n) {
    char rec[AUDIT_TAG_REC_LEN + 8];
    FILE *f = fopen(tag_path, "rb");
    size_t got;
    if (f == NULL) {
        return -1;
    }
    got = fread(rec, 1, sizeof rec, f);
    fclose(f);
    return audit_tag_parse(rec, got, tag, n);
}

/* Verifies the log one line at a time, so a log of any size needs no more memory than a line.
 * *c is the chain on entry (its key set) and the chain after the last good line on return. */
static int scan_log(const char *path, audit_chain_t *c, uint64_t tag_n,
                    uint8_t at_tag_n[SHA256_DIGEST_LEN], int *got_at_tag_n) {
    char line[SEAL_LINE_BUF], out[SEAL_LINE_BUF], field[AUDIT_CHAIN_FIELD_LEN + 1];
    int res = SCAN_GOOD;
    FILE *f = fopen(path, "rb");
    *got_at_tag_n = 0;
    if (f == NULL) {
        return SCAN_NONE;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        size_t len = strlen(line), body;
        audit_chain_t t = *c;
        if (len == 0 || line[len - 1] != '\n') {   /* torn, or longer than any line we write */
            res = SCAN_BROKEN;
            break;
        }
        line[--len] = '\0';
        body = audit_chain_body_len(line, len);
        if (body == len) {                         /* no chain field */
            res = (c->n == 0) ? SCAN_UNSEALED : SCAN_BROKEN;
            break;
        }
        if (len - body != AUDIT_CHAIN_FIELD_LEN) {
            res = SCAN_BROKEN;
            break;
        }
        memcpy(field, line + body, sizeof field - 1);
        field[sizeof field - 1] = '\0';
        line[body] = '\0';
        if (audit_chain_seal(&t, line, out, sizeof out) < 0 || strcmp(out + body, field) != 0) {
            res = SCAN_BROKEN;
            break;
        }
        *c = t;
        if (c->n == tag_n) {
            memcpy(at_tag_n, c->prev, SHA256_DIGEST_LEN);
            *got_at_tag_n = 1;
        }
    }
    fclose(f);
    return (res == SCAN_GOOD && c->n == 0) ? SCAN_NONE : res;
}

/* Moves path to "<path>.<kind>-<stamp><suffix>". 0, or -1 when it could not (or was not there). */
static int set_aside(const char *path, const char *kind, unsigned long long stamp,
                     const char *suffix) {
    char to[SEAL_NAME_BUF];
    if (snprintf(to, sizeof to, "%s.%s-%llu%s", path, kind, stamp, suffix) >= (int)sizeof to) {
        return -1;
    }
    return rename(path, to);
}

/* The tag record, rewritten in place. */
static int record_tag(audit_seal_t *s) {
    char rec[AUDIT_TAG_REC_LEN + 1];
    if (s->tag_fp == NULL) {
        return -1;
    }
    audit_tag_format(s->chain.prev, s->chain.n, rec);
    if (fseek(s->tag_fp, 0, SEEK_SET) != 0 ||
        fwrite(rec, 1, AUDIT_TAG_REC_LEN, s->tag_fp) != AUDIT_TAG_REC_LEN ||
        fflush(s->tag_fp) != 0) {
        return -1;
    }
    return 0;
}

int audit_seal_open(audit_seal_t *s, const char *log_path, const char *key_path) {
    char tag_path[SEAL_NAME_BUF];
    uint8_t tag[SHA256_DIGEST_LEN], at_n[SHA256_DIGEST_LEN];
    uint64_t tag_n = 0;
    int st, have_tag, got_at_n = 0, scan;
    unsigned long long stamp = (unsigned long long)time(NULL);
    if (s == NULL) {
        return AUDIT_SEAL_OFF;
    }
    memset(s, 0, sizeof *s);
    if (log_path == NULL || strlen(log_path) > WFS_AUDIT_SEAL_PATH_MAX ||
        snprintf(tag_path, sizeof tag_path, "%s.tag", log_path) >= (int)sizeof tag_path) {
        return AUDIT_SEAL_OFF;
    }
    st = load_key(s, key_path);
    audit_chain_init(&s->chain, NULL, 0);
    chain_use_key(s, &s->chain);
    have_tag = read_tag(tag_path, tag, &tag_n) == 0;
    scan = scan_log(log_path, &s->chain, have_tag ? tag_n : 0, at_n, &got_at_n);
    if (scan == SCAN_UNSEALED || scan == SCAN_BROKEN) {
        int broken = scan == SCAN_BROKEN;
        if (set_aside(log_path, broken ? "broken" : "unsealed", stamp, "") != 0) {
            return AUDIT_SEAL_OFF;                 /* never chain onto a log that is not good */
        }
        if (broken && have_tag) {                  /* the pair stays together: <aside>.tag */
            char from[SEAL_NAME_BUF], to[SEAL_NAME_BUF];
            snprintf(from, sizeof from, "%s", tag_path);
            snprintf(to, sizeof to, "%s.broken-%llu.tag", log_path, stamp);
            (void)rename(from, to);
        }
        audit_chain_init(&s->chain, NULL, 0);
        chain_use_key(s, &s->chain);
        st = worse(st, broken ? AUDIT_SEAL_BROKEN_MOVED : AUDIT_SEAL_UNSEALED_MOVED);
    } else if (have_tag && tag_n > 0 &&
               (s->chain.n < tag_n || !got_at_n || memcmp(at_n, tag, sizeof at_n) != 0)) {
        /* Cut off the end, emptied, or not the log the tag was kept for: keep the record. */
        (void)set_aside(tag_path, "cut", stamp, "");
        st = worse(st, AUDIT_SEAL_CUT);
    }
    s->tag_fp = fopen(tag_path, "w+b");
    s->on = 1;
    if (record_tag(s) != 0) {                      /* also covers a NULL tag_fp */
        st = AUDIT_SEAL_OFF;                       /* the worst there is */
        if (s->tag_fp != NULL) {
            fclose(s->tag_fp);
            s->tag_fp = NULL;
        }
    }
    return st;
}

int audit_seal_write(audit_seal_t *s, FILE *fp, const char *line, size_t n) {
    char out[SEAL_LINE_BUF], body[WFS_AUDIT_SEAL_LINE_MAX + 1];
    const char *w = line;
    size_t wn = n;
    int sealed = 0, rc = 0;
    if (s != NULL && s->on) {
        int m = -1;
        if (n >= 1 && line[n - 1] == '\n' && n - 1 <= WFS_AUDIT_SEAL_LINE_MAX) {
            memcpy(body, line, n - 1);
            body[n - 1] = '\0';
            s->pending = s->chain;
            chain_use_key(s, &s->pending);
            m = audit_chain_seal(&s->pending, body, out, sizeof out - 1);
        }
        if (m > 0) {
            out[m] = '\n';
            w = out;
            wn = (size_t)m + 1;
            sealed = 1;
        } else {
            rc = -1;                               /* written unsealed: the verifier names it */
        }
    }
    if (fwrite(w, 1, wn, fp) != wn || fflush(fp) != 0) {
        return -1;
    }
    if (sealed) {                                  /* the chain moves on for a line that is on disk */
        s->chain = s->pending;
        chain_use_key(s, &s->chain);
        if (record_tag(s) != 0) {
            rc = -1;
        }
    }
    return rc;
}

void audit_seal_close(audit_seal_t *s) {
    if (s != NULL && s->tag_fp != NULL) {
        fclose(s->tag_fp);
        s->tag_fp = NULL;
    }
}

const char *audit_seal_state_text(int state) {
    switch (state) {
    case AUDIT_SEAL_OK:
        return "";
    case AUDIT_SEAL_UNSEALED_MOVED:
        return "the old audit log had no chain fields; it was moved aside and a sealed one starts";
    case AUDIT_SEAL_BROKEN_MOVED:
        return "the old audit log does not verify; it was moved aside (with its tag) and a new "
               "chain starts";
    case AUDIT_SEAL_CUT:
        return "the audit log is shorter than its last tag says, or is not the log the tag was "
               "kept for; lines were cut off or replaced";
    case AUDIT_SEAL_KEY_BAD:
        return "the audit key file exists but cannot be used; sealing with a plain chain";
    default:
        return "the audit log cannot be sealed; lines are written unsealed";
    }
}
