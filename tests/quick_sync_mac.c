// Loaded into the tests by scripts/test.sh on a Mac. Each save of the app asks the drive to empty its own cache
// (F_FULLFSYNC, about 4 ms, one at a time for the whole Mac), so tests that save much only wait for the drive.
// Here such a call is a plain fsync: the bytes still go to the drive and a bad file still fails. What is not done is the
// one thing no test can see, whether the bytes outlive a power cut. Only scripts/test.sh loads it, only for its tests.
// TEST_FULL_SYNC in the environment keeps the real call: for a whole run, or for one test (src/host/full_sync_tests.blood).
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int quick_fcntl(int fd, int cmd, ...) {
    va_list args;
    va_start(args, cmd);
    void *arg = va_arg(args, void *);
    va_end(args);
    // The compiler keeps its store as safe as ever.
    if ((cmd == F_FULLFSYNC || cmd == F_BARRIERFSYNC) && !getenv("TEST_FULL_SYNC") && strcmp(getprogname(), "blood") != 0)
        return fsync(fd);
    return fcntl(fd, cmd, arg);
}

__attribute__((used, section("__DATA,__interpose"))) static struct {
    int (*mine)(int, int, ...);
    int (*theirs)(int, int, ...);
} quick_sync[] = {{quick_fcntl, fcntl}};
