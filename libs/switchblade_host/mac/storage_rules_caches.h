#pragma once

// Size hints only. Avoid following links, mounting or opening files, and
// cap work even for a very large dependency tree. These roots never grant
// authority to move a directory or to run a tool's global clean command.
static uint64_t clean_sample(int fd, dev_t dev, unsigned depth, unsigned *remaining) {
    DIR *dir = fdopendir(fd);
    if (!dir) { close(fd); return 0; }
    uint64_t bytes = 0;
    struct dirent *entry;
    while (*remaining && (entry = readdir(dir))) {
        --*remaining;
        if (entry->d_name[0] == '.') continue;
        struct stat st;
        if (fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) || !clean_local(st, dev)) continue;
        if (S_ISREG(st.st_mode)) bytes += st.st_blocks * 512ULL;
        else if (depth && !clean_provider([NSString stringWithUTF8String:entry->d_name])) {
            int child = openat(fd, entry->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (child < 0) continue;
            struct stat current;
            if (fstat(child, &current) || !clean_local(current, dev) || current.st_ino != st.st_ino || clean_sync_marker(child)) {
                close(child);
                continue;
            }
            bytes += clean_sample(child, dev, depth - 1, remaining);
        }
    }
    closedir(dir);
    return bytes;
}

static void clean_stores(int root, dev_t dev, NSSet *running, NSMutableArray *rows) {
    NSDictionary *stores = @{
        @".npm/_cacache": @"store-npm",
        @"Library/pnpm/store": @"store-pnpm",
        @".bun/install/cache": @"store-bun",
        @"Library/Caches/pip": @"store-pip",
        @".cache/uv": @"store-uv",
        @"Library/Caches/go-build": @"store-go-build",
        @"go/pkg/mod": @"store-go-mod",
        @".gradle/caches/modules-2": @"store-gradle",
        @"Library/Caches/CocoaPods": @"store-pods",
        @"Library/Developer/Xcode/iOS DeviceSupport": @"store-symbols",
    };
    for (NSString *dir in stores) {
        if ([stores[dir] isEqual:@"store-symbols"] && [running containsObject:@"com.apple.dt.xcode"]) continue;
        int fd = clean_dir(root, dir, dev);
        if (fd < 0) continue;
        struct stat st;
        if (fstat(fd, &st)) { close(fd); continue; }
        unsigned remaining = 40000;
        uint64_t bytes = clean_sample(fd, dev, 16, &remaining);
        [rows addObject:clean_record(stores[dir], st, dir, bytes)];
    }
    NSString *vm = @"Library/Containers/com.docker.docker/Data/vms/0/data/Docker.raw";
    int parent = clean_dir(root, vm.stringByDeletingLastPathComponent, dev);
    if (parent < 0) return;
    struct stat st;
    if (!fstatat(parent, "Docker.raw", &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) && clean_local(st, dev)) {
        [rows addObject:clean_record(@"docker", st, vm, st.st_blocks * 512ULL)];
    }
    close(parent);
}
