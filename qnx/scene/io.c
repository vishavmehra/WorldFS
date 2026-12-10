/* qnx/scene/io.c -- the plain files wfs-scene reads. Glue: the only file in wfs-scene besides
 * main.c that calls the OS.
 *
 * The name table file is read and written by names.h itself (names_load, names_save: atomic, temp
 * file then rename). What is left: the site's places (env.template.md 4.1 `places_file`) and the
 * class property table, as text for the pure parsers (scene_places_parse, mass_parse_table).
 */
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "scene.h"

int scene_read_text_file(const char *path, char *buf, size_t cap) {
    // VERIFY IN QNX 8.0: open(O_RDONLY) and read() on a file of the image's file system
    int fd = open(path, O_RDONLY);
    if (fd == -1) return -1;
    size_t got = 0;
    for (;;) {
        ssize_t n = read(fd, buf + got, cap - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { if (n < 0) got = cap; break; }
        got += (size_t)n;
        if (got == cap) break;
    }
    close(fd);
    return got >= cap ? -1 : (int)got;                    /* unreadable, or too big to be ours */
}
