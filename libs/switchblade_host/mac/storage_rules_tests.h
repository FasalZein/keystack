// Compile as Objective-C with Cocoa and ARC. Only temporary fixtures, never NSHomeDirectory.
#import "storage_rules_recovery_tests.h"
#import "storage_rules_sync_tests.h"

static void fixture(NSString *home, NSString *rel, NSString *data) {
    NSString *path = [home stringByAppendingPathComponent:rel];
    assert([NSFileManager.defaultManager createDirectoryAtPath:path.stringByDeletingLastPathComponent
                                  withIntermediateDirectories:YES attributes:nil error:NULL]);
    assert([data writeToFile:path atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
}


// Replay with a fixed stream. The oracle is the independent list made as the
// fixture is written, not the host's inventory or confirmation receipt.
static void random_homes(NSString *base) {
    uint32_t seed = 11437;
    for (unsigned j = 0; j < 32; j++) @autoreleasepool {
        NSString *home = [base stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        fixture(home, @"Dev/demo/Cargo.toml", @"[package]");
        fixture(home, @"Library/Caches/org.demo.app/letter.pdf", @"keep");
        fixture(home, @"Library/Caches/org.demo.app/report\n.cache", @"keep");
        fixture(home, @"Library/Caches/org.demo.app/рhoto.cache", @"keep");
        fixture(home, @"Dev/demo/target/debug/deps/secret.key", @"keep");
        fixture(home, @"Dev/demo/target/debug/deps/main.rs", @"keep");
        fixture(base, @"outside/escape.log", @"keep");
        NSString *logs = [home stringByAppendingString:@"/Library/Logs"];
        assert(!mkdir(logs.fileSystemRepresentation, 0700));
        assert(!symlink([base stringByAppendingString:@"/outside"].fileSystemRepresentation,
                        [logs stringByAppendingString:@"/org.fake.app"].fileSystemRepresentation));
        assert(!mkdir([home stringByAppendingString:@"/.Trash"].fileSystemRepresentation, 0700));
        NSMutableSet *expected = [NSMutableSet set];
        NSMutableArray *all = [NSMutableArray array];
        for (unsigned k = 0; k < 7; k++) {
            seed = 1664525u * seed + 1013904223u;
            NSString *rel = [NSString stringWithFormat:@"Dev/demo/target/debug/deps/libdemo-%016x.rlib", seed];
            fixture(home, rel, @"!<arch>\nlib.rmeta");
            [all addObject:rel];
            if ((seed >> 24) & 1) [expected addObject:rel];
        }
        // Only registry downloads are independently removable. Shared stores,
        // symbols and the VM are informational, even in a forged request.
        NSArray *stores = @[
            @".npm/_cacache",
            @"Library/pnpm/store",
            @".bun/install/cache",
            @"Library/Caches/pip",
            @".cache/uv",
            @"Library/Caches/go-build",
            @"go/pkg/mod",
            @".gradle/caches/modules-2",
            @"Library/Caches/CocoaPods",
            @"Library/Developer/Xcode/iOS DeviceSupport",
        ];
        for (NSString *dir in stores) fixture(home, [dir stringByAppendingString:@"/sample"], @"keep");
        NSString *vm = @"Library/Containers/com.docker.docker/Data/vms/0/data/Docker.raw";
        fixture(home, vm, @"keep");
        NSString *crate = [NSString stringWithFormat:@".cargo/registry/cache/index.crates.io-0123456789abcdef/demo-1.0.%u.crate", seed];
        fixture(home, crate, @"");
        const unsigned char header[24] = { 0x1f, 0x8b, 0x08 };
        NSData *gzip = [NSData dataWithBytes:header length:sizeof header];
        assert([gzip writeToFile:[home stringByAppendingPathComponent:crate] atomically:NO]);
        fixture(home, @".cargo/registry/cache/index.crates.io-0123456789abcdef/letter-1.0.1.crate", @"keep");
        NSString *bid = [NSString stringWithFormat:@"org.demo.app%u", seed];
        NSString *cache = [@"Library/Caches/" stringByAppendingString:bid];
        fixture(home, [cache stringByAppendingString:@"/safe.cache"], @"keep");
        fixture(home, [cache stringByAppendingString:@"-helper/safe.cache"], @"keep");
        fixture(home, [@"Library/Logs/" stringByAppendingFormat:@"%@/safe.log", bid], @"keep");
        int root = open(home.fileSystemRepresentation, O_RDONLY | O_DIRECTORY);
        struct stat rootStat;
        assert(root >= 0 && !fstat(root, &rootStat));
        NSArray *related = clean_related(root, rootStat.st_dev, bid);
        assert(related.count == 2 && [related containsObject:cache]);
        assert(!clean_related(root, rootStat.st_dev, @"Demo").count);
        close(root);
        NSString *installer = [NSString stringWithFormat:@"Downloads/Demo-%u.pkg", seed];
        fixture(home, installer, @"xar!demo");
        // Trash already holds the same names: a long one (255 bytes), a
        // clashing one in odd homes, and non-ASCII names that are never listed.
        NSString *stem = [@"" stringByPaddingToLength:251 withString:[NSString stringWithFormat:@"Long-%u-", seed] startingAtIndex:0];
        NSString *longer = [NSString stringWithFormat:@"Downloads/%@.pkg", stem];
        assert(strlen(longer.lastPathComponent.fileSystemRepresentation) == NAME_MAX);
        fixture(home, longer, @"xar!long");
        NSString *accent = [NSString stringWithFormat:@"Downloads/Démo-%u.pkg", seed];
        fixture(home, accent, @"xar!keep");
        NSMutableArray *occupants = [NSMutableArray arrayWithObjects:longer.lastPathComponent, accent.lastPathComponent, nil];
        if (j % 2) [occupants addObject:installer.lastPathComponent];
        for (NSString *name in occupants) fixture(home, [@".Trash" stringByAppendingPathComponent:name], @"mine");
        NSArray *rows = clean_inventory(home, [NSSet setWithObjects:bid, [bid stringByAppendingString:@"-helper"], nil]);
        assert(rows.count == all.count + stores.count + 4);
        [all addObject:longer];
        [all addObject:installer];
        [all addObject:crate];
        [all addObject:vm];
        [all addObjectsFromArray:stores];
        NSMutableArray *request = [NSMutableArray arrayWithObject:j % 3 ? @"trash" : @"delete-final"];
        for (NSString *proof in rows) {
            NSString *path = [proof componentsSeparatedByString:@"\t"].lastObject;
            assert([all containsObject:path]);
            if ([expected containsObject:path] || [stores containsObject:path] || [path isEqual:vm] || [path isEqual:crate] || [path isEqual:installer] || [path isEqual:longer]) [request addObject:proof];
        }
        [request addObject:@"cargo\t1\t1\t1\t1\t1\t1\t1\t1\t1\t../outside/escape.log"];
        if (j % 4 == 0) {
            fixture(home, @"Dev/demo/Cargo.toml", @"");
            [expected removeAllObjects];
        } else if (j % 4 == 1) {
            fixture(home, all[0], @"changed");
            [expected removeObject:all[0]];
        } else if (j % 4 == 2) {
            NSString *dir = [home stringByAppendingString:@"/Dev/demo/target"];
            assert(!rename(dir.fileSystemRepresentation, [dir stringByAppendingString:@"-old"].fileSystemRepresentation));
            assert(!symlink([base stringByAppendingString:@"/outside"].fileSystemRepresentation, dir.fileSystemRepresentation));
            [expected removeAllObjects];
        }
        if (j % 3) [expected addObject:crate];
        if (j % 3) [expected addObject:longer];
        if (j % 5 == 0) fixture(home, installer, @"replacement");
        else if (j % 3) [expected addObject:installer];
        NSArray *result = clean_apply(home, [request componentsJoinedByString:@"\n"], [NSSet set]);
        assert(result.count == request.count - 1);
        for (NSDictionary *receipt in result) {
            NSString *outcome = [expected containsObject:receipt[@"path"]] ? (j % 3 ? @"trashed" : @"deleted") : @"changed";
            if ([stores containsObject:receipt[@"path"]]) outcome = @"changed";
            if (!(j % 3) && ([crate isEqual:receipt[@"path"]] || [longer isEqual:receipt[@"path"]] ||
                (j % 5 && [installer isEqual:receipt[@"path"]]))) outcome = @"protected";
            assert([receipt[@"status"] isEqual:outcome]);
            if (![outcome isEqual:@"trashed"]) continue;
            NSString *name = receipt[@"trash"], *own = [receipt[@"path"] lastPathComponent];
            NSString *taken = [own isEqual:longer.lastPathComponent] || (j % 2 && [own isEqual:installer.lastPathComponent]) ?
                [[own substringToIndex:own.length - ([own isEqual:longer.lastPathComponent] ? 6 : 4)] stringByAppendingString:@" 2.pkg"] : own;
            assert([name isEqual:taken] && strlen(name.fileSystemRepresentation) <= NAME_MAX);
            assert([NSFileManager.defaultManager fileExistsAtPath:[[home stringByAppendingString:@"/.Trash"] stringByAppendingPathComponent:name]]);
        }
        for (NSString *rel in all) {
            NSString *path = j % 4 == 2 ? [rel stringByReplacingOccurrencesOfString:@"/target/" withString:@"/target-old/"] : rel;
            assert([NSFileManager.defaultManager fileExistsAtPath:[home stringByAppendingPathComponent:path]] == ![expected containsObject:rel]);
        }
        for (NSString *rel in @[@"Library/Caches/org.demo.app/letter.pdf", @"Library/Caches/org.demo.app/report\n.cache",
                                @"Library/Caches/org.demo.app/рhoto.cache", @"../outside/escape.log"]) {
            NSString *path = [home stringByAppendingPathComponent:rel];
            assert([[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL] isEqual:@"keep"]);
        }
        for (NSString *name in occupants) assert([trash_text(home, name) isEqual:@"mine"]);
        assert([[NSString stringWithContentsOfFile:[home stringByAppendingPathComponent:accent] encoding:NSUTF8StringEncoding error:NULL] isEqual:@"xar!keep"]);
    }
    puts("clean: 32 generated homes matched independent before-lists");
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc == 4) return crash_child(argv);
        char dir[PATH_MAX];
        assert(realpath(getenv("PI_SCRATCH"), dir));
        NSString *home = [[NSString stringWithUTF8String:dir] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        fixture(home, @"Dev/demo/target/debug/deps/libdemo-1234567890abcdef.rlib", @"!<arch>\nlib.rmeta");
        fixture(home, @"Library/Logs/org.demo.tool/session.log", @"demo");
        fixture(home, @"Downloads/Setup.pkg", @"xar!contents");
        fixture(home, @"Downloads/photo.pkg", @"photo");
        NSArray *rows = clean_inventory(home, [NSSet set]);
        if (!rows) perror("open temporary home");
        if (rows.count != 2) fprintf(stderr, "rows: %zu\n", (size_t)rows.count);
        assert(rows.count == 2);
        fixture(home, @"Dev/demo/Cargo.toml", @"[package]");
        rows = clean_inventory(home, [NSSet setWithObject:@"org.demo.tool"]);
        assert(rows.count == 2 && [[rows componentsJoinedByString:@"\n"] containsString:@"libdemo-"]);
        NSString *proof = nil;
        for (NSString *row in rows) if ([row hasPrefix:@"cargo\t"]) proof = row;
        assert(proof);
        NSString *trash = [home stringByAppendingString:@"/.Trash"];
        assert(!mkdir(trash.fileSystemRepresentation, 0700));
        NSString *request = [@"trash\n" stringByAppendingString:proof];
        assert(clean_apply(home, @"history", [NSSet set]).count == 0);
        NSArray *moved = clean_apply(home, request, [NSSet set]);
        assert([moved.firstObject[@"status"] isEqual:@"trashed"]);
        NSString *saved = [trash stringByAppendingPathComponent:moved.firstObject[@"trash"]];
        assert([NSFileManager.defaultManager fileExistsAtPath:saved]);
        assert([clean_apply(home, request, [NSSet set]).firstObject[@"status"] isEqual:@"changed"]);
        NSArray *history = clean_apply(home, @"history", [NSSet set]);
        assert(history.count == 2 && [history.firstObject isEqual:moved.firstObject]);
        struct stat journal;
        assert(!lstat([home stringByAppendingString:@"/.keystack-storage-history.jsonl"].fileSystemRepresentation, &journal));
        assert((journal.st_mode & 0777) == 0600);
        NSString *undo = [@"undo\n" stringByAppendingString:moved.firstObject[@"trash"]];
        assert([clean_apply(home, undo, [NSSet set]).firstObject[@"status"] isEqual:@"restored"]);
        assert([clean_apply(home, undo, [NSSet set]).firstObject[@"status"] isEqual:@"changed"]);
        fixture(home, @"One.app/Contents/Info.plist", @"plist");
        fixture(home, @"One.app/Contents/MacOS/One", @"exe");
        fixture(home, @"notes.txt", @"keep");
        for (NSString *name in @[@"One.zip", @"Mixed.zip"]) {
            NSTask *zip = [NSTask new];
            zip.executableURL = [NSURL fileURLWithPath:@"/usr/bin/zip"];
            zip.currentDirectoryURL = [NSURL fileURLWithPath:home];
            zip.environment = @{};
            zip.arguments = [name isEqual:@"One.zip"] ? @[@"-Xq0r", @"Downloads/One.zip", @"One.app"] :
                @[@"-Xq0r", @"Downloads/Mixed.zip", @"One.app", @"notes.txt"];
            assert([zip launchAndReturnError:NULL]);
            [zip waitUntilExit];
            assert(!zip.terminationStatus);
        }
        NSString *scan = [clean_inventory(home, [NSSet set]) componentsJoinedByString:@"\n"];
        assert([scan containsString:@"Downloads/One.zip"] && ![scan containsString:@"Mixed.zip"]);
        // Neither a file held open nor a changed hard-link count is safe.
        NSString *cargo = [home stringByAppendingString:@"/Dev/demo/target/debug/deps/libdemo-1234567890abcdef.rlib"];
        int opened = open(cargo.fileSystemRepresentation, O_RDONLY | O_NOFOLLOW);
        assert(opened >= 0);
        for (NSString *row in clean_inventory(home, [NSSet set])) if ([row hasPrefix:@"cargo\t"]) proof = row;
        NSString *fresh = [@"trash\n" stringByAppendingString:proof];
        assert([clean_apply(home, fresh, [NSSet set]).firstObject[@"status"] isEqual:@"open or synced"]);
        close(opened);
        assert(!link(cargo.fileSystemRepresentation, [home stringByAppendingString:@"/copy"].fileSystemRepresentation));
        assert([clean_apply(home, fresh, [NSSet set]).firstObject[@"status"] isEqual:@"changed"]);
        fixture(home, @"Dev/demo/package.json", @"{}");
        fixture(home, @"Dev/demo/node_modules/.cache/webpack/dev/0.pack", @"wpc\001data");
        fixture(home, @"Dev/demo/node_modules/.cache/webpack/dev/1.pack", @"wpc letter");
        fixture(home, @"Dev/demo/target/debug/deps/libwrong-0123456789abcdef.rlib", @"!<arch>\nnot Rust!");
        NSString *extra = [clean_inventory(home, [NSSet set]) componentsJoinedByString:@"\n"];
        assert([extra containsString:@"0.pack"] && ![extra containsString:@"1.pack"] && ![extra containsString:@"libwrong"]);
        readonly_tests(home);
        abandoned_tests(home);
        replacement_tests(home);
        sync_tests(home);
        space_tests(home);
        rotation_tests(home);
        damage_tests(home);
        crash_tests(home);
        name_tests(home);
        generated_homes = YES;
        random_homes(home);
        generated_homes = NO;
        assert([NSFileManager.defaultManager removeItemAtPath:home error:NULL]);
        puts("clean: manifest and installer evidence checked");
    }
}
