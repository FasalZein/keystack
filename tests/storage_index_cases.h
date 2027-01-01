
// Launch the same linked service in a fresh process (no splice or session token).
// Its last result must reflect writes under an unchanged directory timestamp.
static void check_restart(const char *program, NSString *base, const char *path, uint64_t expected) {
    NSString *index = [base stringByAppendingPathComponent:@"share/storage-v1.index"];
    struct stat meta;
    assert(lstat(index.fileSystemRepresentation, &meta) == 0 && S_ISREG(meta.st_mode));
    assert((meta.st_mode & 0777) == 0600 && meta.st_size > 80);
    for (NSString *mode in @[@"saved", @"damaged"]) {
        if ([mode isEqualToString:@"damaged"]) {
            NSString *share = index.stringByDeletingLastPathComponent;
            for (NSString *file in [NSFileManager.defaultManager contentsOfDirectoryAtPath:share error:nil]) {
                int fd = open([share stringByAppendingPathComponent:file].fileSystemRepresentation, O_WRONLY | O_NOFOLLOW);
                assert(fd >= 0 && pwrite(fd, "BAD!", 4, 0) == 4 && close(fd) == 0);
            }
        }
        NSTask *task = [NSTask new];
        task.executableURL = [NSURL fileURLWithPath:[NSString stringWithUTF8String:program]];
        task.arguments = @[[NSString stringWithUTF8String:path], [@(expected) stringValue], mode];
        assert([task launchAndReturnError:nil]);
        [task waitUntilExit];
        assert(task.terminationStatus == 0);
    }
    assert(switchblade_mac_storage_scan(1, NULL, 0, 1) != 0);
    assert(lstat(index.fileSystemRepresentation, &meta) < 0 && errno == ENOENT);
    assert([NSFileManager.defaultManager contentsOfDirectoryAtPath:index.stringByDeletingLastPathComponent error:nil].count == 0);
}
// The second lookup projects only the direct entries of a counted folder.
// A changed grandchild must not force another recursive descent, but an
// explicit rescan must observe in-place writes even if every directory is old.
static void check_folder_index(NSString *base, NSFileManager *fm, const char *program) {
    NSString *disk = [base stringByAppendingPathComponent:@"index-root"];
    NSString *root = [disk stringByAppendingPathComponent:@"Users/alice"];
    NSString *child = [root stringByAppendingPathComponent:@"child"];
    NSString *sub = [child stringByAppendingPathComponent:@"sub"];
    assert([fm createDirectoryAtPath:sub withIntermediateDirectories:YES attributes:nil error:nil]);
    NSString *file = [sub stringByAppendingPathComponent:@"growing.bin"];
    int out = open(file.fileSystemRepresentation, O_CREAT|O_EXCL|O_WRONLY, 0600);
    char data[16384];
    arc4random_buf(data, sizeof(data));
    assert(out >= 0 && write(out, data, sizeof(data)) == sizeof(data));
    const char *rp = root.fileSystemRepresentation, *cp = child.fileSystemRepresentation;
    (void)result(switchblade_mac_storage_scan(1, (const uint8_t *)rp, strlen(rp), 1));
    // Reusing Home inside Disk must not discard the descendant table.
    const char *dp = disk.fileSystemRepresentation;
    (void)result(switchblade_mac_storage_scan(1, (const uint8_t *)dp, strlen(dp), 0));
    // An explicit Rescan of another tree must leave both the ancestor's and
    // the spliced descendant's original measurements available across launches.
    NSString *other = [base stringByAppendingPathComponent:@"unrelated"];
    assert([fm createDirectoryAtPath:other withIntermediateDirectories:YES attributes:nil error:nil]);
    const char *op = other.fileSystemRepresentation;
    (void)result(switchblade_mac_storage_scan(1, (const uint8_t *)op, strlen(op), 1));
    struct stat orig, after, dir, before_dir;
    assert(fstat(out, &orig) == 0 && lstat(sub.fileSystemRepresentation, &before_dir) == 0);
    assert(write(out, data, sizeof(data)) == sizeof(data));
    assert(fstat(out, &after) == 0 && close(out) == 0 && after.st_blocks > orig.st_blocks);
    assert(lstat(sub.fileSystemRepresentation, &dir) == 0 && before_dir.st_mtime == dir.st_mtime && before_dir.st_mtimespec.tv_nsec == dir.st_mtimespec.tv_nsec);
    NSString *cached = result(switchblade_mac_storage_scan(1, (const uint8_t *)cp, strlen(cp), 0));
    uint64_t prior = (uint64_t)(dir.st_blocks + orig.st_blocks) * 512;
    assert(([cached containsString:[NSString stringWithFormat:@"\tdone\t%llu\t2\t0\t", prior]]));
    assert(([cached containsString:[NSString stringWithFormat:@"row\t%llu\t1\tsub", prior]]));
    uint64_t current = (uint64_t)(dir.st_blocks + after.st_blocks) * 512;
    check_restart(program, base, cp, current);
    NSString *fresh = result(switchblade_mac_storage_scan(1, (const uint8_t *)cp, strlen(cp), 1));
    assert(([fresh containsString:[NSString stringWithFormat:@"\tdone\t%llu\t2\t0\t", current]]));
}
