// Compile with clang -Wall -Wextra -Werror -fobjc-arc -Ilibs/switchblade_host/mac
// -Ilibs/ui/mac tests/file_changes_mac.m -framework Cocoa -o "$PI_SCRATCH/file-review".
// Run only with HOME and CFFIXED_USER_HOME set to the same fresh, empty demo directory.
#import <Foundation/Foundation.h>
#include <assert.h>
#include <stdint.h>
#include <unistd.h>
#include "switchblade_internal.h"
#include <copyfile.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>

// Fail halfway through transfer. A reader must not be able to see the final name.
static const char *final_name;
static int visible_during_failure;
static int partial(int fd) {
    assert(write(fd, "half", 4) == 4);
    visible_during_failure = access(final_name, F_OK) == 0;
    errno = ENOSPC;
    return -1;
}
static __attribute__((unused)) int probe_copy(const char *s, const char *d, copyfile_state_t state, copyfile_flags_t flags) {
    if (!final_name) return copyfile(s,d,state,flags);
    int fd = open(d,O_WRONLY|O_CREAT|O_EXCL,0600);
    assert(fd >= 0);
    int rc = partial(fd);
    close(fd);
    return rc;
}
static __attribute__((unused)) int probe_fcopy(int src, int dst, copyfile_state_t state, copyfile_flags_t flags) {
    return final_name ? partial(dst) : fcopyfile(src,dst,state,flags);
}
#define copyfile probe_copy
#define fcopyfile probe_fcopy
#include "storage_mac.m"
#undef copyfile
#undef fcopyfile
uint64_t switchblade_desktop_live_host(uint64_t host) { return host; }
void switchblade_desktop_notify_host(uint64_t host, int32_t code) { (void)host; (void)code; }
static uint64_t apply(uint64_t op, const char *a, const char *b, uint64_t id) {
    return switchblade_mac_file_change(op, (const uint8_t *)a, strlen(a), (const uint8_t *)b, strlen(b), id);
}
int main(void) {
    @autoreleasepool {
        NSString *home = [NSString stringWithUTF8String:getenv("HOME")];
        if (![NSHomeDirectory() isEqual:home] || !getenv("CFFIXED_USER_HOME") ||
            [[NSFileManager defaultManager] contentsOfDirectoryAtPath:home error:NULL].count != 0) { puts("Home override rejected. No files written."); return 2; }
        NSString *a = [home stringByAppendingString:@"/demo.txt"];
        NSString *b = [home stringByAppendingString:@"/other.txt"];
        NSString *c = [home stringByAppendingString:@"/another.txt"];
        NSString *d = [home stringByAppendingString:@"/renamed.txt"];
        NSString *e = [home stringByAppendingString:@"/sym.txt"];
        assert([@"source" writeToFile:a atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
        assert([@"keep" writeToFile:b atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
        const char *src = a.fileSystemRepresentation;
        assert(symlink(src, e.fileSystemRepresentation) == 0);
        uint64_t id = apply(0,src,"",0);
        assert(id && !apply(0,e.fileSystemRepresentation,"",0));
        assert(!apply(1,src,c.fileSystemRepresentation,id+1));
        for (int op = 1; op <= 2; op++) assert(!apply(op,src,b.fileSystemRepresentation,id));
        assert([[NSString stringWithContentsOfFile:b encoding:NSUTF8StringEncoding error:NULL] isEqual:@"keep"]);
        final_name = c.fileSystemRepresentation;
        assert(!apply(2,src,final_name,id));
        BOOL partial_seen = visible_during_failure || access(final_name,F_OK) == 0;
        final_name = NULL;
        assert([@"new content" writeToFile:a atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
        BOOL stale = apply(0,src,"",0) == id;
        printf("partial visible: %d, stale identity accepted: %d\n", partial_seen, stale);
        if (partial_seen || stale) return 1;
        assert(!apply(1,src,d.fileSystemRepresentation,id));
        assert([@"source" writeToFile:a atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
        assert(chmod(src,0750) == 0);
        id = apply(0,src,"",0);
        assert(apply(2,src,c.fileSystemRepresentation,id));
        struct stat copy;
        assert(stat(c.fileSystemRepresentation, &copy) == 0 && (copy.st_mode & 0777) == 0750);
        assert(apply(1,src,d.fileSystemRepresentation,id));
        assert(access(src,F_OK) != 0);
        assert(apply(0,d.fileSystemRepresentation,"",0) == id);
        for (NSString *p in @[c,d]) assert([[NSString stringWithContentsOfFile:p encoding:NSUTF8StringEncoding error:NULL] isEqual:@"source"]);
        puts("PASS: move and copy preserved bytes, occupied paths unchanged, stale identity and symlink refused");
    }
}
