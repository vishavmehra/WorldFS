/* qnx/referee/rules.h -- site rules: parser and matcher (pure, no I/O, no allocation).
 *
 * The rules file is text, one rule per line (design-doc 11.3, technical-doc 5.17). The docs
 * give examples only, so the grammar below is this module's reading of them. Blank lines and
 * everything after a '#' are ignored. Words are separated by spaces or tabs. Values contain
 * letters, digits and . _ - / : only.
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
 * limit, keep and slow accumulate (tightest limit, lowest speed). class=<c> matches only when
 * the label confidence is at least WFS_LABEL_CONF_MIN (config-thresholds 6).
 *
 * A parse error leaves nothing half-loaded for the caller: parse into a scratch table and
 * swap it in only on success, so the old rules stay active (technical-doc 5.17).
 */
#ifndef WFS_RULES_H
#define WFS_RULES_H

#include <stddef.h>
#include <stdint.h>

#include "ipc.h"

#define WFS_RULES_MAX       64
#define WFS_RULE_VAL_LEN    48
#define WFS_RULE_TEXT_LEN   96
#define WFS_RULE_LINE_MAX   255
#define WFS_RULE_TOKENS_MAX 12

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
    RULES_ERR_TOO_BIG      /* text longer than WFS_RULES_MAX_BYTES       */
} wfs_rules_err_e;

typedef struct {
    uint8_t key;                       /* wfs_rule_key_e              */
    uint8_t num;                       /* fragile / container: 0 or 1 */
    char    val[WFS_RULE_VAL_LEN];     /* class, name or path         */
} wfs_rule_cond_t;

typedef struct {
    uint8_t  verb;                     /* wfs_rule_verb_e             */
    uint8_t  op;                       /* wfs_rule_op_e (deny)        */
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
    uint32_t   n;
    wfs_rule_t r[WFS_RULES_MAX];
} wfs_rules_t;

typedef struct {
    uint32_t line;                     /* 1-based; 0 when the whole text is at fault */
    int      code;                     /* wfs_rules_err_e                            */
} wfs_rules_error_t;

/* Parses len bytes of text into *out (cleared first). Returns 0, or -1 with *err (may be
 * NULL) naming the first bad line. On -1 the contents of *out must not be used. */
int rules_parse(const char *text, size_t len, wfs_rules_t *out, wfs_rules_error_t *err);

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
    uint32_t deny_line;                /* first matching deny or closed zone; 0 = none */
    uint32_t limit_line;               /* tightest matching limit; 0 = none            */
    double   limit_kg;
    uint32_t slow_line;                /* lowest matching slow; 0 = none               */
    double   speed_frac;               /* 1.0 when no slow rule matched                */
    int      upright;                  /* a matching keep rule asks for upright        */
} wfs_rules_effect_t;

/* t may be NULL (no rules). hand_present: a person's hand is in the work area now. */
void rules_match(const wfs_rules_t *t, const wfs_rules_caller_t *who,
                 const wfs_rules_thing_t *obj, const wfs_rules_thing_t *dst, int hand_present,
                 wfs_rules_effect_t *eff);

#endif /* WFS_RULES_H */
