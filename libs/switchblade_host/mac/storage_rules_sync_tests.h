// Enrollment can happen after review and above or below a project.
static void sync_tests(NSString *base) {
    // A settings directory is not evidence that the containing home is a share.
    NSString *configured = test_home(base);
    NSString *request = reviewed(configured, @"trash");
    for (NSString *name in @[@".dropbox", @".resilio", @".GoogleDrive", @".gdrive", @".drivefs", @".onedrive",
                             @".icloud", @".icloud-drive", @".nextcloudsync.log", @".owncloudsync.log", @".sync"]) {
        assert(!mkdir([configured stringByAppendingPathComponent:name].fileSystemRepresentation, 0700));
    }
    assert([reviewed(configured, @"trash") isEqual:request]);
    NSString *saved = apply(configured, request).firstObject[@"trash"];
    assert([apply(configured, [@"undo\n" stringByAppendingString:saved]).firstObject[@"status"] isEqual:@"restored"]);
    for (NSString *rootMarker in @[@".stfolder", @".dropbox.cache", @".sync/ID"]) {
        NSString *home = test_home(base);
        if ([rootMarker isEqual:@".sync/ID"]) {
            assert(!mkdir([home stringByAppendingString:@"/.sync"].fileSystemRepresentation, 0700));
            assert([@"id" writeToFile:[home stringByAppendingPathComponent:rootMarker] atomically:NO encoding:NSUTF8StringEncoding error:NULL]);
        } else assert(!mkdir([home stringByAppendingPathComponent:rootMarker].fileSystemRepresentation, 0700));
        assert(!clean_inventory(home, [NSSet set]).count);
    }
    NSArray *markers = @[@".stfolder", @".stignore", @".dropbox", @".dropbox.cache", @".sync", @".resilio",
                         @".nextcloudsync.log", @".GoogleDrive", @".onedrive", @".icloud"];
    NSArray *parents = @[@"Dev", @"Dev/demo", @"Dev/demo/target", @"Dev/demo/target/debug/deps"];
    for (NSUInteger i = 0; i < markers.count; ++i) @autoreleasepool {
        NSString *home = test_home(base);
        NSString *request = reviewed(home, @"delete-final");
        NSString *dir = [home stringByAppendingPathComponent:parents[i % parents.count]];
        assert(!mkdir([dir stringByAppendingPathComponent:markers[i]].fileSystemRepresentation, 0700));
        assert([apply(home, request).firstObject[@"status"] isEqual:@"changed"]);
        assert(!clean_inventory(home, [NSSet set]).count);
        assert([NSFileManager.defaultManager fileExistsAtPath:[home stringByAppendingPathComponent:sample]]);
    }
    for (NSString *name in @[@"Syncthing", @"Resilio", @"iCloud Drive", @"OneDrive - Demo", @"Dropbox", @"GoogleDrive", @"Google Drive"]) {
        NSString *home = test_home(base);
        assert([NSFileManager.defaultManager moveItemAtPath:[home stringByAppendingString:@"/Dev/demo"]
            toPath:[[home stringByAppendingString:@"/Dev/"] stringByAppendingString:name] error:NULL]);
        assert(!clean_inventory(home, [NSSet set]).count);
    }
    puts("clean: sync roots, markers and stale plans protected");
}

static void space_tests(NSString *base) {
    NSString *home = test_home(base);
    NSDictionary *moved = apply(home, reviewed(home, @"trash")).firstObject;
    assert([moved[@"status"] isEqual:@"trashed"] && moved[@"freeDelta"] == NSNull.null);
    assert([moved[@"allocatedBytes"] isKindOfClass:NSNumber.class]);
    assert([apply(home, [@"undo\n" stringByAppendingString:moved[@"trash"]]).firstObject[@"status"] isEqual:@"restored"]);
    NSDictionary *deleted = apply(home, reviewed(home, @"delete-final")).firstObject;
    assert([deleted[@"status"] isEqual:@"deleted"] && [deleted[@"volumeFreeChangeBytes"] isKindOfClass:NSNumber.class]);
    assert([deleted[@"allocatedBytes"] isEqual:moved[@"allocatedBytes"]]);
    puts("clean: volume measurement separated from item allocation; no freed bytes claimed for Trash");
}
