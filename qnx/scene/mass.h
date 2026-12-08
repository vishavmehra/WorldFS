/* qnx/scene/mass.h -- class property table and the mass prior (pure logic, no OS calls).
 *
 * technical-doc 5.7:  mass = volume(shape, size) * density(class) * fill_factor(class).
 * The table is data/class_properties.csv (docs/datasets.md 7.1), parsed from a text buffer into
 * a fixed array: the caller reads the file, this module never touches the file system.
 * A mass from this module always carries mass_src = MASS_PRIOR; a better value from a model
 * (MASS_VLM) or from the arm (MASS_MEASURED) replaces it elsewhere.
 */
#ifndef WFS_MASS_H
#define WFS_MASS_H

#include <stddef.h>
#include <stdint.h>

#include "shm.h"

/* About 60 rows are planned (datasets.md 7.1); the array is sized with room to spare. */
#define WFS_CLASS_TABLE_MAX         128     /* CONFIG-REQUEST: move to config.h */

/* The conservative row for an unknown class, the "unknown" line of datasets.md 7.1. It is used
 * when the table has no row named "unknown" of its own. */
#define WFS_MASS_UNKNOWN_DENSITY    1000.0  /* kg/m^3. CONFIG-REQUEST: move to config.h */
#define WFS_MASS_UNKNOWN_FILL       0.50    /* CONFIG-REQUEST: move to config.h */
#define WFS_MASS_UNKNOWN_FRAGILE    1       /* CONFIG-REQUEST: move to config.h */

typedef struct {
    char    name[WFS_CLASS_LEN];   /* class name as written in the table */
    double  density_kg_m3;
    double  fill_factor;           /* fraction of the fitted volume that is solid, 0 < f <= 1 */
    uint8_t fragile, container, graspable, stack_on;
} wfs_class_row_t;

typedef struct {
    wfs_class_row_t rows[WFS_CLASS_TABLE_MAX];
    uint32_t        n_rows;
    uint32_t        n_bad;         /* data lines skipped: malformed, duplicate or table full */
} wfs_class_table_t;

/* Parses CSV text (len bytes, need not be NUL-terminated) into t, replacing its contents. The
 * first line is the header; columns are found by name: class, density_kg_m3 and fill_factor are
 * required; fragile, container, graspable and stack_on are optional (default 0, 0, 1, 0); other
 * columns, such as notes, are ignored. Blank lines and lines starting with '#' are skipped.
 * A bad data line is skipped and counted in n_bad. Returns the number of rows loaded, or -1 if
 * the header lacks a required column. */
int mass_parse_table(wfs_class_table_t *t, const char *text, size_t len);

/* Finds the row for class `cls` (ASCII case-insensitive), else the table's "unknown" row, else
 * the built-in default. Writes it to *out. Returns 1 if `cls` itself was found, 0 otherwise.
 * t may be NULL (built-in default only). */
int mass_lookup_class(const wfs_class_table_t *t, const char *cls, wfs_class_row_t *out);

/* Volume of a shape: box w*d*h, cylinder pi r^2 h (r = size[0], h = size[2]), sphere 4/3 pi r^3
 * (r = size[0]). Negative or non-finite sizes give 0. */
double mass_volume_m3(uint32_t shape, const double size[3]);

/* Prior mass in kilograms: volume * density * fill_factor. */
double mass_prior_kg(const wfs_class_row_t *row, uint32_t shape, const double size[3]);

#endif /* WFS_MASS_H */
