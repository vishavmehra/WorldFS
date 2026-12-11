/* qnx/tree/audit_seal.h -- seals every line wfs-tree writes to the audit log (P1-23) and keeps the
 * tag of the last line where `wfs audit verify` can compare it.
 *
 * What lives where (PROPOSED, the user may move either):
 *
 *   key  /etc/worldfs/audit.key   root-owned, mode 0400, read ONCE at start-up into this process's
 *        memory and never logged or written back. It sits beside the rules file (/etc/worldfs)
 *        because both are site configuration that wfs-tree reads and no other process may write.
 *        $WFS_AUDIT_KEY names another file, the same variable `wfs audit verify` reads, so one
 *        export serves both. No key file at all gives a plain hash chain: tamper evidence against
 *        a careless edit only (audit_chain.h). A key file that is empty, too big or unreadable
 *        gives the plain chain too, and the audit log counts as degraded (FS-123), so it is loud.
 *   tag  <log>.tag                 the last tag and the line count, one fixed-size record that is
 *        rewritten in place after each line reaches the disk (audit_chain.h, audit_tag_format).
 *        Beside the log, so `wfs audit verify` finds it without being told, and the pair moves
 *        together when a log is set aside. HONEST LIMIT: it is on the same disk as the log. It
 *        shows lines cut off the end to anyone who cannot also rewrite this record; to stop
 *        someone with write access to both, copy the record off the box (the host, a console log).
 *
 * At start-up the existing log is verified line by line (constant memory), then:
 *   - it verifies, and is no shorter than its tag says: the chain carries on from its last tag;
 *   - it was written before sealing existed (line 1 has no chain field): moved to
 *     <log>.unsealed-<time>, a new log starts, nothing is degraded;
 *   - it does not verify: moved to <log>.broken-<time> with its tag record (<that>.tag), a new
 *     chain starts in a new log, and the log is degraded. The tree never chains onto a bad log;
 *   - it verifies but is shorter than its tag, or does not match the tag of that line: the tag
 *     record is kept as <log>.tag.cut-<time> as evidence, the chain carries on from what is on
 *     disk, and the log is degraded.
 * Pure C11 and stdio: no QNX call, so it builds and is tested on the host.
 */
#ifndef WFS_AUDIT_SEAL_H
#define WFS_AUDIT_SEAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "audit_chain.h"

/* CONFIG-REQUEST: move to config.h. Where the key file is when $WFS_AUDIT_KEY is not set. */
#define WFS_AUDIT_KEY_FILE_DEFAULT "/etc/worldfs/audit.key"
/* CONFIG-REQUEST: move to config.h. The largest key file, in bytes (the verifier's limit too). */
#define WFS_AUDIT_SEAL_KEY_MAX     256
/* CONFIG-REQUEST: move to config.h. The longest log line the start-up check reads. */
#define WFS_AUDIT_SEAL_LINE_MAX    1024
/* The longest log path: the aside names add a suffix and the time. */
#define WFS_AUDIT_SEAL_PATH_MAX    192

typedef enum {
    AUDIT_SEAL_OK = 0,          /* sealing on: a new log, or one that verified and carries on   */
    AUDIT_SEAL_UNSEALED_MOVED,  /* an old log without chain fields was moved aside; nothing wrong */
    AUDIT_SEAL_BROKEN_MOVED,    /* the old log did not verify; moved aside. DEGRADED             */
    AUDIT_SEAL_CUT,             /* the log is shorter than, or differs from, its tag. DEGRADED   */
    AUDIT_SEAL_KEY_BAD,         /* a key file exists but cannot be used; plain chain. DEGRADED   */
    AUDIT_SEAL_OFF              /* the log path is unusable, or the tag cannot be written: lines
                                 * are written unsealed (or not at all). DEGRADED                */
} audit_seal_state_e;

/* DEGRADED states are the ones that must set audit_degraded. */
#define AUDIT_SEAL_IS_DEGRADED(st) ((st) >= AUDIT_SEAL_BROKEN_MOVED)

typedef struct {
    audit_chain_t chain;        /* after the last line that reached the disk                    */
    audit_chain_t pending;      /* after the line being written                                 */
    uint8_t       key[WFS_AUDIT_SEAL_KEY_MAX];
    size_t        key_len;
    FILE         *tag_fp;       /* the tag record, rewritten in place; NULL if it cannot be     */
    int           on;           /* 1 once audit_seal_open has run and the log can be sealed     */
} audit_seal_t;

/* Call once, BEFORE the log is opened for append: it may move an old log aside. key_path may be
 * NULL for the default. Returns an audit_seal_state_e; s is usable whatever it returns. */
int audit_seal_open(audit_seal_t *s, const char *log_path, const char *key_path);

/* Seals line (n bytes, ends in a newline, no chain field), writes it to fp and flushes, then
 * records the tag. Returns 0, or -1 when the line could not be sealed or reach the disk or the
 * tag could not be recorded (the caller sets the degraded flag). A line that cannot be sealed
 * (a control character in it, audit_chain.h) is still written, unsealed, so the log shows the
 * gap: the verifier names that line. When sealing is off it is a plain fwrite and fflush. The
 * chain moves on only for a line that reached the disk. */
int audit_seal_write(audit_seal_t *s, FILE *fp, const char *line, size_t n);

/* Closes the tag record. The tree runs until it is killed; tests call it. */
void audit_seal_close(audit_seal_t *s);

/* One sentence for the log of a state, "" for AUDIT_SEAL_OK. */
const char *audit_seal_state_text(int state);

#endif /* WFS_AUDIT_SEAL_H */
