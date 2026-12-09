/* qnx/scene/scene_model.h -- assembles one wfs_scene_t snapshot (pure logic, no OS calls).
 *
 * Inputs: the tracker's tracks, the places, the name table's entries and the class table. Output:
 * a complete scene block in caller memory, ready for wfs_seqlock_write_scene() (seqlock.h).
 * The scene is what every file under /world reflects.
 *
 * What goes in: confirmed tracks that are not LOST, sorted by id so the array is stable from
 * frame to frame. Tentative tracks are not objects yet; lost ones are removed from the tree.
 * parent_id comes from relations.c. locked_by_pid is always 0 here: reservations are not part of
 * perception and are applied by whoever owns them.
 *
 * An object whose track has height_unknown carries it into the scene (shm.h says what that
 * means). Its size[2] is the bound WFS_OBJ_MAX_M, so the table prior mass, volume times density,
 * is a ceiling for it: still MASS_PRIOR, and tracker_set_mass() replaces it as for any object.
 */
#ifndef WFS_SCENE_MODEL_H
#define WFS_SCENE_MODEL_H

#include <stdint.h>

#include "shm.h"
#include "mass.h"
#include "tracker.h"

/* One identity from the name table (technical-doc 3.5). Lane L6 owns the table itself; this is
 * only the slice the scene needs. */
typedef struct {
    uint32_t id;                    /* the tracker's permanent object id */
    char     name[WFS_NAME_LEN];
    uint32_t uid, gid, mode;
} wfs_scene_name_t;

typedef struct {
    uint64_t t_frame_ns;            /* time of the camera frame this scene reflects */
    uint32_t default_uid, default_gid, default_mode;   /* for an object with no name entry */
} wfs_scene_params_t;

/* Builds the snapshot into *out (fully overwritten, seq = 0, version = WFS_SCENE_VERSION).
 *   places    copied as they are, at most WFS_MAX_PLACES.
 *   names     may be NULL. An object without an entry (or with an empty name) is named
 *             unknown.N (FS-11), N being its id; if that name is taken by a table entry or by an
 *             earlier placeholder, N counts up until it is free. It gets the default uid, gid
 *             and mode. A name or class is copied up to its NUL and the rest of the field is
 *             zero, never the bytes after the NUL.
 *   classes   may be NULL: every class then uses the built-in unknown-class row. The mass is the
 *             table prior (MASS_PRIOR) unless tracker_set_mass() gave the track a better one;
 *             fragile and container come from the class row. */
void scene_model_build(wfs_scene_t *out, const wfs_tracker_t *tr,
                       const wfs_place_t *places, uint32_t n_places,
                       const wfs_scene_name_t *names, uint32_t n_names,
                       const wfs_class_table_t *classes, const wfs_scene_params_t *params);

#endif /* WFS_SCENE_MODEL_H */
