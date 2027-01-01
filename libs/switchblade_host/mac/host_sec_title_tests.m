// Included by host_sec_tests.m after host_sec_catalog_tests.m: a cached app title follows its files.
static void test_catalog_title_invalidation(NSString *tmp_root) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSString *root = [tmp_root stringByAppendingPathComponent:@"TitleInvalidation"];
    NSString *emptyCore = [root stringByAppendingPathComponent:@"CoreServices"];
    NSString *apps = [root stringByAppendingPathComponent:@"Applications"];
    NSString *cache = [root stringByAppendingPathComponent:@"catalog.tsv"];
    const char *cacheC = cache.fileSystemRepresentation;
    SEC_CHECK([fm createDirectoryAtPath:emptyCore withIntermediateDirectories:YES attributes:nil error:nil]);
    SEC_CHECK([fm createDirectoryAtPath:apps withIntermediateDirectories:YES attributes:nil error:nil]);

    // Malformed cached localization dependency tokens must fail closed to a cache miss.
    uint64_t badFp = 0;
    SEC_CHECK(!sb_app_loc_deps_fingerprint(apps, true, @"../escape", &badFp));
    SEC_CHECK(!sb_app_loc_deps_fingerprint(apps, true, @"en/sub", &badFp));
    SEC_CHECK(!sb_app_loc_deps_fingerprint(apps, true, @".hidden", &badFp));
    SEC_CHECK(!sb_app_loc_deps_fingerprint(apps, true, @"en|", &badFp));

    void (^writePlist)(NSString *, NSDictionary *, BOOL) = ^(NSString *appPath, NSDictionary *plist, BOOL atomic) {
        NSString *contents = [appPath stringByAppendingPathComponent:@"Contents"];
        SEC_CHECK([fm createDirectoryAtPath:contents withIntermediateDirectories:YES attributes:nil error:nil]);
        SEC_CHECK([plist writeToFile:[contents stringByAppendingPathComponent:@"Info.plist"] atomically:atomic]);
    };

    // Unchanged sibling verifies warm-scan cache hits when another app is invalidated.
    NSString *steady = [apps stringByAppendingPathComponent:@"Steady.app"];
    writePlist(steady, @{@"CFBundleIdentifier": @"com.example.steady", @"CFBundleName": @"Steady"}, YES);

    // Symlink target sits outside Applications so renaming the link leaves canonical metadata intact.
    NSString *target = [root stringByAppendingPathComponent:@"Target.app"];
    writePlist(target, @{@"CFBundleIdentifier": @"com.example.target", @"CFBundleName": @"Target"}, YES);
    NSString *linkAlpha = [apps stringByAppendingPathComponent:@"Alpha.app"];
    NSString *linkBeta = [apps stringByAppendingPathComponent:@"Beta.app"];
    SEC_CHECK([fm createSymbolicLinkAtPath:linkAlpha withDestinationPath:@"../Target.app" error:nil]);

    // App with an existing en.lproj/InfoPlist.strings file.
    NSString *local = [apps stringByAppendingPathComponent:@"Local.app"];
    writePlist(local, @{@"CFBundleIdentifier": @"com.example.local", @"CFBundleName": @"Local"}, YES);
    NSString *localEn = [local stringByAppendingPathComponent:@"Contents/Resources/en.lproj"];
    SEC_CHECK([fm createDirectoryAtPath:localEn withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *localStrings = [localEn stringByAppendingPathComponent:@"InfoPlist.strings"];
    SEC_CHECK([@"\"CFBundleDisplayName\" = \"Start\";\n"
               writeToFile:localStrings atomically:YES encoding:NSUTF8StringEncoding error:nil]);

    // App with an InfoPlist.loctable file (for in-place edits that keep Resources mtime unchanged).
    NSString *table = [apps stringByAppendingPathComponent:@"Table.app"];
    writePlist(table, @{@"CFBundleIdentifier": @"com.example.table", @"CFBundleName": @"Table"}, YES);
    NSString *tableRes = [table stringByAppendingPathComponent:@"Contents/Resources"];
    SEC_CHECK([fm createDirectoryAtPath:tableRes withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *tableLt = [tableRes stringByAppendingPathComponent:@"InfoPlist.loctable"];
    SEC_CHECK([(@{@"en": @{@"CFBundleDisplayName": @"One"}}) writeToFile:tableLt atomically:YES]);

    // App with an initially empty en.lproj folder whose InfoPlist.strings appears later.
    NSString *late = [apps stringByAppendingPathComponent:@"Late.app"];
    writePlist(late, @{@"CFBundleIdentifier": @"com.example.late", @"CFBundleName": @"Late"}, YES);
    NSString *lateEn = [late stringByAppendingPathComponent:@"Contents/Resources/en.lproj"];
    SEC_CHECK([fm createDirectoryAtPath:lateEn withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *lateStrings = [lateEn stringByAppendingPathComponent:@"InfoPlist.strings"];

    NSArray *roots = @[@[apps, @3]];
    NSString *(^scan)(uint64_t, uint32_t *) = ^(uint64_t ignoreCache, uint32_t *changed) {
        uint8_t buf[16384];
        *changed = 0;
        uint64_t n = scan_app_roots_for_langs(emptyCore, roots, nil, NO, @[@"en"],
                                              (const uint8_t *)cacheC, strlen(cacheC), ignoreCache,
                                              buf, sizeof(buf), test_catalog_count_changed, changed);
        return [[NSString alloc] initWithBytes:buf length:n encoding:NSUTF8StringEncoding];
    };

    // Cold scan populates all 5 rows; immediate rescan hits the cache for every app.
    for (int pass = 0; pass < 2; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(0, &changed);
        SEC_CHECK(changed == (pass == 0 ? 5u : 0u));
        SEC_CHECK([test_catalog_find_row(tsv, linkAlpha)[4] isEqualToString:@"Alpha"]);
        SEC_CHECK([test_catalog_find_row(tsv, linkAlpha)[5] isEqualToString:@"Target"]);
        SEC_CHECK([test_catalog_find_row(tsv, local)[4] isEqualToString:@"Start"]);
        SEC_CHECK([test_catalog_find_row(tsv, local)[5] isEqualToString:@"Local"]);
        SEC_CHECK([test_catalog_find_row(tsv, table)[4] isEqualToString:@"One"]);
        SEC_CHECK([test_catalog_find_row(tsv, late)[4] isEqualToString:@"Late"]);
    }

    // 1. Renaming a symlink updates the launch path and title while preserving the identifier.
    SEC_CHECK([fm moveItemAtPath:linkAlpha toPath:linkBeta error:nil]);
    for (int pass = 0; pass < 3; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(pass == 1 ? 1u : 0u, &changed);
        SEC_CHECK(changed == (pass == 0 ? 1u : 0u));
        SEC_CHECK(test_catalog_find_row(tsv, linkAlpha) == nil);
        NSArray<NSString *> *row = test_catalog_find_row(tsv, linkBeta);
        SEC_CHECK([row[3] isEqualToString:@"com.example.target"]);
        SEC_CHECK([row[4] isEqualToString:@"Beta"]);
        SEC_CHECK([row[5] isEqualToString:@"Target"]);
    }

    // 2. Same-length in-place overwrite of en.lproj/InfoPlist.strings refreshes only Local.app.
    SEC_CHECK([@"\"CFBundleDisplayName\" = \"After\";\n"
               writeToFile:localStrings atomically:NO encoding:NSUTF8StringEncoding error:nil]);
    for (int pass = 0; pass < 3; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(pass == 1 ? 1u : 0u, &changed);
        SEC_CHECK(changed == (pass == 0 ? 1u : 0u));
        NSArray<NSString *> *row = test_catalog_find_row(tsv, local);
        SEC_CHECK([row[3] isEqualToString:@"com.example.local"]);
        SEC_CHECK([row[4] isEqualToString:@"After"]);
        SEC_CHECK([row[5] isEqualToString:@"Local"]);
    }

    // 3. Same-length in-place overwrite of InfoPlist.loctable refreshes only Table.app.
    SEC_CHECK([(@{@"en": @{@"CFBundleDisplayName": @"Two"}}) writeToFile:tableLt atomically:NO]);
    for (int pass = 0; pass < 2; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(0, &changed);
        SEC_CHECK(changed == (pass == 0 ? 1u : 0u));
        NSArray<NSString *> *row = test_catalog_find_row(tsv, table);
        SEC_CHECK([row[4] isEqualToString:@"Two"]);
        SEC_CHECK([row[5] isEqualToString:@"Table"]);
    }

    // 4. Adding InfoPlist.strings inside an existing empty en.lproj refreshes only Late.app.
    SEC_CHECK([@"\"CFBundleDisplayName\" = \"Arrived\";\n"
               writeToFile:lateStrings atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    for (int pass = 0; pass < 2; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(0, &changed);
        SEC_CHECK(changed == (pass == 0 ? 1u : 0u));
        NSArray<NSString *> *row = test_catalog_find_row(tsv, late);
        SEC_CHECK([row[4] isEqualToString:@"Arrived"]);
        SEC_CHECK([row[5] isEqualToString:@"Late"]);
    }

    // 5. In-place Info.plist edit refreshes only Steady.app.
    writePlist(steady, @{
        @"CFBundleIdentifier": @"com.example.steady",
        @"CFBundleName": @"Steady",
        @"CFBundleDisplayName": @"Steady Pro",
    }, NO);
    for (int pass = 0; pass < 2; pass++) {
        uint32_t changed = 0;
        NSString *tsv = scan(0, &changed);
        SEC_CHECK(changed == (pass == 0 ? 1u : 0u));
        NSArray<NSString *> *row = test_catalog_find_row(tsv, steady);
        SEC_CHECK([row[4] isEqualToString:@"Steady"]);
        SEC_CHECK([row[5] isEqualToString:@"Steady Pro"]);
    }
}
