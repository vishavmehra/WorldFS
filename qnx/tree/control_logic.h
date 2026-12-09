/* qnx/tree/control_logic.h -- the .wfs control files as pure functions (filesystem-spec section
 * 6, FS-81 to FS-85; content.md 6). The glue (control.c) wraps these: it reads the caller's
 * credentials, calls ctl_parse_write on a complete write, and carries out the action returned.
 *
 * Every write is untrusted. It is bounded, it is never copied into a reply (a refusal sentence
 * is built from fixed text and numbers only), and the action it yields can only affect the
 * file it was written to: mode gives a mode, estop gives a stop or a re-arm, plan gives a dry
 * run, rules gives a reload. Nothing here reads a clock, takes a lock or calls the OS.
 *
 * The check order for a write is fixed (FS-110): the file takes writes at all (EACCES), the
 * caller may write it (EACCES), the text is well formed and in bounds (EINVAL), the state allows
 * it (EBUSY). The one exception is estop: "1" needs nothing but the text itself, FS-81.
 */
#ifndef WFS_CONTROL_LOGIC_H
#define WFS_CONTROL_LOGIC_H

#include <stddef.h>
#include <stdint.h>

#include "ipc.h"       /* WFS_WHY_LEN, WFS_RULES_MAX_BYTES */
#include "perm_logic.h"
#include "resolve.h"   /* res_ctl_e */

/* Callers with a stored why or plan text; one plan path (NUL included); one stored plan result. */
#define WFS_CTL_CALLERS_MAX     16    /* CONFIG-REQUEST: move to config.h */
#define WFS_CTL_PATH_MAX        256   /* CONFIG-REQUEST: move to config.h */
#define WFS_CTL_PLAN_TEXT_MAX   768   /* CONFIG-REQUEST: move to config.h */

typedef enum { CMODE_OBSERVE, CMODE_SIMULATE, CMODE_ACT, CMODE_COUNT } ctl_mode_e;

typedef enum {
    CTLA_NONE,           /* nothing to do (always with an errno)                   */
    CTLA_SET_MODE,       /* make ctl_write_t.mode the world's mode                 */
    CTLA_ESTOP_SET,      /* stop (FS-81, FS-82: at the caller's priority)          */
    CTLA_ESTOP_CLEAR,    /* re-arm; the safety monitor may still refuse with EBUSY */
    CTLA_PLAN_MV,        /* dry-run a move: src and dst, relative to /world        */
    CTLA_PLAN_RM,        /* dry-run a discard: src                                 */
    CTLA_RULES_RELOAD    /* hand rules[0..rules_len) to the referee as it is       */
} ctl_action_e;

typedef struct {
    ctl_action_e action;
    ctl_mode_e   mode;                   /* CTLA_SET_MODE                                  */
    char         src[WFS_CTL_PATH_MAX];  /* CTLA_PLAN_MV, CTLA_PLAN_RM: path as written    */
    char         dst[WFS_CTL_PATH_MAX];  /* CTLA_PLAN_MV                                   */
    const char  *rules;                  /* CTLA_RULES_RELOAD: points into the caller's buf */
    size_t       rules_len;
    char         why[WFS_WHY_LEN];       /* with an errno: the sentence for the caller's why;
                                            "" on success. Fixed text and numbers only. */
} ctl_write_t;

/* Facts the glue knows and the text cannot say. */
typedef struct {
    int latch_stopped;   /* the safety latch is stopped and has not been re-armed (FS-85) */
} ctl_state_t;

/* Judges ONE complete write of buf[0..len) to control file ctl by cred. Returns 0 and fills out
 * with an action, or an errno (EACCES, EINVAL, EBUSY) with out->action = CTLA_NONE and a why
 * sentence. cred may be NULL only in the sense "unknown caller": then nothing but a stop is
 * allowed. st NULL counts as stopped (fail safe). operator_gid names the operator group.
 * For rules and plan the caller gathers the whole text first. */
int ctl_parse_write(res_ctl_e ctl, const wfs_cred_t *cred, uint32_t operator_gid,
                    const ctl_state_t *st, const char *buf, size_t len, ctl_write_t *out);

/* What a read of mode and estop returns (content.md 6.2, 6.3): "observe\n", "0\n". Return the
 * length, or -1 if it does not fit n or the argument is out of range. */
int ctl_format_mode(ctl_mode_e mode, char *buf, size_t n);
int ctl_format_estop(int stopped, char *buf, size_t n);

/* FS-84: the why sentence after a failed rules write. line is the referee's error line (0 if it
 * did not say). Returns the length, or -1 if it does not fit. */
int ctl_rules_fail_why(uint32_t line, char *buf, size_t n);

/* ---- per-caller why and plan texts (FS-83) ----------------------------------------------- */

typedef enum { CTX_WHY, CTX_PLAN } ctl_text_e;

typedef struct {
    uint32_t uid;
    int      used;
    uint64_t stamp;                      /* when this caller's text was last set */
    char     why[WFS_WHY_LEN];
    char     plan[WFS_CTL_PLAN_TEXT_MAX];
} ctl_slot_t;

typedef struct {
    ctl_slot_t slot[WFS_CTL_CALLERS_MAX];
    uint64_t   clock;
} ctl_texts_t;

void ctl_texts_init(ctl_texts_t *t);

/* Stores text for uid, cut to the slot size, control bytes except '\n' turned into '?'. When the
 * table is full and uid has no slot, the caller whose text is oldest loses its slot. */
void ctl_text_set(ctl_texts_t *t, ctl_text_e which, uint32_t uid, const char *text);

/* Copies uid's text into out (NUL-terminated, cut to n). Returns the stored length; 0 and "" if
 * uid has none. Never returns another caller's text. */
int ctl_text_get(const ctl_texts_t *t, ctl_text_e which, uint32_t uid, char *out, size_t n);

/* Empties one text of uid (content.md 4.4: why is empty after a success); frees the slot when
 * both texts are empty. */
void ctl_text_clear(ctl_texts_t *t, ctl_text_e which, uint32_t uid);

#endif /* WFS_CONTROL_LOGIC_H */
