/* qnx/eyes/label_accept.h -- the one door from a coprocessor LABEL reply to a name (pure).
 *
 * A label is text from a model and is never a trusted name (docs/constraints.md I-11). Before it
 * is used anywhere (the label cache, the cluster block, a path wfs-scene builds), it goes through
 * coproc_label_usable (the reply names the object, with enough confidence) and sanitize_label
 * (lower case a-z 0-9 and single hyphens). If either says no, the reply is refused: the object
 * stays unnamed and the cache entry is FAILED, to be asked again later.
 *
 * No OS call, no allocation: tests/unit/test_eyes_label_accept.c runs it on the host. */
#ifndef WFS_EYES_LABEL_ACCEPT_H
#define WFS_EYES_LABEL_ACCEPT_H

#include "coproc_proto.h"
#include "sanitize.h"

/* 0 and fills word (the sanitised class word, 1..WFS_LABEL_MAX characters) and name (a valid,
 * non-reserved name made from it, sanitize_make_name; wfs-scene makes it unique against the
 * names it holds). -1 and both set to "" when l is NULL, the reply is not usable, or nothing of
 * the label is left after sanitising. shape_cls is the fallback class for name (may be NULL). */
int eyes_label_accept(const wfs_coproc_label_t *l, const char *shape_cls,
                      char word[WFS_LABEL_MAX + 1], char name[WFS_NAME_LEN]);

#endif /* WFS_EYES_LABEL_ACCEPT_H */
