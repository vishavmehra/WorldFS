/* qnx/tree/props.c -- property names and text (pure; see props.h). */
#include "props.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const prop_info_t table[] = {
    { ".pos",        PROP_POS,        PROP_ON_OBJECT, 0 },
    { ".size",       PROP_SIZE,       PROP_ON_OBJECT, 0 },
    { ".mass",       PROP_MASS,       PROP_ON_OBJECT, 1 },
    { ".class",      PROP_CLASS,      PROP_ON_OBJECT, 1 },
    { ".color",      PROP_COLOR,      PROP_ON_OBJECT, 0 },
    { ".conf",       PROP_CONF,       PROP_ON_OBJECT, 0 },
    { ".fragile",    PROP_FRAGILE,    PROP_ON_OBJECT, 1 },
    { ".state",      PROP_STATE,      PROP_ON_OBJECT, 0 },
    { ".seen",       PROP_SEEN,       PROP_ON_OBJECT, 0 },
    { ".pose",       PROP_POSE,       PROP_ON_OBJECT, 0 },
    { ".shape",      PROP_SHAPE,      PROP_ON_OBJECT, 0 },
    { ".confidence", PROP_CONFIDENCE, PROP_ON_OBJECT, 0 },
    { ".history",    PROP_HISTORY,    PROP_ON_OBJECT, 0 },
    { ".image.jpg",  PROP_IMAGE,      PROP_ON_OBJECT, 0 },
    { ".picklist",   PROP_PICKLIST,   PROP_ON_PLACE,  1 },
    { ".status",     PROP_STATUS,     PROP_ON_PLACE,  0 },
    { ".min",        PROP_MIN,        PROP_ON_PLACE,  1 },
};

const prop_info_t *props_find(const char *name, size_t len) {
    if (name == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (strlen(table[i].name) == len && memcmp(table[i].name, name, len) == 0) {
            return &table[i];
        }
    }
    return NULL;
}

const prop_info_t *props_info(prop_id_e id) {
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].id == id) {
            return &table[i];
        }
    }
    return NULL;
}

/* ---- colour names ----------------------------------------------------------------------- */

/* Reference colours. A lookup of the nearest one, not a measurement. */
static const struct { const char *name; uint8_t rgb[3]; } colours[] = {
    { "black",  {  20,  20,  20 } }, { "white",  { 240, 240, 240 } },
    { "grey",   { 128, 128, 128 } }, { "red",    { 200,  30,  30 } },
    { "green",  {  40, 160,  60 } }, { "blue",   {  40,  70, 200 } },
    { "yellow", { 230, 210,  40 } }, { "orange", { 240, 140,  30 } },
    { "purple", { 130,  50, 160 } }, { "pink",   { 240, 150, 180 } },
    { "brown",  { 110,  70,  40 } },
};

const char *props_color_name(const uint8_t rgb[3]) {
    long best = -1;
    const char *name = "grey";

    if (rgb == NULL) {
        return name;
    }
    for (size_t i = 0; i < sizeof colours / sizeof colours[0]; i++) {
        long d = 0;
        for (int k = 0; k < 3; k++) {
            long e = (long)rgb[k] - (long)colours[i].rgb[k];
            d += e * e;
        }
        if (best < 0 || d < best) {
            best = d;
            name = colours[i].name;
        }
    }
    return name;
}

const char *props_shape_word(uint32_t shape) {
    switch (shape) {
    case SHAPE_BOX:      return "box";
    case SHAPE_CYLINDER: return "cylinder";
    case SHAPE_SPHERE:   return "sphere";
    default:             return "other";
    }
}

/* glossary 3.1: a resting object is simply visible. */
const char *props_state_word(uint32_t state) {
    switch (state) {
    case ST_RESTING:  return "visible";
    case ST_HELD:     return "held";
    case ST_MOVING:   return "moving";
    case ST_OCCLUDED: return "occluded";
    case ST_LOST:     return "lost";
    default:          return "lost";
    }
}

/* ---- text ------------------------------------------------------------------------------- */

/* Round to millimetres; never print "-0.000". */
static double mm(double v) {
    double r = floor(v * 1000.0 + 0.5) / 1000.0;
    return r == 0.0 ? 0.0 : r;
}

/* Bounding dimensions: shm.h stores radii for a cylinder and a sphere. */
static void bounds(const wfs_object_t *o, double d[3]) {
    d[0] = o->size[0];
    d[1] = o->size[1];
    d[2] = o->size[2];
    if (o->shape == SHAPE_CYLINDER) {
        d[0] *= 2.0;
        d[1] *= 2.0;
    } else if (o->shape == SHAPE_SPHERE) {
        d[0] *= 2.0;
        d[1] *= 2.0;
        d[2] *= 2.0;
    }
}

/* Roll, pitch, yaw in whole degrees from a (w, x, y, z) quaternion. */
static void rpy_deg(const double q[4], int out[3]) {
    double w = q[0], x = q[1], y = q[2], z = q[3];
    double sp = 2.0 * (w * y - z * x);
    double rad[3];
    if (sp > 1.0) {
        sp = 1.0;
    } else if (sp < -1.0) {
        sp = -1.0;
    }
    rad[0] = atan2(2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y));
    rad[1] = asin(sp);
    rad[2] = atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z));
    for (int i = 0; i < 3; i++) {
        out[i] = (int)floor(rad[i] * 180.0 / 3.14159265358979323846 + 0.5);
    }
}

static int done(int len, size_t n) {
    return (len < 0 || (size_t)len >= n) ? -1 : len;
}

int props_format(prop_id_e id, const wfs_object_t *o, uint64_t now_ns, char *buf, size_t n) {
    double d[3];
    int len;

    if (o == NULL || buf == NULL || n == 0) {
        return -1;
    }
    switch (id) {
    case PROP_POS:
        len = snprintf(buf, n, "%.3f %.3f %.3f\n", mm(o->pose.p[0]), mm(o->pose.p[1]),
                       mm(o->pose.p[2]));
        break;
    case PROP_POSE: {
        int a[3];
        rpy_deg(o->pose.q, a);
        len = snprintf(buf, n, "x=%.3f y=%.3f z=%.3f roll=%d pitch=%d yaw=%d\n",
                       mm(o->pose.p[0]), mm(o->pose.p[1]), mm(o->pose.p[2]), a[0], a[1], a[2]);
        break;
    }
    case PROP_SIZE:
        bounds(o, d);
        len = snprintf(buf, n, "%.3f %.3f %.3f\n", mm(d[0]), mm(d[1]), mm(d[2]));
        break;
    case PROP_MASS:
        len = snprintf(buf, n, "%.3f kg (%s)\n", mm(o->mass_kg),
                       o->mass_src == MASS_MEASURED ? "measured" : "estimated");
        break;
    case PROP_CLASS:
    case PROP_SHAPE:
        len = snprintf(buf, n, "%s\n", props_shape_word(o->shape));
        break;
    case PROP_COLOR:
        len = snprintf(buf, n, "%s\n", props_color_name(o->color_rgb));
        break;
    case PROP_CONF:
    case PROP_CONFIDENCE: {
        double c = o->confidence;
        c = c < 0.0 ? 0.0 : (c > 1.0 ? 1.0 : c);
        len = snprintf(buf, n, "%.2f\n", c);
        break;
    }
    case PROP_FRAGILE:
        len = snprintf(buf, n, "%s\n", o->fragile ? "yes" : "no");
        break;
    case PROP_STATE:
        len = snprintf(buf, n, "%s\n", props_state_word(o->state));
        break;
    case PROP_SEEN: {
        double s = now_ns > o->t_seen_ns ? (double)(now_ns - o->t_seen_ns) / 1e9 : 0.0;
        len = snprintf(buf, n, "%.1f s\n", s);
        break;
    }
    default:
        return -1;
    }
    return done(len, n);
}
