// Interrupt actual operations in a separate process. Never run
// child operations on an argv path; the parent creates the disposable fixture.
#import "storage_rules.h"
#include <assert.h>
#include <libproc.h>

static const char *interrupt_at;
static int sync_count;
static void interrupt_step(const char *step) {
    if (interrupt_at && !strcmp(interrupt_at, step)) _exit(77);
}
static int test_sync(int fd) {
    int rc = fsync(fd);
    if (!rc) interrupt_step(++sync_count == 1 ? "intent" : "outcome");
    return rc;
}
// Another writer takes the chosen Trash name between choice and move.
static BOOL clash_next;
static int test_rename(int src, const char *from, int dst, const char *to, unsigned flags) {
    if (clash_next) {
        clash_next = NO;
        int fd = openat(dst, to, O_CREAT | O_EXCL | O_WRONLY, 0600);
        assert(fd >= 0 && write(fd, "clash", 5) == 5);
        close(fd);
    }
    interrupt_step("before rename");
    int rc = renameatx_np(src, from, dst, to, flags);
    if (!rc) interrupt_step("renamed");
    return rc;
}
static int test_unlink(int dir, const char *name, int flags) {
    int rc = unlinkat(dir, name, flags);
    if (!rc) interrupt_step("unlinked");
    return rc;
}
static int fail_write;
static ssize_t test_write(int fd, const void *buf, size_t len) {
    if (fail_write == 1) { errno = ENOSPC; return -1; }
    if (fail_write == 2) return write(fd, buf, len / 2);
    return write(fd, buf, len);
}
static BOOL fail_replace;
static int test_replace(int src, const char *from, int dst, const char *to) {
    if (fail_replace) { errno = ENOSPC; return -1; }
    return renameat(src, from, dst, to);
}
// Still exceeds 512 retained rows, but avoids parsing 112,600 records on every run.
#define CLEAN_ROTATION_BYTES (256 * 1024)
// Generated fixtures are private to this process group. Keep real, system-wide
// discovery in the open-file test, crash children and all other integration cases.
static BOOL generated_homes;
#define proc_listpidspath(type, info, path, flags, buf, size) \
    proc_listpidspath(generated_homes ? PROC_PGRP_ONLY : (type), generated_homes ? (uint32_t)getpgrp() : (info), path, flags, buf, size)
#define renameat test_replace
#define write test_write
#define fsync test_sync
#define renameatx_np test_rename
#define unlinkat test_unlink
#import "storage_rules_history.h"
#undef proc_listpidspath
#undef renameat
#undef write
#undef fsync
#undef renameatx_np
#undef unlinkat

static NSString *const sample = @"Dev/demo/target/debug/deps/libdemo-1234567890abcdef.rlib";
static NSString *test_home(NSString *base) {
    NSString *home = [base stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSFileManager *fm = NSFileManager.defaultManager;
    assert([fm createDirectoryAtPath:[home stringByAppendingPathComponent:sample.stringByDeletingLastPathComponent]
        withIntermediateDirectories:YES attributes:nil error:NULL]);
    assert([@"[package]" writeToFile:[home stringByAppendingString:@"/Dev/demo/Cargo.toml"] atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
    assert([@"!<arch>\nlib.rmeta" writeToFile:[home stringByAppendingPathComponent:sample] atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
    assert(!mkdir([home stringByAppendingString:@"/.Trash"].fileSystemRepresentation, 0700));
    return home;
}
static NSArray *apply(NSString *home, NSString *op) {
    return clean_apply(home, op, [NSSet set]);
}
static NSString *reviewed(NSString *home, NSString *op) {
    NSString *proof = clean_inventory(home, [NSSet set]).firstObject;
    assert([proof hasPrefix:@"cargo	"]);
    return [NSString stringWithFormat:@"%@\n%@", op, proof];
}
static int crash_child(char **argv) {
    char base[PATH_MAX], cwd[PATH_MAX];
    assert(getenv("PI_SCRATCH") && realpath(getenv("PI_SCRATCH"), base) && getcwd(cwd, sizeof cwd));
    assert(!strncmp(base, cwd, strlen(base)) && cwd[strlen(base)] == '/');
    interrupt_at = argv[1];
    apply([NSString stringWithUTF8String:cwd], [NSString stringWithFormat:@"%s\n%s", argv[2], argv[3]]);
    return 1;
}
static void crash_tests(NSString *base) {
    for (NSString *method in @[@"trash", @"delete-final", @"undo"]) {
        for (NSString *step in @[@"before rename", @"intent", @"renamed", @"unlinked", @"outcome"]) @autoreleasepool {
            BOOL final = [method isEqual:@"delete-final"], undo = [method isEqual:@"undo"];
            if (!final && [step isEqual:@"unlinked"]) continue;
            NSString *home = test_home(base);
            assert(!mkdir([home stringByAppendingString:@"/.dropbox"].fileSystemRepresentation, 0700));
            NSString *mine = [[home stringByAppendingString:@"/.Trash/"] stringByAppendingString:sample.lastPathComponent];
            assert([@"mine" writeToFile:mine atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
            NSString *arg = undo ? apply(home, reviewed(home, @"trash")).firstObject[@"trash"] : clean_inventory(home, [NSSet set]).firstObject;
            NSTask *child = [NSTask new];
            child.executableURL = NSBundle.mainBundle.executableURL;
            child.currentDirectoryURL = [NSURL fileURLWithPath:home];
            child.arguments = @[step, method, arg];
            assert([child launchAndReturnError:NULL]);
            [child waitUntilExit];
            assert(child.terminationStatus == 77);
            NSArray *history = apply(home, @"history");
            assert(history.count == (undo ? 2 : 1));
            assert([history isEqual:apply(home, @"history")]);
            NSDictionary *last = history.lastObject;
            BOOL before = [step isEqual:@"before rename"] || [step isEqual:@"intent"];
            BOOL gone = final && ([step isEqual:@"unlinked"] || [step isEqual:@"outcome"]);
            BOOL original = before != undo;
            assert([NSFileManager.defaultManager fileExistsAtPath:[home stringByAppendingPathComponent:sample]] == original);
            if (original) assert([last[@"status"] isEqual:undo ? @"restored" : @"still there"]);
            else if (gone) assert([last[@"status"] isEqual:[step isEqual:@"outcome"] ? @"deleted" : @"gone"]);
            else {
                assert([last[@"status"] isEqual:@"trashed"]);
                assert([history.firstObject[@"trash"] isEqual:@"libdemo-1234567890abcdef 2.rlib"]);
                NSString *restore = [@"undo\n" stringByAppendingString:history.firstObject[@"trash"]];
                assert([apply(home, restore).firstObject[@"status"] isEqual:@"restored"]);
            }
            assert([[NSString stringWithContentsOfFile:mine encoding:NSUTF8StringEncoding error:NULL] isEqual:@"mine"]);
        }
    }
    puts("clean: 13 interrupted Trash, Delete Now and Undo transitions reconciled");
}

static NSString *const journal_name = @".keystack-storage-history.jsonl";

static NSString *trash_text(NSString *home, NSString *name) {
    NSString *path = [[home stringByAppendingString:@"/.Trash/"] stringByAppendingString:name];
    return [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL];
}

// A file keeps its name in Trash, a clash gets a number before
// the ending, nothing is overwritten, and history names the real entry.
static void name_tests(NSString *base) {
    NSString *home = test_home(base);
    NSDictionary *moved = apply(home, reviewed(home, @"trash")).firstObject;
    assert([moved[@"status"] isEqual:@"trashed"] && [moved[@"trash"] isEqual:sample.lastPathComponent]);
    assert([apply(home, [@"undo\n" stringByAppendingString:moved[@"trash"]]).firstObject[@"status"] isEqual:@"restored"]);
    NSString *trash = [home stringByAppendingString:@"/.Trash/"];
    for (NSString *name in @[sample.lastPathComponent, @"libdemo-1234567890abcdef 2.rlib"]) {
        assert([name writeToFile:[trash stringByAppendingString:name] atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
    }
    moved = apply(home, reviewed(home, @"trash")).firstObject;
    assert([moved[@"trash"] isEqual:@"libdemo-1234567890abcdef 3.rlib"]);
    assert([apply(home, [@"undo\n" stringByAppendingString:moved[@"trash"]]).firstObject[@"status"] isEqual:@"restored"]);
    clash_next = YES;
    NSArray *result = apply(home, reviewed(home, @"trash"));
    assert(!clash_next && result.count == 1 && [result.firstObject[@"status"] isEqual:@"trashed"]);
    assert([result.firstObject[@"trash"] isEqual:@"libdemo-1234567890abcdef 4.rlib"]);
    assert([trash_text(home, @"libdemo-1234567890abcdef 3.rlib") isEqual:@"clash"]);
    assert([trash_text(home, @"libdemo-1234567890abcdef 4.rlib") isEqual:@"!<arch>\nlib.rmeta"]);
    for (NSString *name in @[sample.lastPathComponent, @"libdemo-1234567890abcdef 2.rlib"]) assert([trash_text(home, name) isEqual:name]);
    NSArray *history = apply(home, @"history");
    assert([history[history.count - 2][@"status"] containsString:@"name taken"] && [history.lastObject isEqual:result.firstObject]);
    assert([apply(home, [@"undo\n" stringByAppendingString:result.firstObject[@"trash"]]).firstObject[@"status"] isEqual:@"restored"]);
    // Old generated names stay readable and restorable.
    NSString *proof = clean_inventory(home, [NSSet set]).firstObject;
    NSString *old = [@"Keystack-" stringByAppendingString:NSUUID.UUID.UUIDString];
    int fd = open([home stringByAppendingPathComponent:journal_name].fileSystemRepresentation, O_WRONLY | O_APPEND);
    assert(fd >= 0 && clean_append(fd, clean_begin(@"trash", proof, old)));
    close(fd);
    assert(!rename([home stringByAppendingPathComponent:sample].fileSystemRepresentation, [trash stringByAppendingString:old].fileSystemRepresentation));
    assert([apply(home, @"history").lastObject[@"status"] isEqual:@"trashed"]);
    assert([apply(home, [@"undo\n" stringByAppendingString:old]).firstObject[@"status"] isEqual:@"restored"]);
    // A full disk before the intent leaves the file where it was.
    NSArray *before = [NSFileManager.defaultManager contentsOfDirectoryAtPath:trash error:NULL];
    fail_write = 1;
    assert([apply(home, reviewed(home, @"trash")).firstObject[@"status"] containsString:@"free space"]);
    fail_write = 0;
    assert([NSFileManager.defaultManager fileExistsAtPath:[home stringByAppendingPathComponent:sample]]);
    assert([before isEqual:[NSFileManager.defaultManager contentsOfDirectoryAtPath:trash error:NULL]]);
    puts("clean: Trash names kept, numbered on clash, retried on a late clash, old names readable");
}
// Damaged UTF-8, foreign objects and incomplete writes affect only their lines.
static void damage_tests(NSString *base) {
    NSString *home = test_home(base);
    NSString *path = [home stringByAppendingPathComponent:journal_name];
    NSString *request = reviewed(home, @"trash");
    NSString *saved = apply(home, request).firstObject[@"trash"];
    NSData *good = [NSData dataWithContentsOfFile:path];
    NSMutableData *data = [good mutableCopy];
    const char bad[] = "{\"status\":7,\"path\":[]}\n\xff\n{}\n";
    [data appendBytes:bad length:sizeof bad - 1];
    [data appendData:[@"{\"method\":\"trash\",\"path\":\"Dev/demo\",\"status\":\"changed\",\"when\":2,\"trash\":\"\",\"identity\":\"\"}\n" dataUsingEncoding:NSUTF8StringEncoding]];
    [data appendBytes:"{\"when\":17" length:10];
    assert([data writeToFile:path atomically:NO]);
    NSArray *past = apply(home, @"history");
    assert(past.count == 3 && [past.lastObject[@"status"] containsString:@"damaged"]);
    assert([past[0][@"trash"] isEqual:saved] && [past[1][@"status"] isEqual:@"changed"]);
    assert(!past.lastObject[@"quarantine"] && [data isEqual:[NSData dataWithContentsOfFile:path]]);
    NSArray *undo = apply(home, [@"undo\n" stringByAppendingString:saved]);
    assert([undo.firstObject[@"status"] isEqual:@"restored"]);
    NSString *quarantine = [home stringByAppendingPathComponent:undo.lastObject[@"quarantine"]];
    NSMutableData *expected = [NSMutableData dataWithBytes:bad length:sizeof bad - 1];
    [expected appendBytes:"{\"when\":17" length:10];
    assert([expected isEqual:[NSData dataWithContentsOfFile:quarantine]]);
    request = reviewed(home, @"delete-final");
    NSData *before = [NSData dataWithContentsOfFile:path];
    for (fail_write = 1; fail_write <= 2; ++fail_write) {
        assert([apply(home, request).firstObject[@"status"] containsString:@"free space"]);
        assert([NSFileManager.defaultManager fileExistsAtPath:[home stringByAppendingPathComponent:sample]]);
        assert([before isEqual:[NSData dataWithContentsOfFile:path]]);
    }
    fail_write = 0;
    assert([apply(home, request).firstObject[@"status"] isEqual:@"deleted"]);
    puts("clean: damage quarantined byte-for-byte, Undo, ENOSPC and short write checked");
}

// Retain an old live receipt across two rotations.
static void rotation_tests(NSString *base) {
    NSString *home = test_home(base);
    NSString *saved = apply(home, reviewed(home, @"trash")).firstObject[@"trash"];
    NSString *path = [home stringByAppendingPathComponent:journal_name];
    NSString *line = @"{\"when\":1,\"method\":\"trash\",\"status\":\"changed\",\"path\":\"Dev/demo/target/debug/deps/libx-0123456789abcdef.rlib\",\"freeDelta\":0,\"trash\":\"\",\"identity\":\"\"}\n";
    NSMutableData *filler = [NSMutableData data];
    NSData *row = [line dataUsingEncoding:NSUTF8StringEncoding];
    while (filler.length <= CLEAN_ROTATION_BYTES) [filler appendData:row];
    for (int turn = 0; turn < 2; turn++) @autoreleasepool {
        int fd = open(path.fileSystemRepresentation, O_WRONLY | O_APPEND);
        assert(fd >= 0 && write(fd, filler.bytes, filler.length) == (ssize_t)filler.length);
        close(fd);
        NSArray *history = apply(home, @"history");
        assert([history.firstObject[@"trash"] isEqual:saved]);
        struct stat st;
        assert(!lstat(path.fileSystemRepresentation, &st) && st.st_size > CLEAN_ROTATION_BYTES);
        // A write, not history, starts maintenance. No such receipt exists.
        assert([apply(home, @"undo\nKeystack-absent").firstObject[@"status"] isEqual:@"unknown receipt"]);
        assert(!lstat(path.fileSystemRepresentation, &st) && st.st_size < CLEAN_ROTATION_BYTES && (st.st_mode & 0777) == 0600);
    }
    assert([apply(home, [@"undo\n" stringByAppendingString:saved]).firstObject[@"status"] isEqual:@"restored"]);
    puts("clean: oldest live Undo retained across two rotations");
}

// Stage an interrupted operation, then let another writer reuse one of its names.
static void replacement_tests(NSString *base) {
    for (NSNumber *moved in @[@NO, @YES]) {
        NSString *home = test_home(base);
        NSString *dest = [@"Keystack-" stringByAppendingString:NSUUID.UUID.UUIDString];
        NSString *path = [home stringByAppendingPathComponent:sample];
        NSString *trash = [[home stringByAppendingString:@"/.Trash"] stringByAppendingPathComponent:dest];
        int fd = open([home stringByAppendingPathComponent:journal_name].fileSystemRepresentation, O_WRONLY | O_CREAT, 0600);
        NSString *proof = clean_inventory(home, [NSSet set]).firstObject;
        assert(fd >= 0 && clean_append(fd, clean_begin(@"trash", proof, dest)));
        close(fd);
        if (moved.boolValue) assert(!rename(path.fileSystemRepresentation, trash.fileSystemRepresentation));
        NSString *target = moved.boolValue ? trash : path;
        assert([@"replacement" writeToFile:target atomically:YES encoding:NSUTF8StringEncoding error:NULL]);
        NSDictionary *row = apply(home, @"history").firstObject;
        assert([row[@"state"] isEqual:@"finished"] && [row[@"status"] containsString:@"replaced"]);
        assert([row[@"trash"] isEqual:@""]);
        assert([apply(home, [@"undo\n" stringByAppendingString:dest]).firstObject[@"status"] isEqual:@"unknown receipt"]);
        assert([[NSString stringWithContentsOfFile:target encoding:NSUTF8StringEncoding error:NULL] isEqual:@"replacement"]);
        assert(!unlink(target.fileSystemRepresentation));
        assert([row isEqual:apply(home, @"history").firstObject]);
    }
    puts("clean: replacements at either interrupted path left untouched, outcome final");
}

static void abandoned_tests(NSString *base) {
    NSString *home = test_home(base);
    NSString *request = reviewed(home, @"trash");
    NSString *path = [home stringByAppendingPathComponent:journal_name];
    int j = open(path.fileSystemRepresentation, O_CREAT | O_WRONLY, 0600);
    assert(j >= 0 && write(j, "damage", 6) == 6);
    close(j);
    NSString *prefix = [home stringByAppendingString:@"/.keystack-storage-new-"];
    NSString *(^fresh)(void) = ^{ return [prefix stringByAppendingString:NSUUID.UUID.UUIDString]; };
    NSString *orphan = fresh(), *shared = fresh(), *alias = fresh(), *otherMode = fresh();
    NSString *similar = [orphan stringByAppendingString:@".bak"];
    for (NSString *p in @[orphan, shared, similar, otherMode]) {
        int fd = open(p.fileSystemRepresentation, O_CREAT | O_WRONLY | O_EXCL, 0600);
        assert(fd >= 0);
        close(fd);
    }
    assert(!chmod(otherMode.fileSystemRepresentation, 0644));
    assert(!link(shared.fileSystemRepresentation, [home stringByAppendingString:@"/keep"].fileSystemRepresentation));
    assert(!symlink(path.fileSystemRepresentation, alias.fileSystemRepresentation));
    fail_replace = YES;
    for (int pass = 0; pass < 2; pass++) {
        assert([apply(home, request).lastObject[@"status"] containsString:@"free space"]);
        assert([[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL] isEqual:@"damage"]);
    }
    fail_replace = NO;
    assert([apply(home, request).firstObject[@"status"] isEqual:@"trashed"]);
    NSArray *names = [NSFileManager.defaultManager contentsOfDirectoryAtPath:home error:NULL];
    NSUInteger copies = 0;
    for (NSString *name in names) if ([name hasPrefix:@".keystack-storage-damaged-"]) ++copies;
    fprintf(stderr, "clean: quarantine copies %lu, orphan remains %d\n", (unsigned long)copies, [names containsObject:orphan.lastPathComponent]);
    assert(copies == 1 && ![names containsObject:orphan.lastPathComponent]);
    for (NSString *p in @[shared, similar, otherMode, alias]) assert([names containsObject:p.lastPathComponent]);
}

static void readonly_tests(NSString *base) {
    NSString *home = test_home(base);
    NSString *path = [home stringByAppendingPathComponent:journal_name];
    NSString *proof = clean_inventory(home, [NSSet set]).firstObject;
    NSString *dest = [@"Keystack-" stringByAppendingString:NSUUID.UUID.UUIDString];
    int fd = open(path.fileSystemRepresentation, O_RDWR | O_CREAT, 0600);
    assert(fd >= 0 && clean_append(fd, clean_begin(@"trash", proof, dest)));
    assert(write(fd, "torn", 4) == 4);
    NSData *before = [NSData dataWithContentsOfFile:path];
    NSSet *names = [NSSet setWithArray:[NSFileManager.defaultManager contentsOfDirectoryAtPath:home error:NULL]];
    NSArray *rows = apply(home, @"history");
    assert([rows.firstObject[@"status"] isEqual:@"still there"] && [rows.lastObject[@"status"] containsString:@"damaged"]);
    assert([before isEqual:[NSData dataWithContentsOfFile:path]]);
    assert([names isEqual:[NSSet setWithArray:[NSFileManager.defaultManager contentsOfDirectoryAtPath:home error:NULL]]]);
    assert(!flock(fd, LOCK_SH));
    assert([rows isEqual:apply(home, @"history")]);
    assert(!flock(fd, LOCK_EX));
    assert([apply(home, @"history").firstObject[@"status"] containsString:@"busy"]);
    close(fd);
    assert([apply(home, reviewed(home, @"trash")).firstObject[@"status"] isEqual:@"trashed"]);
    assert(![before isEqual:[NSData dataWithContentsOfFile:path]]);
    assert([apply(home, @"history").firstObject[@"status"] isEqual:@"still there"]);
    puts("clean: read-only history observes interrupted entries, shares locks and reports contention");
}
