/* Any language, in C (feature H2): read a property, then move the object. File calls only: stat,
 * open, read, rename. Build it with any C compiler:  cc -o any_language any_language.c
 * usage: any_language OBJECT PLACE        for example: any_language shelf/upper/gear orders/1042 */
#define _POSIX_C_SOURCE 200809L    /* so open, read and stat are declared under -std=c11 too */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* The first line of a file, without its newline. 0 on success, -1 if it cannot be read. */
static int first_line(const char *path, char *buf, size_t n) {
    int fd = open(path, O_RDONLY);
    ssize_t got;

    if (fd < 0) {
        return -1;
    }
    got = read(fd, buf, n - 1);
    close(fd);
    if (got < 0) {
        return -1;
    }
    buf[got] = '\0';
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

int main(int argc, char **argv) {
    const char *root = getenv("WFS_ROOT") != NULL ? getenv("WFS_ROOT") : "/world";
    char src[512], dst[512], file[600], text[256];
    struct stat st;
    const char *name;

    if (argc != 3) {
        fprintf(stderr, "usage: any_language OBJECT PLACE\n");
        return 3;
    }
    name = strrchr(argv[1], '/') != NULL ? strrchr(argv[1], '/') + 1 : argv[1];
    if (snprintf(src, sizeof src, "%s/%s", root, argv[1]) >= (int)sizeof src ||
        snprintf(dst, sizeof dst, "%s/%s/%s", root, argv[2], name) >= (int)sizeof dst) {
        fprintf(stderr, "a path is too long\n");
        return 3;
    }
    if (stat(src, &st) != 0 || !S_ISDIR(st.st_mode)) {         /* an object is a directory */
        fprintf(stderr, "%s is not an object\n", argv[1]);
        return 1;
    }

    snprintf(file, sizeof file, "%s/.class", src);
    if (first_line(file, text, sizeof text) == 0) {
        printf("class: %s\n", text);
    }
    snprintf(file, sizeof file, "%s/.mass", src);
    if (first_line(file, text, sizeof text) == 0) {
        printf("mass:  %s\n", text);
    }

    /* rename does not move "into" a place the way mv does, so name the whole new path. */
    if (rename(src, dst) != 0) {
        int err = errno;

        snprintf(file, sizeof file, "%s/.wfs/why", root);       /* the errno, and the reason is a file */
        if (first_line(file, text, sizeof text) != 0) {
            text[0] = '\0';
        }
        fprintf(stderr, "not moved: %s: %s\n", strerror(err), text);
        return 1;
    }
    printf("moved to %s\n", argv[2]);
    return 0;
}
