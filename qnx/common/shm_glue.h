/* scratch/placeholder/shm_glue.h -- PLACEHOLDER shared-memory mapping helper for the QNX glue.
 *
 * technical-doc 2 lists qnx/common/shm.c ("map, read with sequence lock") but it does not exist.
 * The sequence lock itself is lane L4's qnx/common/seqlock.h (header-only, host-tested); this
 * header only adds the OS part: opening and mapping a named block, and refusing to map a block
 * whose size is not the size we expect (Opus note: do not map a full wfs_scene_t over a smaller
 * object; a wrong size means a version mismatch).
 * UNVERIFIED: POSIX shared memory on QNX 8.0.
 */
#ifndef WFS_SHM_GLUE_H
#define WFS_SHM_GLUE_H

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "seqlock.h"
#include "shm.h"

/* Map a named block. create=1: make it, size it and map it read-write (the single writer).
 * create=0: map an existing one, read-only unless writable=1, and ONLY if its size is exactly
 * `size` (fstat). NULL on failure; errno is ENOMSG when the size is wrong. */
static inline void *wfs_shm_map(const char *name, size_t size, int writable, int create) {
    // VERIFY IN QNX 8.0: shm_open() flags and name rules; mode bits for readers in another group
    int fd = shm_open(name, create ? (O_CREAT | O_RDWR) : (writable ? O_RDWR : O_RDONLY), 0644);
    if (fd == -1) return NULL;
    if (create) {
        // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/f/ftruncate.html): ftruncate() sizes a shared-memory object, zero-filled
        if (ftruncate(fd, (off_t)size) != 0) { close(fd); return NULL; }
    } else {
        struct stat st;
        // VERIFY IN QNX 8.0: fstat() on a shm fd reports the size set by ftruncate() in st_size
        if (fstat(fd, &st) != 0 || (size_t)st.st_size != size) {
            close(fd);
            errno = ENOMSG;
            return NULL;
        }
    }
    int prot = (create || writable) ? (PROT_READ | PROT_WRITE) : PROT_READ;
    // VERIFY IN QNX 8.0: mmap() of a shm fd with MAP_SHARED; read-only mapping by a non-owner
    void *p = mmap(NULL, size, prot, MAP_SHARED, fd, 0);
    close(fd);
    return p == MAP_FAILED ? NULL : p;
}

/* Monotonic nanoseconds for the seqlock's version gate. */
static inline uint64_t wfs_mono_ns(void) {
    struct timespec ts;
    // VERIFY IN QNX 8.0 (docs-confirmed: https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/clock_gettime.html): clock_gettime(CLOCK_MONOTONIC) on QNX 8.0
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

#endif /* WFS_SHM_GLUE_H */
