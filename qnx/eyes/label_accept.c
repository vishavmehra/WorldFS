/* qnx/eyes/label_accept.c -- see label_accept.h. Pure. */
#include <string.h>

#include "label_accept.h"

int eyes_label_accept(const wfs_coproc_label_t *l, const char *shape_cls,
                      char word[WFS_LABEL_MAX + 1], char name[WFS_NAME_LEN]) {
    word[0] = '\0';
    name[0] = '\0';
    if (l == NULL || !coproc_label_usable(l)) return -1;
    /* strnlen: the parser NUL-terminates, but the label is not trusted to have been parsed. */
    size_t len = sanitize_label(l->label, strnlen(l->label, sizeof l->label), word,
                                WFS_LABEL_MAX + 1);
    if (len == 0) {
        word[0] = '\0';
        return -1;
    }
    if (sanitize_make_name(word, len, shape_cls, NULL, 0, name) != 0) {
        word[0] = '\0';
        name[0] = '\0';
        return -1;
    }
    return 0;
}
