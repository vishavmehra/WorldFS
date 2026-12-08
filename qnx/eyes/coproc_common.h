/* qnx/eyes/coproc_common.h -- helpers shared by coproc_label.c and coproc_detect.c. Internal to
 * wfs-eyes: callers outside the coproc_*.c files use coproc_proto.h. Pure logic, no OS calls. */
#ifndef WFS_EYES_COPROC_COMMON_H
#define WFS_EYES_COPROC_COMMON_H

#include <stddef.h>
#include <stdint.h>

#include "coproc_proto.h"

#define COPROC_MAX_FIELDS  10   /* more than any reply has (a DET line has 9); more is "extra" */

typedef struct { const char *p; size_t n; } tok_t;

/* 1 if the token is exactly the word. */
int coproc_tok_is(const tok_t *t, const char *word);

/* The line without its one optional terminator, in *body_len. -1 if the line is empty, longer
 * than WFS_COPROC_REPLY_MAX, or has a byte outside printable ASCII (that rules out NUL, tab, a
 * stray CR). */
int coproc_line_body(const char *line, size_t len, size_t *body_len);

/* Fields separated by exactly one space. Returns the count, or -1 for an empty field (leading,
 * trailing or doubled space) or more than max fields. */
int coproc_split_fields(const char *s, size_t n, tok_t *t, int max);

/* Canonical decimal id: 1..9 digits, no sign, no leading zero. 0 on success, else -1. */
int coproc_parse_id(const tok_t *t, uint32_t *id);

/* A finite number from digits, '.', 'e', 'E', '+', '-' only. 0 on success, else -1. */
int coproc_parse_number(const tok_t *t, double *v);

/* "ERR <reason>": 1 and the start of the reason copied to dst (WFS_LABEL_MAX + 1 bytes) for an
 * ERR line; -1 for the keyword with no usable reason; 0 if the line is not an ERR line. */
int coproc_take_err(const char *line, size_t n, char *dst);

#endif
