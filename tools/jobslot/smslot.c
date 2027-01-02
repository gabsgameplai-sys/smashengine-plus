// smslot — run a command in one slot of a machine-wide job pool, so the suites and ctests of every worktree on one machine
// queue for the cores instead of oversubscribing them (tools/suite.sh runs each scenario's sim and tracediff through it, and
// CMakeLists.txt puts it in front of every ctest command).
//
//   smslot COMMAND [ARGS...]     wait for a free slot, then exec COMMAND holding it (exit status and signals are COMMAND's own)
//   smslot --status              how many slots the pool has and how many are held
//
// The pool is SM_JOBSLOT_DIR, else $SM_CACHE_DIR/jobslots: one file per slot (slot.00, slot.01, ...), each held by an flock
// on an open descriptor. The descriptor is inherited across the exec, so COMMAND (and whatever it starts that keeps it open)
// holds the slot until it exits; the kernel drops the lock when the last holder dies, so a crashed or killed run never leaves
// a slot taken. Its size: SM_JOBSLOTS, else the number in <pool>/size, else the core count. SM_JOBSLOTS=0 turns the pool off.
// Without SM_CACHE_DIR (and SM_JOBSLOT_DIR), or when the pool can't be made, COMMAND just runs.
//
// A command that already holds a slot (SM_JOBSLOT in its environment) runs its children without taking more, so a ctest
// that runs a suite can't deadlock the pool against itself.
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void run(char **argv) {
    execvp(argv[0], argv);
    fprintf(stderr, "smslot: %s: %s\n", argv[0], strerror(errno));
    exit(127);
}

static int pool_dir(char *out, size_t n) {
    const char *d = getenv("SM_JOBSLOT_DIR");
    if (d && *d) {
        snprintf(out, n, "%s", d);
    } else {
        const char *c = getenv("SM_CACHE_DIR");
        if (!c || !*c) return 0;
        snprintf(out, n, "%s/jobslots", c);
    }
    if (mkdir(out, 0777) != 0 && errno != EEXIST) return 0;
    return 1;
}

static int pool_size(const char *dir) {
    const char *e = getenv("SM_JOBSLOTS");
    if (e && *e) return atoi(e);
    char p[1100];
    snprintf(p, sizeof p, "%s/size", dir);
    FILE *f = fopen(p, "r");
    if (f) {
        int v = 0;
        int ok = fscanf(f, "%d", &v) == 1;
        fclose(f);
        if (ok && v > 0) return v;
    }
    long c = sysconf(_SC_NPROCESSORS_ONLN);
    return c > 0 ? (int)c : 4;
}

// Opens slot i and tries to lock it; the descriptor (still open, locked) or -1.
static int try_slot(const char *dir, int i) {
    char p[1100];
    snprintf(p, sizeof p, "%s/slot.%02d", dir, i);
    int fd = open(p, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return -2;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
    close(fd);
    return -1;
}

int main(int argc, char **argv) {
    char dir[1024];
    if (argc >= 2 && strcmp(argv[1], "--status") == 0) {
        if (!pool_dir(dir, sizeof dir)) { puts("smslot: no pool (SM_CACHE_DIR unset)"); return 0; }
        int n = pool_size(dir), held = 0;
        for (int i = 0; i < n; i++) {
            int fd = try_slot(dir, i);
            if (fd >= 0) { flock(fd, LOCK_UN); close(fd); } else held++;
        }
        printf("smslot: %s: %d of %d slots held\n", dir, held, n);
        return 0;
    }
    if (argc < 2) { fprintf(stderr, "usage: smslot COMMAND [ARGS...] | smslot --status\n"); return 2; }
    char **cmd = argv + 1;
    const char *held = getenv("SM_JOBSLOT");
    if (held && *held) run(cmd);   // (nested: the parent's slot covers this)
    if (!pool_dir(dir, sizeof dir)) run(cmd);
    int n = pool_size(dir);
    if (n <= 0) run(cmd);
    if (n > 99) n = 99;
    // Start at a different slot each time (fewer collisions between waiters); poll with a short jittered sleep.
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    unsigned seed = (unsigned)getpid() * 2654435761u ^ (unsigned)now.tv_nsec;
    for (;;) {
        int start = (int)(rand_r(&seed) % (unsigned)n);
        for (int k = 0; k < n; k++) {
            int i = (start + k) % n;
            int fd = try_slot(dir, i);
            if (fd == -2) run(cmd);   // (the pool's files can't be made: don't block the run on it)
            if (fd >= 0) {
                char v[8];
                snprintf(v, sizeof v, "%d", i);
                setenv("SM_JOBSLOT", v, 1);
                run(cmd);
            }
        }
        struct timespec ts = {0, (long)(10 + rand_r(&seed) % 40) * 1000000L};
        nanosleep(&ts, NULL);
    }
}
