#pragma once
#import "storage_rules_history.h"

// Share Uninstall's bundle validation and bounded measurement. Its app review
// remains separate: never treat a .app or its Application Support as a cache.
static void clean_apps(NSString *home, NSSet *running, NSMutableArray *rows) {
    int root = open(home.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW_ANY);
    if (root < 0) return;
    struct stat st;
    if (!fstat(root, &st) && clean_local(st, st.st_dev)) {
        uninstall_ensure_init();
        NSMutableSet *installed = [NSMutableSet set];
        clean_each(root, st.st_dev, @"Applications", ^(int fd, NSString *name, struct stat app) {
            (void)fd;
            if (![name hasSuffix:@".app"] || !S_ISDIR(app.st_mode)) return;
            NSString *relative = [@"Applications" stringByAppendingPathComponent:name];
            NSString *path = [home stringByAppendingPathComponent:relative];
            if (!uninstall_is_removable_app_path(path)) return;
            NSString *bundle = uninstall_bundle_id(path);
            if (!bundle) return;
            [installed addObject:bundle.lowercaseString];
            if ([running containsObject:bundle.lowercaseString]) return;
            uint64_t bytes = uninstall_path_size_bytes_limited(path, UNINSTALL_SIZE_MAX_ENT, UNINSTALL_SIZE_MAX_NS, NULL);
            NSMutableArray *record = [NSMutableArray arrayWithObjects:clean_record(@"app", app, relative, bytes), bundle, nil];
            if (!uninstall_shared(path, bundle)) [record addObjectsFromArray:clean_related(root, st.st_dev, bundle)];
            [rows addObject:[record componentsJoinedByString:@"\t"]];
        });
        // No registered app is not by itself proof. Require matching sandbox
        // metadata too. The container and all settings are out of scope.
        NSMutableSet *seen = [NSMutableSet set];
        __block unsigned checked = 0;
        clean_each(root, st.st_dev, @"Library/Containers", ^(int parent, NSString *name, struct stat container) {
            (void)parent;
            if (!S_ISDIR(container.st_mode) || name.length != 36 || ![[NSUUID alloc] initWithUUIDString:name] ||
                ++checked > UNINSTALL_MAX_UUID_CONTAINERS) return;
            NSString *relative = [@"Library/Containers" stringByAppendingPathComponent:name];
            int folder = clean_dir(root, relative, st.st_dev);
            if (folder < 0) return;
            struct stat info;
            BOOL safe = !fstatat(folder, ".com.apple.containermanagerd.metadata.plist", &info, AT_SYMLINK_NOFOLLOW) &&
                S_ISREG(info.st_mode) && clean_local(info, st.st_dev) && info.st_size <= UNINSTALL_MAX_CONTAINER_META;
            close(folder);
            if (!safe) return;
            NSString *path = [home stringByAppendingPathComponent:relative];
            NSString *meta = [path stringByAppendingPathComponent:@".com.apple.containermanagerd.metadata.plist"];
            NSString *bid = uninstall_plist(meta)[@"MCMMetadataIdentifier"];
            if (!uninstall_container_matches_id(path, name, bid) || [installed containsObject:bid.lowercaseString] ||
                [running containsObject:bid.lowercaseString] || [seen containsObject:bid.lowercaseString] ||
                [NSWorkspace.sharedWorkspace URLsForApplicationsWithBundleIdentifier:bid].count) return;
            NSArray *matches = clean_related(root, st.st_dev, bid);
            if (!matches.count) return;
            [seen addObject:bid.lowercaseString];
            for (NSString *dir in matches) {
                int fd = clean_dir(root, dir, st.st_dev);
                if (fd < 0) continue;
                struct stat item;
                if (fstat(fd, &item)) { close(fd); continue; }
                unsigned remaining = 40000;
                uint64_t bytes = clean_sample(fd, st.st_dev, 16, &remaining);
                [rows addObject:clean_record(@"store-orphan", item, dir, bytes)];
            }
        });
    }
    close(root);
}

static NSData *clean_dispatch(NSString *home, NSString *request) {
    if (![home hasPrefix:@"/"] || home.length < 2 || !request.length) return nil;
    NSMutableSet *running = [NSMutableSet set];
    for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications) {
        NSString *bid = app.bundleIdentifier.lowercaseString;
        if (bid.length) [running addObject:bid];
    }
    if ([@[@"scan", @"clean", @"leftovers", @"installers", @"apps"] containsObject:request]) {
        NSMutableArray *rows = [request isEqual:@"apps"] ? [NSMutableArray array] : [clean_inventory(home, running) mutableCopy];
        if (!rows) return nil;
        if ([request isEqual:@"apps"] || [request isEqual:@"scan"]) clean_apps(home, running, rows);
        return [[[rows componentsJoinedByString:@"\n"] stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    }
    if ([request isEqual:@"review"]) {
        NSArray *rows = clean_collect(home, running, NO);
        return [[[rows componentsJoinedByString:@"\n"] stringByAppendingString:@"\n"] dataUsingEncoding:NSUTF8StringEncoding];
    }
    // Internal adapter only. Never forward a socket body or argv string here.
    // The public CLI cannot dispatch even the old confirmed verbs.
    NSString *command = request;
    if ([request hasPrefix:@"panel:trash\n"]) command = [request substringFromIndex:6];
    else if (![request isEqual:@"history"]) return nil;
    NSArray *results = clean_apply(home, command, running);
    return results ? [NSJSONSerialization dataWithJSONObject:results options:0 error:NULL] : nil;
}
