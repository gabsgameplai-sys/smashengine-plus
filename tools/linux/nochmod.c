// nochmod.c — LD_PRELOADed into a build on a card the user can write but not chmod (an exFAT SD card under FUSE, its files
// owned by root: CMake's and the linker's chmod / fchmod fail with EPERM there). A permission or owner change refused with EPERM
// reports success; everything else is the C library's. tools/linux/build.sh builds and uses it under SM_LINUX_NOPERMS=1.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define PASS(ret, name, proto, ...)                                  \
    ret name proto                                                   \
    {                                                                \
        static ret(*real) proto;                                     \
        if (!real) *(void **)&real = dlsym(RTLD_NEXT, #name);        \
        ret r = real(__VA_ARGS__);                                   \
        if (r != 0 && errno == EPERM) errno = 0, r = 0;              \
        return r;                                                    \
    }

PASS(int, chmod, (const char *p, mode_t m), p, m)
PASS(int, fchmod, (int fd, mode_t m), fd, m)
PASS(int, fchmodat, (int d, const char *p, mode_t m, int f), d, p, m, f)
PASS(int, chown, (const char *p, uid_t u, gid_t g), p, u, g)
PASS(int, fchown, (int fd, uid_t u, gid_t g), fd, u, g)
PASS(int, lchown, (const char *p, uid_t u, gid_t g), p, u, g)
PASS(int, fchownat, (int d, const char *p, uid_t u, gid_t g, int f), d, p, u, g, f)
