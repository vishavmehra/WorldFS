/* qnx/find/find_match.c -- which objects fit a query. See find.h. */
#include "find.h"

#include <string.h>

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int same_text(const char *a, const char *b) {
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        if (lower(*a) != lower(*b)) {
            return 0;
        }
    }
    return *a == *b;
}

static int is_filler(const wfs_find_table_t *t, const char *stem) {
    for (uint32_t i = 0; i < t->n_stop; i++) {
        if (strcmp(t->stop[i], stem) == 0) {
            return 1;
        }
    }
    return 0;
}

static int word_index(const wfs_find_query_t *q, const char *stem) {
    for (int i = 0; i < q->n; i++) {
        if (strcmp(q->word[i], stem) == 0) {
            return i;
        }
    }
    return -1;
}

/* The query words a phrase uses, as a bit mask, or 0 if the phrase is not asked for: some content
 * word of it is not in the query. A word that is filler in the table is not a content word: the
 * phrase "drink from" is the one word "drink" once "from" is filler. *content is how many content
 * words the phrase has. The table reader refuses a phrase with none. */
static unsigned phrase_mask(const wfs_find_table_t *t, const wfs_find_phrase_t *ph,
                            const wfs_find_query_t *q, int *content) {
    unsigned m = 0;
    *content = 0;
    for (int w = 0; w < ph->n; w++) {
        if (is_filler(t, ph->w[w])) {
            continue;
        }
        int i = word_index(q, ph->w[w]);
        if (i < 0) {
            return 0;
        }
        m |= 1u << i;
        (*content)++;
    }
    return m;
}

/* The rows the query asks for. A longer phrase takes its words first; a shorter phrase fires only
 * if it has a word that nobody longer took. `taken` starts with the words a class name took. */
static int ask_rows(const wfs_find_table_t *t, const wfs_find_query_t *q, unsigned taken,
                    uint16_t *asked) {
    uint8_t seen[WFS_FIND_ROWS_MAX] = { 0 };
    int n = 0;
    for (int level = WFS_FIND_PHRASE_WORDS_MAX; level >= 1; level--) {
        unsigned level_words = 0;
        for (uint32_t r = 0; r < t->n_rows && r < WFS_FIND_ROWS_MAX; r++) {
            for (int p = 0; p < t->rows[r].n_phrase; p++) {
                int content;
                unsigned m = phrase_mask(t, &t->rows[r].phrase[p], q, &content);
                if (m == 0 || content != level) {
                    continue;
                }
                level_words |= m;
                if ((m & ~taken) != 0 && !seen[r]) {
                    seen[r] = 1;
                    asked[n++] = (uint16_t)r;
                }
            }
        }
        taken |= level_words;
    }
    return n;
}

/* The class row of cls in the class table, or NULL. The class "unknown" has no known properties:
 * the default row says what is safe to assume, not what the thing is. */
static const wfs_class_row_t *class_row(const wfs_class_table_t *ct, const char *cls) {
    if (ct == NULL || same_text(cls, "unknown")) {
        return NULL;
    }
    for (uint32_t i = 0; i < ct->n_rows && i < WFS_CLASS_TABLE_MAX; i++) {
        if (same_text(ct->rows[i].name, cls)) {
            return &ct->rows[i];
        }
    }
    return NULL;
}

/* 1 if the object has property `need`. A property that lives in the class table is not known for
 * a class without a row, so neither it nor its opposite holds there. */
static int has_need(int need, const wfs_object_t *o, const wfs_class_row_t *cr, int *known) {
    *known = 1;
    switch (need) {
    case FIND_NEED_BOX:      return o->shape == SHAPE_BOX;
    case FIND_NEED_CYLINDER: return o->shape == SHAPE_CYLINDER;
    case FIND_NEED_SPHERE:   return o->shape == SHAPE_SPHERE;
    case FIND_NEED_HEAVY:    return o->mass_kg >= WFS_FIND_HEAVY_KG;
    case FIND_NEED_LIGHT:    return o->mass_kg > 0.0 && o->mass_kg <= WFS_FIND_LIGHT_KG;
    default: break;
    }
    if (cr == NULL) {
        *known = 0;
        return 0;
    }
    switch (need) {
    case FIND_NEED_CONTAINER: return cr->container != 0;
    case FIND_NEED_FRAGILE:   return cr->fragile != 0;
    case FIND_NEED_GRASPABLE: return cr->graspable != 0;
    default:                  return cr->stack_on != 0;   /* FIND_NEED_STACKABLE */
    }
}

static int needs_met(const wfs_find_row_t *r, const wfs_object_t *o, const wfs_class_row_t *cr) {
    for (int i = 0; i < r->n_need; i++) {
        int known;
        int has = has_need(r->need[i], o, cr, &known);
        if (!known || has == (int)r->need_not[i]) {
            return 0;
        }
    }
    return r->n_need > 0;
}

/* What row r says about object o, in thousandths: the weight of its listed class, else the
 * property weight if the object has what the row needs, else 0. */
static int row_score(const wfs_find_row_t *r, const wfs_object_t *o, const wfs_class_row_t *cr) {
    for (int i = 0; i < r->n_cls; i++) {
        if (same_text(r->cls[i].name, o->cls)) {
            return r->cls[i].weight_milli;
        }
    }
    return needs_met(r, o, cr) ? r->prop_milli : 0;
}

/* The query words the class name uses, as a bit mask, if every word of the name ("ball-bearing")
 * is in the query; else 0. */
static unsigned name_mask(const char *cls, const wfs_find_query_t *q) {
    char word[WFS_FIND_WORD_MAX];
    size_t k = 0;
    unsigned mask = 0;
    for (const char *p = cls;; p++) {
        if (*p == '-' || *p == '\0') {
            int i;
            if (k == 0 || k >= sizeof word) {
                return 0;
            }
            word[k] = '\0';
            find_stem(word);
            i = word_index(q, word);
            if (i < 0) {
                return 0;
            }
            mask |= 1u << i;
            k = 0;
            if (*p == '\0') {
                break;
            }
        } else {
            if (k + 1 >= sizeof word) {
                return 0;
            }
            word[k++] = *p;
        }
    }
    return mask;
}

/* a OR b as independent reasons, in thousandths. */
static int either(int a, int b) {
    return a + b - a * b / 1000;
}

static int object_score(const wfs_find_table_t *t, const uint16_t *asked, int n_asked,
                        const wfs_class_table_t *ct, const wfs_find_query_t *q,
                        const wfs_object_t *o, int *best_row) {
    const wfs_class_row_t *cr = class_row(ct, o->cls);
    int named = name_mask(o->cls, q) != 0 ? 1000 : 0;
    int score = named, best = 0;
    *best_row = -1;
    for (int k = 0; k < n_asked; k++) {
        int s = row_score(&t->rows[asked[k]], o, cr);
        if (s <= 0) {
            continue;
        }
        score = either(score, s);
        if (s > best && s > named) {
            best = s;
            *best_row = asked[k];
        }
    }
    return score;
}

static int hit_before(const wfs_find_hit_t *a, const wfs_find_hit_t *b, const wfs_scene_t *sc) {
    if (a->score_milli != b->score_milli) {
        return a->score_milli > b->score_milli;
    }
    int c = strcmp(sc->objects[a->idx].name, sc->objects[b->idx].name);
    if (c != 0) {
        return c < 0;
    }
    return sc->objects[a->idx].id < sc->objects[b->idx].id;
}

static int live(const wfs_object_t *o) {
    return o->state != ST_LOST && o->name[0] != '\0';
}

int find_match(const wfs_find_table_t *t, const wfs_class_table_t *ct, const wfs_find_query_t *q,
               const wfs_scene_t *sc, wfs_find_hit_t *out, int max) {
    if (t == NULL || q == NULL || sc == NULL || out == NULL || max < 0 || q->n < 0 ||
        q->n > WFS_FIND_WORDS_MAX) {
        return -1;
    }
    uint32_t count = sc->n_objects < WFS_MAX_OBJECTS ? sc->n_objects : WFS_MAX_OBJECTS;
    uint16_t asked[WFS_FIND_ROWS_MAX];
    unsigned taken = 0;
    for (uint32_t i = 0; q->n > 0 && i < count; i++) {
        taken |= live(&sc->objects[i]) ? name_mask(sc->objects[i].cls, q) : 0;
    }
    int n_asked = q->n > 0 ? ask_rows(t, q, taken, asked) : 0;
    wfs_find_hit_t hits[WFS_FIND_HITS_MAX];
    int n = 0;
    for (uint32_t i = 0; q->n > 0 && i < count; i++) {
        const wfs_object_t *o = &sc->objects[i];
        int row;
        int score = live(o) ? object_score(t, asked, n_asked, ct, q, o, &row) : 0;
        if (score < WFS_FIND_MIN_SCORE_MILLI) {
            continue;
        }
        wfs_find_hit_t h = { (int)i, score > 1000 ? 1000 : score, row };
        int j = n++;
        for (; j > 0 && hit_before(&h, &hits[j - 1], sc); j--) {
            hits[j] = hits[j - 1];
        }
        hits[j] = h;
    }
    n = n < max ? n : max;
    memcpy(out, hits, (size_t)n * sizeof hits[0]);
    return n;
}

int find_objects(const wfs_find_table_t *t, const wfs_class_table_t *ct, const char *query,
                 const wfs_scene_t *sc, wfs_find_hit_t *out, int max) {
    wfs_find_query_t q;
    if (t == NULL || find_query_parse(t, query, &q) < 0) {
        return -1;
    }
    return find_match(t, ct, &q, sc, out, max);
}
