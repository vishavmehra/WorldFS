/* qnx/referee/rules_form.h -- the forms the values of a site rule may take (pure).
 *
 * A value written in a form that no label, name or path can ever have would parse and then never
 * match: a typo that silently does nothing (SEC-04, SEC-63). rules.c refuses such a value at load,
 * with its line number, and rules_match.c uses the same label test on the class text it is given
 * (SEC-78), so the two cannot drift apart.
 *
 * The label and name grammars are the ones sanitize_label() and sanitize_name_ok() in
 * qnx/eyes/sanitize.c write and accept (docs/filesystem-spec.md FS-6). They are copied here
 * because a pure referee file does not include another process's folder; the guard against a drift
 * is tests/unit/test_rules_form.c, which links both and compares them on every short string.
 */
#ifndef WFS_RULES_FORM_H
#define WFS_RULES_FORM_H

#include "rules.h"

/* 1 if s is a class label: [a-z0-9]+(-[a-z0-9]+)*, 1 to WFS_LABEL_MAX characters. Reads at most
 * WFS_LABEL_MAX + 1 bytes of s. */
int rules_label_ok(const char *s);

/* 1 if s is an object name (FS-6): 1 to WFS_NAME_LEN - 1 characters, the first in [a-z0-9], the
 * rest in [a-z0-9.-]. "gear", "gear.2" and "oil-bottle.3" are names; "gear_2" and "-gear" are not.
 * Reads at most WFS_NAME_LEN bytes of s. */
int rules_name_ok(const char *s);

/* 1 if v is a well-formed value for a condition of the given wfs_rule_key_e: a label for
 * RULE_KEY_CLASS, a name for RULE_KEY_NAME, a path for RULE_KEY_ON (and for a zone, which uses
 * the same key): lower case, one optional leading '/' but not the /world prefix, no trailing '/',
 * no "//", no "." or ".." component. v is a NUL-terminated string. */
int rules_form_ok(int key, const char *v);

#endif /* WFS_RULES_FORM_H */
