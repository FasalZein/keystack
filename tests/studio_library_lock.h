#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

static void test_library_lock(void) {
    NSURL *root = temp_dir();
    NSURL *config = [root URLByAppendingPathComponent:@"config"];
    NSURL *locks = [root URLByAppendingPathComponent:@"cache/locks"];
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSURL *dir in @[config, locks])
        CHECK([fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil], "fixture directory");
    NSDictionary *files = @{@"snippets.tsv": @"SWITCHBLADE_SNIPPETS_V1\n;a\tA\t\tone\n",
                            @"snippets.studio.json": @"{\"version\":1,\"tags\":{}}"};
    for (NSString *name in files) {
        NSURL *target = [root URLByAppendingPathComponent:name];
        CHECK([files[name] writeToURL:target atomically:NO encoding:NSUTF8StringEncoding error:nil], "fixture");
        CHECK([fm createSymbolicLinkAtURL:[config URLByAppendingPathComponent:name] withDestinationURL:target error:nil], "link");
    }
    SBLibStore *store = [[SBLibStore alloc] initWithConfigDir:config demo:NO];
    store.snippets.firstObject.content = @"two";
    store.snippets.firstObject.tags = @[@"demo"];
    for (NSString *name in files) {
        NSURL *lock = [locks URLByAppendingPathComponent:[name stringByAppendingString:@".commit.lock"]];
        int fd = open(lock.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
        CHECK(fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB), "take launcher lock");
        CHECK([store save] == SBLibSaveFailed, "save refused while launcher owns lock");
        close(fd);
        for (NSString *key in files) {
            NSData *disk = [NSData dataWithContentsOfURL:[config URLByAppendingPathComponent:key]];
            CHECK([disk isEqual:[files[key] dataUsingEncoding:NSUTF8StringEncoding]], "neither file changed");
        }
    }
    CHECK([store save] == SBLibSaveOK, "retry");
    for (NSString *key in files) {
        NSURL *target = [root URLByAppendingPathComponent:key];
        CHECK(mode_of(target) == 0600 && [fm destinationOfSymbolicLinkAtPath:[config URLByAppendingPathComponent:key].path error:nil], "link intact, target private");
    }
    SBLibStore *fresh = [[SBLibStore alloc] initWithConfigDir:root demo:NO];
    CHECK([fresh.snippets.firstObject.content isEqual:@"two"] && [fresh.snippets.firstObject.tags isEqual:@[@"demo"]], "targets have retried edits");
    [fm removeItemAtURL:root error:nil];
}
