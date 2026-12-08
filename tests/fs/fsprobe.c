/* tests/fs/fsprobe.c -- one small POSIX probe for the filesystem conformance scripts.
 *
 * The scripts run on the QNX target, which has few shell utilities. What the shell cannot do
 * (stat fields, errno names, locks, non-blocking reads, timings, signals) is done here in C11
 * and POSIX.1-2008: no QNX header, no other library, one file.
 * Build: gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -o fsprobe fsprobe.c
 *
 * Output is one line, never strerror text (it differs between tools):
 *   OK dur_ms=<n> t_end_ms=<epoch ms> [key=value ...] [names=|data=|target=<rest of line>]
 *   ERR <ENAME>        the errno name, for example ERR EEXIST (exit 1)
 *   ERR USAGE <text>   wrong arguments (exit 2)
 * follow and pollread print WAITING first, lock prints LOCKED first, once they are in place.
 * data= is escaped: backslash is \\, newline is \n, bytes outside 0x20..0x7e are \xHH.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#ifndef _WIN32
#include <poll.h>
#include <sys/select.h>
/* VERIFY IN QNX 8.0: flock(), LOCK_SH, LOCK_EX, LOCK_NB in <sys/file.h>. flock is not POSIX;
 * only the lock command uses it (FS-70 to FS-72). */
#include <sys/file.h>
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0
#endif

#define BUFMAX 8192
static char out[BUFMAX * 3];
static size_t outn;

static void put(const char *fmt, ...) {
    va_list ap;
    int n;
    if (outn >= sizeof out - 1) return;
    va_start(ap, fmt);
    n = vsnprintf(out + outn, sizeof out - outn, fmt, ap);
    va_end(ap);
    outn = n > 0 ? outn + (size_t)n : outn;
    if (outn >= sizeof out) outn = sizeof out - 1;
}

static void put_data(const unsigned char *p, long n) {
    put(" n=%ld data=", n);
    for (long i = 0; i < n; i++) {
        if (p[i] == '\\') put("\\\\");
        else if (p[i] == '\n') put("\\n");
        else if (p[i] >= 0x20 && p[i] <= 0x7e) put("%c", p[i]);
        else put("\\x%02x", p[i]);
    }
}

static size_t unescape(char *s) {              /* \n and \\ only; enough for control writes */
    size_t o = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        if (s[i] == '\\' && (s[i + 1] == 'n' || s[i + 1] == '\\')) {
            s[o++] = s[i + 1] == 'n' ? '\n' : '\\';
            i++;
        } else {
            s[o++] = s[i];
        }
    }
    s[o] = '\0';
    return o;
}

/* Every errno in filesystem-spec section 8 is named here. */
#define E(x) { x, #x }
static const struct { int no; const char *name; } enames[] = {
    E(ENOENT), E(EACCES), E(EPERM), E(EMLINK), E(EEXIST), E(ENOTDIR), E(EINVAL), E(EFBIG),
    E(ENOSPC), E(ERANGE), E(ENOTEMPTY), E(EBUSY), E(EIO), E(EROFS), E(EAGAIN), E(EINTR),
    E(EISDIR), E(EXDEV), E(ENAMETOOLONG), E(ENOSYS), E(ELOOP), E(ENXIO), E(EBADF), E(EFAULT),
#ifdef EHOSTUNREACH
    E(EHOSTUNREACH),
#endif
#ifdef ESTALE
    E(ESTALE),
#endif
#ifdef ECANCELED
    E(ECANCELED),
#endif
};

static const char *errname(int e) {
    static char num[32];
    for (size_t i = 0; i < sizeof enames / sizeof enames[0]; i++)
        if (enames[i].no == e) return enames[i].name;
    snprintf(num, sizeof num, "E%d", e);
    return num;
}

static long long epoch_ms(void) {
#ifdef CLOCK_REALTIME
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
        return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
    return (long long)time(NULL) * 1000;
}

static double mono_us(void) {
#ifdef CLOCK_MONOTONIC
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
#endif
    return (double)epoch_ms() * 1e3;
}

/* ---- stat, directories, timing ---------------------------------------------------------- */

static int cmd_stat(int ac, char **av) {          /* stat PATH [nofollow] */
    struct stat s;
    char t = 'o';
#ifdef _WIN32
    (void)ac;
    if (stat(av[0], &s) != 0) return -1;          /* no symbolic links in the Windows runtime */
#else
    if ((ac > 1 ? lstat(av[0], &s) : stat(av[0], &s)) != 0) return -1;
#endif
    if (S_ISDIR(s.st_mode)) t = 'd';
    else if (S_ISREG(s.st_mode)) t = 'f';
#ifdef S_ISLNK
    else if (S_ISLNK(s.st_mode)) t = 'l';
#endif
    put(" ino=%llu size=%lld mode=%04o type=%c uid=%ld gid=%ld nlink=%ld",
        (unsigned long long)s.st_ino, (long long)s.st_size, (unsigned)(s.st_mode & 07777), t,
        (long)s.st_uid, (long)s.st_gid, (long)s.st_nlink);
    put(" mtime=%lld atime=%lld ctime=%lld", (long long)s.st_mtime, (long long)s.st_atime,
        (long long)s.st_ctime);
#ifdef _WIN32
    put(" blksize=-1 blocks=-1");                 /* not in the Windows runtime */
#else
    put(" blksize=%ld blocks=%lld", (long)s.st_blksize, (long long)s.st_blocks);
#endif
    return 0;
}

static int cmd_readdir(int ac, char **av) {
    DIR *d = opendir(av[0]);
    struct dirent *e;
    char names[BUFMAX];
    size_t n = 0;
    int count = 0;
    (void)ac;
    if (d == NULL) return -1;
    names[0] = '\0';
    for (; (e = readdir(d)) != NULL; count++)
        if (n + strlen(e->d_name) + 2 < sizeof names)
            n += (size_t)snprintf(names + n, sizeof names - n, "%s%s", n ? " " : "", e->d_name);
    closedir(d);
    put(" count=%d names=%s", count, names);
    return 0;
}

static int cmp_d(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* bench stat|readdir PATH N: N timed calls in microseconds, for FS-19 and FS-33. */
static int cmd_bench(int ac, char **av) {
    static double us[10000];
    int n = atoi(av[2]), entries = 0, is_dir = strcmp(av[0], "readdir") == 0;
    (void)ac;
    if (n < 1 || n > 10000 || (!is_dir && strcmp(av[0], "stat") != 0)) {
        errno = EINVAL;
        return -1;
    }
    for (int i = 0; i < n; i++) {
        struct stat s;
        double t0 = mono_us();
        if (is_dir) {
            DIR *d = opendir(av[1]);
            if (d == NULL) return -1;
            for (entries = 0; readdir(d) != NULL;) entries++;
            closedir(d);
        } else if (stat(av[1], &s) != 0) {
            return -1;
        }
        us[i] = mono_us() - t0;
    }
    qsort(us, (size_t)n, sizeof us[0], cmp_d);
    put(" n=%d entries=%d median_us=%.1f p99_us=%.1f max_us=%.1f", n, entries, us[n / 2],
        us[(n * 99) / 100], us[n - 1]);
    return 0;
}

/* ---- changing the tree ------------------------------------------------------------------ */

static int cmd_mkdir(int ac, char **av) {         /* mkdir PATH [OCTAL MODE]; umask is 0 */
    mode_t m = ac > 1 ? (mode_t)strtol(av[1], NULL, 8) : 0775;
#ifdef _WIN32
    (void)m;
    return mkdir(av[0]);
#else
    return mkdir(av[0], m);
#endif
}
static int cmd_rmdir(int ac, char **av) { (void)ac; return rmdir(av[0]); }
static int cmd_unlink(int ac, char **av) { (void)ac; return unlink(av[0]); }
static int cmd_rename(int ac, char **av) { (void)ac; return rename(av[0], av[1]); }
static int cmd_chmod(int ac, char **av) {
    (void)ac;
    return chmod(av[0], (mode_t)strtol(av[1], NULL, 8));
}

static int cmd_utime(int ac, char **av) {         /* no times: set to now (FS-40); else FS-42 */
    struct utimbuf tb;
    if (ac < 3) return utime(av[0], NULL);
    tb.actime = (time_t)atoll(av[1]);
    tb.modtime = (time_t)atoll(av[2]);
    return utime(av[0], &tb);
}

#ifdef _WIN32
#define NOT_ON_WINDOWS { (void)ac; (void)av; errno = ENOSYS; return -1; }
static int cmd_link(int ac, char **av) NOT_ON_WINDOWS
static int cmd_symlink(int ac, char **av) NOT_ON_WINDOWS
static int cmd_readlink(int ac, char **av) NOT_ON_WINDOWS
static int cmd_chown(int ac, char **av) NOT_ON_WINDOWS
static int cmd_mkfifo(int ac, char **av) NOT_ON_WINDOWS
static int cmd_ids(int ac, char **av) NOT_ON_WINDOWS
static int cmd_lock(int ac, char **av) NOT_ON_WINDOWS
static int cmd_pollread(int ac, char **av) NOT_ON_WINDOWS
#else
static int cmd_link(int ac, char **av) { (void)ac; return link(av[0], av[1]); }
static int cmd_symlink(int ac, char **av) { (void)ac; return symlink(av[0], av[1]); }
static int cmd_chown(int ac, char **av) {
    (void)ac;
    return chown(av[0], (uid_t)atol(av[1]), (gid_t)atol(av[2]));
}
/* FS-64: mkfifo is mknod(S_IFIFO) in POSIX, so it reaches the same handler as mknod. */
static int cmd_mkfifo(int ac, char **av) { (void)ac; return mkfifo(av[0], 0644); }

static int cmd_readlink(int ac, char **av) {
    char buf[BUFMAX];
    ssize_t n = readlink(av[0], buf, sizeof buf - 1);
    (void)ac;
    if (n < 0) return -1;
    buf[n] = '\0';
    put(" target=%s", buf);
    return 0;
}

static int cmd_ids(int ac, char **av) {
    gid_t g[64];
    int n = getgroups(64, g);
    (void)ac;
    (void)av;
    put(" uid=%ld gid=%ld groups=", (long)getuid(), (long)getgid());
    for (int i = 0; i < n; i++) put("%s%ld", i ? "," : "", (long)g[i]);
    return 0;
}

/* lock PATH ex|sh SECS: hold an advisory lock for SECS seconds. It goes when this process
 * closes the file or dies (FS-70 to FS-72). LOCK_NB, so a refused lock is ERR EAGAIN. */
static int cmd_lock(int ac, char **av) {
    int fd, shared = strcmp(av[1], "sh") == 0;
    (void)ac;
    if (!shared && strcmp(av[1], "ex") != 0) { errno = EINVAL; return -1; }
    fd = open(av[0], O_RDONLY | O_BINARY);
    if (fd < 0 || flock(fd, (shared ? LOCK_SH : LOCK_EX) | LOCK_NB) != 0) return -1;
    printf("LOCKED %s\n", av[1]);
    fflush(stdout);
    sleep((unsigned)atoi(av[2]));
    return close(fd);
}

/* pollread PATH poll|select MS: read to the end, then wait up to MS for the file to become
 * readable again (FS-79). Prints WAITING, then ready=1 or ready=0. */
static int cmd_pollread(int ac, char **av) {
    unsigned char buf[BUFMAX];
    int fd = open(av[0], O_RDONLY | O_NONBLOCK | O_BINARY), ms = atoi(av[2]), ready;
    ssize_t r;
    (void)ac;
    if (fd < 0) return -1;
    while ((r = read(fd, buf, sizeof buf)) > 0) {}
    if (r < 0 && errno != EAGAIN) return -1;
    printf("WAITING\n");
    fflush(stdout);
    if (strcmp(av[1], "select") == 0) {
        fd_set rs;
        struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
        FD_ZERO(&rs);
        FD_SET(fd, &rs);
        ready = select(fd + 1, &rs, NULL, NULL, &tv);
    } else {
        struct pollfd pf = { fd, POLLIN, 0 };
        ready = poll(&pf, 1, ms);
    }
    if (ready < 0) return -1;
    put(" ready=%d", ready > 0);
    return close(fd);
}
#endif

/* ---- reading and writing ---------------------------------------------------------------- */

/* Reads until a zero-length read or max bytes. Returns the total, or -1 with errno set. */
static long read_all(int fd, unsigned char *buf, size_t max) {
    size_t tot = 0;
    while (tot < max) {
        ssize_t r = read(fd, buf + tot, max - tot);
        if (r < 0) return -1;
        if (r == 0) break;
        tot += (size_t)r;
    }
    return (long)tot;
}

static int cmd_read(int ac, char **av) {          /* read PATH [MAX [OFFSET]]: FS-73, FS-74 */
    unsigned char buf[BUFMAX];
    long max = ac > 1 ? atol(av[1]) : 4096, n;
    int fd = open(av[0], O_RDONLY | O_BINARY), e;
    if (fd < 0) return -1;
    if (max > BUFMAX) max = BUFMAX;
    n = ac > 2 && lseek(fd, (off_t)atol(av[2]), SEEK_SET) < 0 ? -1 : read_all(fd, buf, (size_t)max);
    e = errno;
    close(fd);
    errno = e;
    if (n < 0) return -1;
    put_data(buf, n);
    return 0;
}

/* read2 PATH: read to the end, then once more; both are 0 bytes if the file is not streaming. */
static int cmd_read2(int ac, char **av) {
    unsigned char buf[BUFMAX];
    long n1;
    ssize_t r2;
    int fd = open(av[0], O_RDONLY | O_BINARY);
    (void)ac;
    if (fd < 0) return -1;
    n1 = read_all(fd, buf, sizeof buf);
    r2 = n1 < 0 ? -1 : read(fd, buf, 16);
    close(fd);
    if (n1 < 0 || r2 < 0) return -1;
    put(" n=%ld n2=%ld", n1, (long)r2);
    return 0;
}

/* reread PATH SECS: read all, wait, rewind, read all again. One open shows one value (FS-75). */
static int cmd_reread(int ac, char **av) {
    unsigned char a[BUFMAX], b[BUFMAX];
    long n1, n2 = -1;
    int fd = open(av[0], O_RDONLY | O_BINARY);
    (void)ac;
    if (fd < 0) return -1;
    n1 = read_all(fd, a, sizeof a);
    if (n1 >= 0) {
        sleep((unsigned)atoi(av[1]));
        n2 = lseek(fd, 0, SEEK_SET) < 0 ? -1 : read_all(fd, b, sizeof b);
    }
    close(fd);
    if (n1 < 0 || n2 < 0) return -1;
    put(" same=%d", n1 == n2 && memcmp(a, b, (size_t)n1) == 0);
    put_data(a, n1);
    return 0;
}

/* follow PATH: read to the end, print WAITING, then one more blocking read. A streaming file
 * answers when its value changes (FS-77); a signal ends it with ERR EINTR (FS-80). */
static int cmd_follow(int ac, char **av) {
    unsigned char buf[BUFMAX];
    ssize_t r;
    int fd = open(av[0], O_RDONLY | O_BINARY);
    (void)ac;
    if (fd < 0 || read_all(fd, buf, sizeof buf) < 0) return -1;
    printf("WAITING\n");
    fflush(stdout);
    r = read(fd, buf, sizeof buf);
    if (r < 0) return -1;
    put_data(buf, (long)r);
    return 0;
}

/* nbread PATH: non-blocking; read until nothing is left, then once more (FS-78: ERR EAGAIN). */
static int cmd_nbread(int ac, char **av) {
    unsigned char buf[BUFMAX];
    ssize_t r;
    int fd = open(av[0], O_RDONLY | O_NONBLOCK | O_BINARY);
    (void)ac;
    if (fd < 0) return -1;
    while ((r = read(fd, buf, sizeof buf)) > 0) {}
    if (r == 0) r = read(fd, buf, sizeof buf);
    if (r < 0) return -1;
    put(" extra=%ld", (long)r);
    return 0;
}

/* write PATH TEXT [trunc|append]: no O_CREAT, so a missing file is an error, not a new file. */
static int cmd_write(int ac, char **av) {
    int fl = O_WRONLY | O_BINARY, fd, e;
    ssize_t w;
    if (ac > 2) fl |= strcmp(av[2], "append") == 0 ? O_APPEND : O_TRUNC;
    fd = open(av[0], fl);
    if (fd < 0) return -1;
    w = write(fd, av[1], unescape(av[1]));
    e = errno;
    close(fd);
    errno = e;
    if (w < 0) return -1;
    put(" n=%ld", (long)w);
    return 0;
}

/* open PATH flag...: rdonly wronly rdwr creat excl trunc append nonblock (FS-63). */
static int cmd_open(int ac, char **av) {
    static const struct { const char *w; int f; } fl[] = {
        { "rdonly", O_RDONLY }, { "wronly", O_WRONLY }, { "rdwr", O_RDWR }, { "creat", O_CREAT },
        { "excl", O_EXCL }, { "trunc", O_TRUNC }, { "append", O_APPEND },
        { "nonblock", O_NONBLOCK },
    };
    int flags = O_BINARY, fd;
    for (int i = 1; i < ac; i++) {
        size_t k = 0;
        while (k < sizeof fl / sizeof fl[0] && strcmp(av[i], fl[k].w) != 0) k++;
        if (k == sizeof fl / sizeof fl[0]) { errno = EINVAL; return -1; }
        flags |= fl[k].f;
    }
    fd = open(av[0], flags, 0644);
    if (fd < 0) return -1;
    close(fd);
    put(" opened=1");
    return 0;
}

/* ---- main ------------------------------------------------------------------------------- */

static void on_sig(int s) { (void)s; }

static const struct { const char *name; int (*fn)(int, char **); int min, max; } cmds[] = {
    { "stat", cmd_stat, 1, 2 }, { "readdir", cmd_readdir, 1, 1 }, { "bench", cmd_bench, 3, 3 },
    { "mkdir", cmd_mkdir, 1, 2 }, { "rmdir", cmd_rmdir, 1, 1 }, { "unlink", cmd_unlink, 1, 1 },
    { "rename", cmd_rename, 2, 2 }, { "link", cmd_link, 2, 2 }, { "symlink", cmd_symlink, 2, 2 },
    { "readlink", cmd_readlink, 1, 1 }, { "chmod", cmd_chmod, 2, 2 }, { "chown", cmd_chown, 3, 3 },
    { "utime", cmd_utime, 1, 3 }, { "mkfifo", cmd_mkfifo, 1, 1 }, { "open", cmd_open, 1, 9 },
    { "read", cmd_read, 1, 3 }, { "read2", cmd_read2, 1, 1 }, { "reread", cmd_reread, 2, 2 },
    { "follow", cmd_follow, 1, 1 }, { "nbread", cmd_nbread, 1, 1 },
    { "pollread", cmd_pollread, 3, 3 },
    { "write", cmd_write, 2, 3 }, { "lock", cmd_lock, 3, 3 }, { "ids", cmd_ids, 0, 0 },
};
#define NCMDS (sizeof cmds / sizeof cmds[0])

int main(int argc, char **argv) {
    double t0;
    size_t i;
    int rc, e;

    for (i = 0; argc > 1 && i < NCMDS && strcmp(argv[1], cmds[i].name) != 0; i++) {}
    if (argc < 2 || i == NCMDS || argc - 2 < cmds[i].min || argc - 2 > cmds[i].max) {
        printf("ERR USAGE fsprobe <command> <args>; commands:");
        for (i = 0; i < NCMDS; i++) printf(" %s", cmds[i].name);
        printf("\n");
        return 2;
    }
#ifdef _WIN32
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
#else
    struct sigaction sa;
    umask(0);                       /* FS-24: the mode asked for is the mode tested */
    memset(&sa, 0, sizeof sa);      /* no SA_RESTART: a blocked call must return EINTR (FS-108) */
    sa.sa_handler = on_sig;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
#endif
    t0 = mono_us();
    errno = 0;
    rc = cmds[i].fn(argc - 2, argv + 2);
    e = errno;
    if (rc != 0) {
        printf("ERR %s\n", errname(e));
        return 1;
    }
    printf("OK dur_ms=%.0f t_end_ms=%lld%s\n", (mono_us() - t0) / 1e3, epoch_ms(), out);
    return 0;
}
