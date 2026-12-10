/* qnx/find/find.h -- ".find/<description>": list the objects that fit a meaning (feature P1-9).
 *
 *   ls ".find/something to drink from"
 *
 * Pure logic, no OS calls. The caller reads the two data files (data/class_properties.csv through
 * mass_parse_table, data/meanings.csv through find_parse_table) and passes one scene snapshot; this
 * module never touches the file system and keeps nothing between calls (FS-88: a view is computed
 * from one snapshot every time).
 *
 * How a query is read. It is cut into words, lower-cased, reduced to a stem, and the filler words
 * of the table ("something", "to", "a", ...) are dropped. What is left is the content words.
 * A row of data/meanings.csv names an affordance ("drink-from") by the phrases that ask for it and
 * says which classes fit it and by how much. A row matches when every content word of one of its
 * phrases is in the query. An object scores the strongest of:
 *   - the weight the row gives its class (a listed class),
 *   - the row's property weight, if the object's class row has every property the row needs
 *     (container, fragile, graspable, stackable), its shape is the one asked for (box, cylinder,
 *     sphere) and its mass is on the side asked for (heavy, light),
 *   - 1.0 if the query names the class itself ("gear", "ball bearing").
 * Several matching rows combine as a noisy OR, so two weak reasons beat one. An object listed must
 * score at least WFS_FIND_MIN_SCORE_MILLI.
 *
 * Models advise, geometry decides. A model may add rows (find_parse_table with append = 1; the
 * host coprocessor writes them in the same grammar). A row can only change how objects are
 * ranked and whether they are listed: it cannot make an object appear that is not in the scene
 * and it cannot make anything movable that the referee refuses. Objects the tree has dropped
 * (ST_LOST) are never listed. The class "unknown" has no known properties: it matches by listed
 * class or by name only, never by what the default row says about it.
 */
#ifndef WFS_FIND_H
#define WFS_FIND_H

#include <stddef.h>
#include <stdint.h>

#include "../scene/mass.h"   /* wfs_class_table_t (a type only: nothing in mass.c is called) */
#include "shm.h"

/* CONFIG-REQUEST: move to config.h (new section, "find"). Every limit of this module. */
#define WFS_FIND_QUERY_MAX        64    /* longest query, characters (a directory name below .find) */
#define WFS_FIND_WORD_MAX         16    /* longest word kept, with its NUL                         */
#define WFS_FIND_WORDS_MAX         8    /* content words kept from one query                       */
#define WFS_FIND_ROWS_MAX         64    /* rows in the table                                       */
#define WFS_FIND_NAME_MAX         24    /* affordance name, with its NUL                           */
#define WFS_FIND_PHRASES_MAX      12    /* phrases in a row                                        */
#define WFS_FIND_PHRASE_WORDS_MAX  3    /* words in a phrase                                       */
#define WFS_FIND_CLASSES_MAX      12    /* listed classes in a row                                 */
#define WFS_FIND_NEEDS_MAX         4    /* properties a row can require                            */
#define WFS_FIND_STOP_MAX         64    /* filler words                                            */
#define WFS_FIND_MIN_SCORE_MILLI 300    /* an object below this is not listed (0..1000)            */
#define WFS_FIND_PROP_DEFAULT_MILLI 500 /* the property weight of a row that gives none            */
#define WFS_FIND_HEAVY_KG       1.0     /* "heavy": at least this mass                             */
#define WFS_FIND_LIGHT_KG       0.05    /* "light": at most this mass                              */
#define WFS_FIND_HITS_MAX      WFS_MAX_OBJECTS

/* The name of the row that holds the filler words. Its phrases are the words. */
#define WFS_FIND_STOP_ROW "stop-words"

/* Properties a row can need (all of them, together). */
typedef enum {
    FIND_NEED_CONTAINER, FIND_NEED_FRAGILE, FIND_NEED_GRASPABLE, FIND_NEED_STACKABLE,
    FIND_NEED_BOX, FIND_NEED_CYLINDER, FIND_NEED_SPHERE, FIND_NEED_HEAVY, FIND_NEED_LIGHT,
    FIND_NEED_COUNT
} find_need_e;

typedef struct {
    char    w[WFS_FIND_PHRASE_WORDS_MAX][WFS_FIND_WORD_MAX];   /* stems */
    uint8_t n;
} wfs_find_phrase_t;

typedef struct {
    char name[WFS_CLASS_LEN];
    int  weight_milli;                       /* 0..1000 */
} wfs_find_class_t;

typedef struct {
    char              name[WFS_FIND_NAME_MAX];
    wfs_find_phrase_t phrase[WFS_FIND_PHRASES_MAX];
    wfs_find_class_t  cls[WFS_FIND_CLASSES_MAX];
    uint8_t           need[WFS_FIND_NEEDS_MAX];     /* find_need_e values; need[0..n_need-1]  */
    uint8_t           need_not[WFS_FIND_NEEDS_MAX]; /* 1: the property must be absent         */
    uint8_t           n_phrase, n_cls, n_need;
    int               prop_milli;                   /* weight for an object that has the needs */
} wfs_find_row_t;

typedef struct {
    wfs_find_row_t rows[WFS_FIND_ROWS_MAX];
    char           stop[WFS_FIND_STOP_MAX][WFS_FIND_WORD_MAX];
    uint32_t       n_rows;       /* rows loaded, the filler-words row not counted        */
    uint32_t       n_stop;
    uint32_t       n_bad;        /* data lines refused                                   */
    uint32_t       first_bad_line;   /* 1-based, header included; 0 if there is none     */
} wfs_find_table_t;

/* Lower-cases w and cuts it to its stem, in place: "drinking" -> "drink", "glasses" -> "glass",
 * "cups" -> "cup", "ss" and short words are kept. The same call reads the table and the query, so
 * the two always meet. Returns the new length. */
size_t find_stem(char *w);

/* Parses CSV text (len bytes) into t. The header names the columns, spelt exactly:
 *   affordance (required)  the row name, [a-z0-9]+(-[a-z0-9]+)*, at most WFS_FIND_NAME_MAX-1
 *   phrases    (required)  "|"-separated phrases, each of up to WFS_FIND_PHRASE_WORDS_MAX words
 *   classes    (optional)  "|"-separated class names, each with ":weight" (0 to 1, at most three
 *                          decimals; no weight means 1)
 *   needs      (optional)  "|"-separated: container fragile graspable stackable box cylinder
 *                          sphere heavy light, each optionally with a leading "!" for "must not"
 *   prop_weight(optional)  the weight of an object that has all the needs; default 0.5
 * Blank lines, lines that start with '#' and a leading UTF-8 byte order mark are skipped. The row
 * named "stop-words" holds the filler words in its phrases (single words only).
 *
 * append = 0 replaces the table; append = 1 adds the rows of text to the rows already there (for
 * rows a model suggests: the header is repeated in them). A name already in the table is a fault.
 *
 * Returns the number of rows added (a table of only filler words is 0 and fine), or -1 if the
 * header lacks a required column or names one twice, or any data line is bad (malformed, a
 * number outside the grammar, an unknown need, a word or name too long, a row name twice, a
 * phrase made only of filler words, or a limit exceeded). After -1 the table is as it was before
 * the call when append = 1, and empty when append = 0: a half-read table would answer some
 * queries and silently fail the rest. n_bad and first_bad_line say where the first fault is. */
int find_parse_table(wfs_find_table_t *t, const char *text, size_t len, int append);

typedef struct {
    char word[WFS_FIND_WORDS_MAX][WFS_FIND_WORD_MAX];   /* content words, stems, in order */
    int  n;
} wfs_find_query_t;

/* 1 if name can be a query: 1 to WFS_FIND_QUERY_MAX-1 characters, each a letter, a digit, a
 * space, a hyphen or an apostrophe, and neither the first nor the last a space. The glue applies
 * this before it makes a directory of the name; a name that fails is ENOENT. */
int find_query_valid(const char *name);

/* Cuts name into content words (filler dropped, duplicates kept once). Returns the number of
 * words, 0 if the query has none ("something"), or -1 if name is not valid. Words past
 * WFS_FIND_WORDS_MAX are ignored. t may be NULL: then no word is filler. */
int find_query_parse(const wfs_find_table_t *t, const char *name, wfs_find_query_t *q);

typedef struct {
    int idx;           /* index into sc->objects                                       */
    int score_milli;   /* 300..1000                                                    */
    int row;           /* the row that gave the best score, or -1 if the name did      */
} wfs_find_hit_t;

/* The objects of sc that fit q, best first (score, then name, then id). ct is the class table
 * (data/class_properties.csv); NULL means no class has properties. Returns the number written
 * (at most max), 0 if none fit, or -1 on a bad argument. An empty query (n = 0) fits nothing. */
int find_match(const wfs_find_table_t *t, const wfs_class_table_t *ct, const wfs_find_query_t *q,
               const wfs_scene_t *sc, wfs_find_hit_t *out, int max);

/* The one-call form the tree glue uses: find_query_parse then find_match. Returns -1 for an
 * invalid query (ENOENT) as well as for a bad argument. */
int find_objects(const wfs_find_table_t *t, const wfs_class_table_t *ct, const char *query,
                 const wfs_scene_t *sc, wfs_find_hit_t *out, int max);

#endif /* WFS_FIND_H */
