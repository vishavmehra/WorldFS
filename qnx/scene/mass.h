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

#include "config.h"
#include "shm.h"

/* The class table size WFS_CLASS_TABLE_MAX and the row for an unknown class
 * (WFS_MASS_UNKNOWN_*, used when the table has no row named "unknown" of its own) are in
 * config.h section 6.
 *
 * The range a table row may have. Outside it the row is a typo or an attack, not a material:
 * a density of 1e-320 gave a prior mass of 0 kg, so the payload check could never fail, and 1e308
 * gave one no arm could lift. 30000 kg/m3 is above osmium (22600), so no real part is refused;
 * 1 kg/m3 is below the lightest foam; a fill of 0.01 is a very thin shell. */
/* CONFIG-REQUEST: move to config.h (lane L1 owns it), with the SEC-69 rationale above. */
#ifndef WFS_MASS_DENSITY_MIN_KG_M3
#define WFS_MASS_DENSITY_MIN_KG_M3  1.0
#endif
#ifndef WFS_MASS_DENSITY_MAX_KG_M3
#define WFS_MASS_DENSITY_MAX_KG_M3  30000.0
#endif
#ifndef WFS_MASS_FILL_MIN
#define WFS_MASS_FILL_MIN           0.01
#endif
#ifndef WFS_MASS_FILL_MAX
#define WFS_MASS_FILL_MAX           1.0
#endif

typedef struct {
    char    name[WFS_CLASS_LEN];   /* class name as written in the table */
    double  density_kg_m3;
    double  fill_factor;           /* fraction of the fitted volume that is solid */
    uint8_t fragile, container, graspable, stack_on;
} wfs_class_row_t;

typedef struct {
    wfs_class_row_t rows[WFS_CLASS_TABLE_MAX];
    uint32_t        n_rows;
    uint32_t        n_bad;         /* data lines refused: malformed, duplicate or table full */
    uint32_t        first_bad_line; /* 1-based line of the first fault (header included); 0 if the
                                       fault is not on one line, or there is none */
} wfs_class_table_t;

/* Parses CSV text (len bytes, need not be NUL-terminated) into t, replacing its contents. The
 * first line is the header; columns are found by name, spelt exactly: class, density_kg_m3,
 * fill_factor and fragile are required; container, graspable and stack_on are optional (default
 * 0, 1, 0); other columns, such as notes, are ignored. A column named twice is refused. The
 * header has at most 16 columns: a wider one is refused, because columns past the 16th are not
 * read. Blank lines and lines starting with '#' are skipped, and so is nothing else: a data
 * line that is not usable is a fault, not something to skip. A leading UTF-8 byte order mark is
 * skipped.
 *
 * A number is a plain decimal, [0-9]+(.[0-9]+)?, after trimming spaces, tabs and a CR: no sign,
 * exponent, hex, inf, nan or underscore. A flag is exactly the text 0 or 1. Python's reader in
 * host/coproc/hosted.py takes the same two grammars; tests/vectors/class_table pins both.
 *
 * Returns the number of rows loaded (at least 1, and one of them is "unknown"), or -1 if
 *   - the header lacks a required column, names one twice, or has more than 16, or
 *   - any data line is bad: malformed, a number or flag outside the grammar above, a density
 *     outside WFS_MASS_DENSITY_MIN_KG_M3 to _MAX_KG_M3 or a fill outside WFS_MASS_FILL_MIN to
 *     _MAX, a class name that is not [a-z0-9]+(-[a-z0-9]+)* of at most WFS_LABEL_MAX characters
 *     (the shape sanitize_label gives), a duplicate, or past WFS_CLASS_TABLE_MAX rows, or
 *   - there is no data row at all, or no row named "unknown".
 * After -1 the table holds no rows (n_rows 0): a lookup then gives the built-in unknown row, never
 * a half-loaded table in which one class silently falls back to it. n_bad counts the bad data
 * lines and first_bad_line says where the first one is, so the caller can print "line N" and
 * refuse to start. The caller MUST treat -1 as fatal (fail closed). */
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
