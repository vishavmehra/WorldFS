/* qnx/eyes/handpub.h -- the hand verdict of each depth frame, into the block wfs-scene reads
 * (pure: the block is mapped by main.c and handed in, as thumbpub.h does for the thumbnails).
 *
 * THE SEAM FOR A BETTER PERSON DETECTOR (P1-19). The detector that ships is hand.c (a background
 * difference on depth). Anything better plugs in here and nowhere else:
 *   1. write a function of type eyes_person_fn (below) in a file of its own: it gets the whole
 *      frame (wfs_frame_in_t: depth, camera, arm joints, places) and answers 1 (a person is in
 *      the work area), 0 (not) or -1 (cannot tell);
 *   2. call eyes_person_use(fn, user) once, before the first frame;
 *   3. nothing else changes: wfs-scene, wfs-tree and the referee read the same block, the same
 *      scene-block flag, the same request flag.
 * Passing NULL puts the built-in detector back. The detector of lane L28 (person.h, person_find)
 * takes the same wfs_frame_in_t: its adapter is the one function to write.
 */
#ifndef WFS_EYES_HANDPUB_H
#define WFS_EYES_HANDPUB_H

#include <stdint.h>

#include "frame.h"
#include "hand.h"
#include "hand_block.h"

/* A person detector. px, when not NULL, gets a size figure for the log (not a rule). user is
 * what eyes_person_use() was given. */
typedef int (*eyes_person_fn)(void *user, const wfs_frame_in_t *in, uint32_t *px);

/* Hands in the block main.c created and set to version WFS_HAND_VERSION; NULL: no hand verdicts
 * are published (everything else runs). */
void eyes_hand_attach(wfs_hand_block_t *b);

/* The seam, above. */
void eyes_person_use(eyes_person_fn fn, void *user);

/* One frame with depth whose arm pose is known (in->arm_q); t_ns is its time in the scene's clock.
 * Runs the detector and, when it has a verdict, publishes it. Cheap when no block is attached. */
void eyes_hand_frame(const wfs_frame_in_t *in, uint64_t t_ns);

#endif /* WFS_EYES_HANDPUB_H */
