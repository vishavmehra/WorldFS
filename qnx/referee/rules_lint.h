/* qnx/referee/rules_lint.h -- the rule checker behind `wfs lint rules` (P1-22, pure).
 *
 * features.md P1-22: "Catch contradictions before loading". The input is a table that
 * rules_parse() already accepted (a bad line is the parser's finding, with its line number, and
 * the tool prints that). The checker then asks, for each rule, the questions that rules_match()
 * would answer at run time, once and for all callers, objects and places:
 *
 *   - Can this rule ever be the one that decides?  (LINT_SHADOWED: an earlier deny or closed
 *     zone always fires first. rules_match() lets the FIRST deny or closed zone win.)
 *   - Is an `unless` a lie?  (LINT_EXEMPTION_VOID: another deny refuses the same moves to
 *     everyone, so nobody is exempt. This is the one contradiction; it is an error.)
 *   - Can it change anything?  (LINT_DEAD: every move it would apply to is refused anyway, by a
 *     deny with no exemption or an always-closed zone. LINT_REDUNDANT: another limit, slow or
 *     keep rule already gives the same or a stricter result.)
 *   - Does class= name a class that exists?  (LINT_UNKNOWN_CLASS, only when the caller passes
 *     the class list: an unknown class never matches a confident label, and fires on every
 *     uncertain one (SEC-01), which is rarely what the author meant.)
 *
 * It only reports what it can PROVE. Two conditions on different attributes (class=vial and
 * fragile=1) may or may not overlap: the checker cannot know, so it stays silent. A name= rule
 * is only compared with the identical name (name=gear.2 also matches "gear.2.7", name=gear does
 * not). `unless group=staff` and `unless group=1002` may name the same group; they are treated as
 * different. So a clean report is not a proof that the table is good; a finding is a fact.
 *
 * rules_match() does not read a deny's `move` or `place` word (the parser stores it in .op and the
 * matcher never looks at it), so the checker does not either: "deny move X" and "deny place X"
 * are the same rule today.
 *
 * Pure: no I/O, no allocation. At most 64 rules, so every pair is compared.
 */
#ifndef WFS_RULES_LINT_H
#define WFS_RULES_LINT_H

#include <stddef.h>
#include <stdint.h>

#include "rules.h"

/* CONFIG-REQUEST: move to config.h. Findings kept: a rule has at most one finding of the first
 * four kinds and at most one of LINT_UNKNOWN_CLASS, so 2 * WFS_RULES_MAX can never overflow. */
#define WFS_LINT_MAX 128

typedef enum {
    LINT_SHADOWED = 1,       /* an earlier deny or zone always fires first      */
    LINT_EXEMPTION_VOID,     /* an unless that another deny cancels (error)     */
    LINT_DEAD,               /* every move it applies to is refused anyway      */
    LINT_REDUNDANT,          /* another rule already does the same or more      */
    LINT_UNKNOWN_CLASS       /* class= is not in the class list                 */
} wfs_lint_kind_e;

typedef struct {
    uint32_t line;           /* the rule the finding is about (file line)       */
    uint32_t other;          /* the rule that causes it; 0 for LINT_UNKNOWN_CLASS */
    uint8_t  kind;           /* wfs_lint_kind_e                                 */
    uint8_t  error;          /* 1: a contradiction; 0: a warning                */
    uint8_t  _pad[2];
    char     cls[WFS_RULE_VAL_LEN];   /* LINT_UNKNOWN_CLASS: the class named    */
} wfs_lint_finding_t;

typedef struct {
    uint32_t n;                              /* findings, in rule order          */
    uint32_t dropped;                        /* findings that did not fit; 0     */
    wfs_lint_finding_t f[WFS_LINT_MAX];
} wfs_lint_t;

/* Checks the table. classes may be NULL (class names are then not checked) or nclasses entries.
 * Returns the number of findings (0 = nothing to report), or -1 for a NULL argument or a failed
 * table (rules_parse() failed: report that instead). *out is cleared first. */
int rules_lint(const wfs_rules_t *t, const char *const *classes, size_t nclasses,
               wfs_lint_t *out);

/* One finding as a sentence, no newline, for "<file>:<line>: warning: <sentence>". PLACEHOLDER:
 * content.md has no rows for the checker; these sentences are proposed. Returns the length that
 * would have been written (snprintf rule), or -1 for a NULL argument or an unknown kind. */
int rules_lint_text(const wfs_lint_finding_t *f, char *buf, size_t len);

/* The whole report for the tool, in the shape compilers use so editors can jump to the line:
 *   "<file>:<line>: warning: <sentence>.\n"   (or "error:" for a contradiction), one per finding,
 *   then one summary line "<file>: 3 findings, 1 error\n" or "<file>: no findings\n".
 * PLACEHOLDER wording, as above. Returns the length written (not counting the NUL); a report that
 * does not fit is cut at a whole line, with the summary line still last (a buffer smaller than
 * the summary line gets that line cut). -1 for a NULL argument or len 0. A file name over 64
 * characters keeps its last 61 behind "...". */
int rules_lint_report(const char *file, const wfs_lint_t *l, char *buf, size_t len);

#endif /* WFS_RULES_LINT_H */
