/* qnx/tools/wfs_audit_verify.c -- the program behind `wfs audit verify` (P1-23).
 *
 * Reads a signed audit log (qnx/tree/audit_chain.h: each line ends in " chain=<64 hex>") and
 * checks the chain from the first line to the last, with the same code that sealed it. It changes
 * nothing, needs no /world and can run on a copy of the log on any machine.
 *
 *   wfs-audit verify [-k keyfile] [-t last-tag|@tagfile] [logfile]
 *
 *   logfile  default $WFS_AUDIT, else /var/worldfs/audit.log (env.template.md, audit_file)
 *   -k       the key the tree seals with: the file's bytes, all of them (no newline is dropped).
 *            Default $WFS_AUDIT_KEY. Without a key only a plain hash chain can be checked, which is
 *            evidence against a careless edit, not against someone who can recompute the tags.
 *   -t       the tag of the last line, 64 hex digits, as kept somewhere else when the log was
 *            closed. Lines cut off the END of a log leave a chain that still verifies; only this
 *            comparison shows it. "-t @FILE" reads a tag RECORD instead (the tree writes one
 *            beside its log, "<log>.tag": the last tag and the line count, audit_chain.h). With no
 *            -t, "<log>.tag" is used when it is there. A record is read BEFORE the log, so a line
 *            the tree adds in between never looks like a cut: the log must hold the record's line
 *            count and that line must carry the recorded tag; lines after it are fine and counted.
 *
 * Where it breaks: the first bad line is named. A line that was changed is that line. A line that
 * was removed or moved is the first line after the gap or the swap, because the tag of every line
 * after it no longer follows the one before.
 *
 * Exit status as wfs(1): 0 the log verifies, 1 it is broken (or the last tag differs), 3 wrong
 * arguments, 5 a file could not be read. Build (a BUILD-REQUEST, the Makefile is not this lane's):
 * this file, qnx/tree/audit_chain.c and qnx/tree/sha256.c, with -Iqnx/common. The logic is in
 * audit_run(), which fills caller buffers; main() only prints them, so a host test can call it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tree/audit_chain.h"

#define AUDIT_EXIT_OK         0
#define AUDIT_EXIT_BROKEN     1
#define AUDIT_EXIT_USAGE      3
#define AUDIT_EXIT_UNREADABLE 5

/* CONFIG-REQUEST: move to config.h. The largest log read whole, in bytes (about 28000 lines of the
 * length content.md 7.2 gives); a longer one is verified one rotated segment at a time. */
#define WFS_AUDIT_VERIFY_MAX_BYTES (4u * 1024u * 1024u)
/* CONFIG-REQUEST: move to config.h. The largest key file, in bytes. */
#define WFS_AUDIT_KEY_MAX 256u
/* The longest "<log>.tag" the tool builds for itself; a longer log path needs -t @FILE. */
#define WFS_AUDIT_TAG_PATH_MAX 200u
/* The report buffer: a file name, a sentence of at most 200 bytes, two more sentences. */
#define WFS_AUDIT_OUT_MAX 1024u

static const char USAGE[] =
    "usage: wfs audit verify [-k keyfile] [-t last-tag|@tagfile] [logfile]\n";
static const char DEFAULT_LOG[] = "/var/worldfs/audit.log";

static char g_log[WFS_AUDIT_VERIFY_MAX_BYTES + 1u];
static uint8_t g_key[WFS_AUDIT_KEY_MAX + 1u];

/* Whole file into buf (cap bytes at most); the length, or -1 when it cannot be opened. */
static long slurp(const char *path, void *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (f == NULL) {
        return -1;
    }
    n = fread(buf, 1, cap, f);
    fclose(f);
    return (long)n;
}

static int fail(char *err, size_t errcap, int code, const char *what, const char *path) {
    snprintf(err, errcap, "wfs audit: %s %s\n", what, path);
    return code;
}

/* The whole tool. out and err are caller buffers (out holds up to WFS_AUDIT_OUT_MAX bytes). */
static int audit_run(int argc, char **argv, char *out, size_t outcap, char *err, size_t errcap) {
    const char *file = NULL, *key_path = NULL, *tag_hex = NULL, *rec_path = NULL;
    uint8_t want[SHA256_DIGEST_LEN], rec_tag[SHA256_DIGEST_LEN];
    char auto_tag[WFS_AUDIT_TAG_PATH_MAX];
    uint64_t rec_n = 0;
    int have_rec = 0, rec_optional = 0;
    audit_verify_t v;
    char line[200], got_hex[SHA256_HEX_LEN];
    long n, kn = 0;
    int i;
    out[0] = err[0] = '\0';
    if (argc >= 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        snprintf(out, outcap, "%s", USAGE);
        return AUDIT_EXIT_OK;
    }
    if (argc < 2 || strcmp(argv[1], "verify") != 0) {
        snprintf(err, errcap, "%s", USAGE);
        return AUDIT_EXIT_USAGE;
    }
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-k") == 0 && i + 1 < argc && key_path == NULL) {
            key_path = argv[++i];
        } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc && tag_hex == NULL) {
            tag_hex = argv[++i];
        } else if (argv[i][0] != '-' && file == NULL) {
            file = argv[i];
        } else {
            snprintf(err, errcap, "%s", USAGE);
            return AUDIT_EXIT_USAGE;
        }
    }
    if (tag_hex != NULL && tag_hex[0] != '@' &&
        sha256_from_hex(tag_hex, strlen(tag_hex), want) != 0) {
        snprintf(err, errcap, "wfs audit: the last tag must be 64 hex digits, or @file\n%s", USAGE);
        return AUDIT_EXIT_USAGE;
    }
    if (key_path == NULL) {
        key_path = getenv("WFS_AUDIT_KEY");
    }
    if (file == NULL) {
        file = getenv("WFS_AUDIT");
    }
    if (file == NULL || file[0] == '\0') {
        file = DEFAULT_LOG;
    }
    /* A tag record, from -t @FILE or else <log>.tag if it is there. Read before the log. */
    if (tag_hex != NULL && tag_hex[0] == '@') {
        rec_path = tag_hex + 1;
    } else if (tag_hex == NULL && strlen(file) + 5 <= sizeof auto_tag) {
        snprintf(auto_tag, sizeof auto_tag, "%s.tag", file);
        rec_path = auto_tag;
        rec_optional = 1;
    }
    if (rec_path != NULL) {
        char rec[AUDIT_TAG_REC_LEN + 8];
        long rn = slurp(rec_path, rec, sizeof rec);
        if (rn < 0 && !rec_optional) {
            return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "cannot read", rec_path);
        }
        if (rn >= 0) {
            if (audit_tag_parse(rec, (size_t)rn, rec_tag, &rec_n) != 0) {
                return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "not a tag record:", rec_path);
            }
            have_rec = 1;
        }
    }
    if (key_path != NULL && key_path[0] != '\0') {
        kn = slurp(key_path, g_key, WFS_AUDIT_KEY_MAX + 1u);
        if (kn < 0) {
            return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "cannot read", key_path);
        }
        if (kn == 0 || (size_t)kn > WFS_AUDIT_KEY_MAX) {
            /* An empty key would quietly check a plain chain, which a keyed log never passes. */
            return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "the key is empty or too long:",
                        key_path);
        }
    }
    n = slurp(file, g_log, WFS_AUDIT_VERIFY_MAX_BYTES + 1u);
    if (n < 0) {
        return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "cannot read", file);
    }
    if ((size_t)n > WFS_AUDIT_VERIFY_MAX_BYTES) {
        return fail(err, errcap, AUDIT_EXIT_UNREADABLE, "too long to verify whole:", file);
    }
    (void)audit_verify_log(g_log, (size_t)n, kn > 0 ? g_key : NULL, (size_t)kn, &v);
    audit_verify_text(&v, line, sizeof line);
    if (v.bad_line != 0) {
        size_t used = (size_t)snprintf(out, outcap, "%s:%llu: error: %s", file,
                                       (unsigned long long)v.bad_line, line);
        if (v.code == AUDIT_VERIFY_MISMATCH && used < outcap) {
            if (v.bad_line == 1) {
                snprintf(out + used, outcap - used, "Line 1 was changed, or the log does not "
                         "start at the beginning of the chain.\n");
            } else {
                snprintf(out + used, outcap - used,
                         "Lines 1 to %llu are intact. Line %llu was changed, or a line was "
                         "removed or moved just before it.\n",
                         (unsigned long long)(v.bad_line - 1u), (unsigned long long)v.bad_line);
            }
        }
        return AUDIT_EXIT_BROKEN;
    }
    if (tag_hex != NULL && !have_rec && memcmp(want, v.last, SHA256_DIGEST_LEN) != 0) {
        sha256_to_hex(v.last, got_hex);
        snprintf(out, outcap,
                 "%s: error: the chain verifies, but its last tag is %s, not the one given. Lines "
                 "were cut off the end or added.\n",
                 file, got_hex);
        return AUDIT_EXIT_BROKEN;
    }
    if (have_rec && rec_n > 0) {
        audit_verify_t at;
        size_t cut = 0;
        uint64_t seen = 0;
        while (cut < (size_t)n && seen < rec_n) {          /* the bytes of the first rec_n lines */
            seen += g_log[cut++] == '\n';
        }
        if (v.lines < rec_n) {
            snprintf(out, outcap,
                     "%s: error: the chain verifies, but the log has %llu lines and its tag record "
                     "says %llu. Lines were cut off the end.\n",
                     file, (unsigned long long)v.lines, (unsigned long long)rec_n);
            return AUDIT_EXIT_BROKEN;
        }
        (void)audit_verify_log(g_log, cut, kn > 0 ? g_key : NULL, (size_t)kn, &at);
        if (memcmp(rec_tag, at.last, SHA256_DIGEST_LEN) != 0) {
            snprintf(out, outcap,
                     "%s: error: the chain verifies, but line %llu does not carry the tag in the "
                     "tag record. This is not the log the record was kept for, or it was "
                     "rewritten.\n",
                     file, (unsigned long long)rec_n);
            return AUDIT_EXIT_BROKEN;
        }
        line[strcspn(line, "\n")] = '\0';                  /* one sentence: the report adds more */
        snprintf(out, outcap, "%s: %s, tag record matches line %llu", file, line,
                 (unsigned long long)rec_n);
        if (v.lines > rec_n) {
            size_t used = strlen(out);
            snprintf(out + used, outcap - used, " (%llu lines were added after it)",
                     (unsigned long long)(v.lines - rec_n));
        }
        strncat(out, "\n", outcap - strlen(out) - 1);
        return AUDIT_EXIT_OK;
    }
    snprintf(out, outcap, "%s: %s", file, line);
    return AUDIT_EXIT_OK;
}

#ifndef WFS_AUDIT_NO_MAIN
int main(int argc, char **argv) {
    char out[WFS_AUDIT_OUT_MAX];
    char err[256];
    int rc = audit_run(argc, argv, out, sizeof out, err, sizeof err);
    fputs(out, stdout);
    fputs(err, stderr);
    return rc;
}
#endif
