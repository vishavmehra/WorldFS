/* qnx/tree/props_set.h -- what a write to .class, .mass or .fragile means (pure).
 *
 * C7, correcting the model: `echo mug > /world/<place>/<obj>/.class`. filesystem-spec 5.2 and
 * D-105 give the rules; this file only reads the text. Who may write is props_check_write
 * (props.h); applying the value is wfs-scene's job (WFS_MSG_PROPSET_REQ in ipc.h), because the
 * scene owns the class, the mass and the fragile flag of an object.
 *
 * Accepted texts (one trailing newline, and spaces around, are ignored):
 *   .class     any text; it goes through sanitize_label, so "Coffee Mug" is "coffee-mug". A text
 *              with nothing usable in it is EINVAL.
 *   .fragile   yes | no | true | false | 1 | 0, in any case.
 *   .mass      <kg> [kg] [(estimated) | (measured)]   e.g. "0.31", "0.310 kg (measured)". The
 *              number has digits and at most one dot: no sign, no exponent, no "inf" or "nan".
 *              Above 0 and at most WFS_PROPS_MASS_MAX_KG. Without a word in brackets the value is
 *              "measured" when the writer is an operator and an estimate otherwise; "(measured)"
 *              from anyone else is EACCES (spec 5.2: a write sets measured only for operator).
 */
#ifndef WFS_PROPS_SET_H
#define WFS_PROPS_SET_H

#include <stddef.h>
#include <stdint.h>

#include "ipc.h"
#include "props.h"

/* CONFIG-REQUEST: move to config.h. The heaviest object a person may state. The arm lifts
 * WFS_ARM_PAYLOAD_KG and the referee refuses what is heavier, so a larger honest value is allowed
 * (a 60 kg crate is refused for its weight); this only stops 1e9. */
#ifndef WFS_PROPS_MASS_MAX_KG
#define WFS_PROPS_MASS_MAX_KG 1000.0
#endif

#define PROPS_WHY_MEASURED_OPERATOR_ONLY \
    "Only the operator may record a measured mass; write the number alone to give an estimate.\n"

typedef struct {
    uint32_t which;               /* WFS_PROPSET_* */
    uint32_t flags;               /* WFS_PROPSET_F_* */
    uint32_t fragile;             /* 1 yes, 0 no */
    double   mass_kg;
    char     cls[WFS_CLASS_LEN];  /* sanitised */
} props_set_t;

/* Reads the text written to property id (PROP_CLASS, PROP_MASS or PROP_FRAGILE). is_operator says
 * whether the writer is root or in the operator group (perm_is_operator). Returns 0 and fills
 * *out, or EINVAL (the text is not usable, a NUL inside it, or id is not one of the three), or
 * EACCES (a measured mass from a writer who is not an operator). *out is zeroed first. */
int props_set_parse(prop_id_e id, const char *text, size_t len, int is_operator,
                    props_set_t *out);

/* The text the audit line shows as the new value: "mug", "yes", "0.310 kg (measured)". */
void props_set_describe(const props_set_t *s, char *buf, size_t n);

#endif /* WFS_PROPS_SET_H */
