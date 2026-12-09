/* qnx/referee/rules.h -- site rules: parser and matcher (pure, no I/O, no allocation).
 *
 * The rules file is text, one rule per line (design-doc 11.3, technical-doc 5.17). The docs
 * give examples only, so the grammar below is this module's reading of them. Blank lines and
 * everything after a '#' are ignored. Words are separated by spaces or tabs. Values contain
 * letters, digits and . _ - / : only.
 *
 * A value that could never match is refused at load, with its line number (RULES_ERR_FORM):
 * paths (zone, on=) are written like bench/left, in lower case, with no /world prefix, no
 * trailing /, no // and no . or .. component; class= and name= are lower case and hold no /.
 *
 *   deny  move|place <subject> [on <cond>] [unless group=<name|gid>|uid=<n>]
 *   limit place on=<path> load<=<grams>
 *   keep  <subject> upright
 *   slow  <subject> speed<=<fraction 0..1>
 *   zone  <path> closed [when hand_present]
 *
 *   <subject>, <cond> := any | class=<c> | name=<n> | fragile=0|1 | container=0|1
 *
 * <subject> describes the object being moved; "on <cond>" describes the destination.
 * Matching walks the table top to bottom. The FIRST deny or closed zone that matches wins;
 * limit, keep and slow accumulate (tightest limit, lowest speed).
 *
 * move and place (the docs give no more than the examples, so this is the module's reading):
 * every request moves one object and places it at one destination, so `deny move S on D` and
 * `deny place S on D` are the same test and fire together. The word says which half the site
 * is thinking of; it changes nothing. A deny that matches is a refusal either way, so reading
 * the word the wrong way can only refuse more, never less. limit takes `place` only: its
 * on=<path> is the destination.
 *
 * keep <subject> upright: the referee refuses to move a matching object that is tilted more
 * than WFS_LOADED_TILT_MAX_RAD now (upright.h), with the rule's line in the why, and always
 * rests it upright (placement turns about z only). It does not and cannot check the carry: that
 * is the planner's, which grasps top-down, and no message carries the rule to it.
 *
 *   class=<c>  Fails closed (SEC-01). When the label confidence is below WFS_LABEL_CONF_MIN, or
 *              is NaN, or the class is unknown, the thing could be anything, so the condition
 *              counts as matched; the effect says so (deny_uncertain) and the why says the
 *              label is uncertain. There is no allow verb, so nothing ever matches the other way.
 *   name=<n>   Matches the name exactly, or the name without one trailing ".<digits>" (SEC-02:
 *              the second gear is "gear.2", and "name=gear" covers it).
 *   zone <p>   Covers p and everything below it, by whole path components (SEC-04): "orders"
 *              covers "orders/1042" and not "orders2".
 *
 * A parse error leaves nothing half-loaded for the caller: parse into a scratch table and
 * swap it in only on success, so the old rules stay active (technical-doc 5.17). At boot there
 * are no old rules: call rules_load(), which never yields "no rules" (SEC-06, see below). A file
 * that holds no rule at all (empty, blank, or only comments) is a failed load too (SEC-64): it is
 * what a file cut short or emptied by a failed write looks like. A last line that holds a rule but
 * has no newline after it is refused too (SEC-65): the file may have been cut in the middle of the
 * rule, and "deny move class=solvent" cut after "class=sol" reads as a rule that never matches.
 * A last line that is only blank or a comment may lack the newline.
 */
#ifndef WFS_RULES_H
#define WFS_RULES_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"      /* WFS_RULE_TEXT_LEN: one stored rule text holds any line accepted */
#include "ipc.h"

#define WFS_RULES_MAX       64
#define WFS_RULE_VAL_LEN    48
#define WFS_RULE_LINE_MAX   255
#define WFS_RULE_TOKENS_MAX 12
#define WFS_RULE_FILE_LEN   64      /* a file name kept for the failure sentence, cut to fit */

typedef enum { RULE_DENY = 1, RULE_LIMIT, RULE_KEEP, RULE_SLOW, RULE_ZONE } wfs_rule_verb_e;
typedef enum { RULE_OP_NONE = 0, RULE_OP_MOVE, RULE_OP_PLACE } wfs_rule_op_e;
typedef enum {
    RULE_KEY_ANY = 0, RULE_KEY_CLASS, RULE_KEY_NAME, RULE_KEY_FRAGILE, RULE_KEY_CONTAINER,
    RULE_KEY_ON
} wfs_rule_key_e;
typedef enum { RULE_UNLESS_NONE = 0, RULE_UNLESS_GROUP, RULE_UNLESS_UID } wfs_rule_unless_e;

typedef enum {
    RULES_OK = 0,
    RULES_ERR_VERB,        /* first word is not a rule verb              */
    RULES_ERR_OP,          /* deny or limit without move/place           */
    RULES_ERR_COND,        /* bad subject, condition or value            */
    RULES_ERR_SYNTAX,      /* missing or extra words                     */
    RULES_ERR_NUMBER,      /* load<= or speed<= value is not a number    */
    RULES_ERR_RANGE,       /* number outside its allowed range           */
    RULES_ERR_TOO_LONG,    /* a line or a rule text is too long          */
    RULES_ERR_TOO_MANY,    /* more than WFS_RULES_MAX rules              */
    RULES_ERR_CHAR,        /* a control or non-ASCII character           */
    RULES_ERR_TOO_BIG,     /* text longer than WFS_RULES_MAX_BYTES       */
    RULES_ERR_FORM,        /* a value that could never match: see the top */
    RULES_ERR_UNREADABLE,  /* the file could not be read at all          */
    RULES_ERR_EMPTY,       /* the file holds no rule at all (SEC-64)     */
    RULES_ERR_CUT          /* the last line has no end of line (SEC-65)  */
} wfs_rules_err_e;

typedef struct {
    uint8_t key;                       /* wfs_rule_key_e              */
    uint8_t num;                       /* fragile / container: 0 or 1 */
    char    val[WFS_RULE_VAL_LEN];     /* class, name or path         */
} wfs_rule_cond_t;

typedef struct {
    uint8_t  verb;                     /* wfs_rule_verb_e             */
    uint8_t  op;                       /* wfs_rule_op_e (deny): a label, see the top */
    uint8_t  unless_kind;              /* wfs_rule_unless_e           */
    uint8_t  when_hand;                /* zone: closed only while a hand is present */
    uint8_t  upright;                  /* keep                        */
    uint8_t  _pad[3];
    uint32_t line;                     /* 1-based line number in the file */
    uint32_t unless_num;               /* group gid or uid, when numeric  */
    uint32_t unless_is_num;
    double   value;                    /* limit: kg; slow: fraction   */
    wfs_rule_cond_t subject;
    wfs_rule_cond_t dest;
    char     unless_val[WFS_RULE_VAL_LEN];   /* group name, when not numeric */
    char     zone[WFS_RULE_VAL_LEN];
    char     text[WFS_RULE_TEXT_LEN];        /* the line, spaces collapsed, for why */
} wfs_rule_t;

typedef struct {
    uint32_t n;
    /* failed: the rules did not load. n is 0, and the table is NOT "no rules": the referee
     * refuses every move (check "rules") with a sentence naming fail_file, fail_line and the
     * reason for fail_code. rules_parse() sets it on every failure, so a half-used failed
     * parse can never read as an empty, permissive rule set. */
    uint32_t failed;
    uint32_t fail_line;                /* 1-based; 0 when the whole file is at fault */
    int      fail_code;                /* wfs_rules_err_e                            */
    char     fail_file[WFS_RULE_FILE_LEN];   /* set by rules_load(), else empty      */
    wfs_rule_t r[WFS_RULES_MAX];
} wfs_rules_t;

typedef struct {
    uint32_t line;                     /* 1-based; 0 when the whole text is at fault */
    int      code;                     /* wfs_rules_err_e                            */
} wfs_rules_error_t;

/* Parses len bytes of text into *out (cleared first). A UTF-8 byte order mark at the very start
 * is skipped (editors on Windows add one). Returns 0, or -1 with *err (may be NULL) naming the
 * first bad line, or line 0 when the whole file is at fault (too big, or no rule in it). On -1
 * *out is a failed table (failed = 1, n = 0): a caller that keeps old rules on a bad reload
 * throws it away; one that uses it refuses every move. */
int rules_parse(const char *text, size_t len, wfs_rules_t *out, wfs_rules_error_t *err);

/* BOOT. For the process that reads the rules file (wfs-referee's main, lane L8): call this once
 * with the file's name and the bytes it read, and pass &table to every referee_judge() call.
 * Returns 0 and a usable table on success. On any parse error it returns -1 and the table is
 * "failed": n is 0, failed is 1, and referee_judge() refuses every move with a sentence that
 * names the file, the line and the reason (why_format_rules_failed). Log the same sentence at
 * boot. Never pass NULL as the rules: NULL means "no rules, on purpose" and is kept only for
 * tests. A later live reload keeps the old table on a parse error; this is for the first load.
 * file is cut to WFS_RULE_FILE_LEN - 1 characters; NULL is read as "". */
int rules_load(const char *file, const char *text, size_t len, wfs_rules_t *out);

/* Same fail-closed table, when the file could not be read at all (missing, I/O error). */
void rules_load_unreadable(const char *file, wfs_rules_t *out);

/* One short English phrase for an error code, for logs and the control file. */
const char *rules_error_text(int code);

/* The rule that was read from the given file line, or NULL. */
const wfs_rule_t *rules_find_line(const wfs_rules_t *t, uint32_t line);

/* ---- Matching --------------------------------------------------------------------------- */

typedef struct {
    uint32_t uid;
    uint32_t gid;
    uint32_t ngroups;
    uint32_t groups[WFS_IPC_MAX_GROUPS];
    /* Optional: does group gid carry the name? The rules file names groups, the message
     * carries numbers; the process that owns /etc/group answers. NULL: names never match. */
    int (*gid_is_named)(void *ctx, uint32_t gid, const char *name);
    void *ctx;
} wfs_rules_caller_t;

typedef struct {                       /* the object being moved, or the destination */
    const char *cls;                   /* "" for a place                              */
    const char *name;                  /* short name                                  */
    const char *path;                  /* destination: its own tree path (no /world/);
                                        * object: path of the place that holds it now  */
    double      confidence;            /* label confidence; 1.0 for a place           */
    int         fragile;
    int         container;
} wfs_rules_thing_t;

typedef struct {
    int      unloaded;                 /* the table is a failed load: refuse everything */
    uint32_t deny_line;                /* first matching deny or closed zone; 0 = none */
    int      deny_uncertain;           /* bit 0: it fired because the moved object's label is
                                        * uncertain; bit 1: the destination's. 0 = certain */
    uint32_t limit_line;               /* tightest matching limit; 0 = none            */
    double   limit_kg;
    uint32_t slow_line;                /* lowest matching slow; 0 = none               */
    double   speed_frac;               /* 1.0 when no slow rule matched                */
    int      slow_uncertain;           /* the slowest rule matched an uncertain label  */
    int      upright;                  /* a matching keep rule asks for upright        */
    uint32_t upright_line;             /* the first such rule; 0 = none                */
} wfs_rules_effect_t;

/* t may be NULL (no rules). obj or dst may be NULL: that thing has no path and no class, so every
 * class= test on it is unsure and every closed zone covers it (fails closed, SEC-47).
 * hand_present: a person's hand is in the work area now. */
void rules_match(const wfs_rules_t *t, const wfs_rules_caller_t *who,
                 const wfs_rules_thing_t *obj, const wfs_rules_thing_t *dst, int hand_present,
                 wfs_rules_effect_t *eff);

#endif /* WFS_RULES_H */
