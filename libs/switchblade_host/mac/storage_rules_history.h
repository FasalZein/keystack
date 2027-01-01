#pragma once
#import "storage_rules_journal.h"

static NSNumber *clean_free(int fd) {
    struct statfs info;
    if (fstatfs(fd, &info)) return nil;
    return @(info.f_bavail * (uint64_t)info.f_bsize);
}

// Restore a single receipt only. The Trash name is the one recorded, the original
// destination must still be vacant and its parents must exist without links.
static NSString *clean_restore(NSString *home, int root, dev_t dev, NSDictionary *receipt) {
    NSString *saved = receipt[@"trash"], *proof = receipt[@"identity"], *relative = receipt[@"path"];
    if (!clean_valid_location(receipt)) return @"invalid receipt";
    NSString *dir = relative.stringByDeletingLastPathComponent;
    int to = clean_dir(root, dir, dev);
    int trash = clean_dir(root, @".Trash", dev);
    NSString *status = @"changed";
    if (to >= 0 && trash >= 0 && clean_same_location(to, [home stringByAppendingPathComponent:dir]) &&
        clean_same_location(trash, [home stringByAppendingString:@"/.Trash"]) && clean_matches(trash, saved, dev, proof)) {
        status = renameatx_np(trash, saved.fileSystemRepresentation, to, relative.lastPathComponent.fileSystemRepresentation,
                              RENAME_EXCL) ? @"original occupied or unavailable" : @"restored";
    }
    if (to >= 0) close(to);
    if (trash >= 0) close(trash);
    return status;
}

static NSArray *clean_apply(NSString *home, NSString *request, NSSet *running) {
    NSArray *parts = [request componentsSeparatedByString:@"\n"];
    NSString *op = parts.firstObject;
    BOOL history = [op isEqual:@"history"];
    BOOL final = [op isEqual:@"delete-final"];
    BOOL undo = [op isEqual:@"undo"] && parts.count == 2;
    if (!(history || undo || final || [op isEqual:@"trash"]) || parts.count > 513 || (!history && parts.count < 2)) return nil;
    int root = open(home.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC);
    if (root < 0) return nil;
    struct stat base;
    if (fstat(root, &base) || !clean_local(base, base.st_dev) || !clean_same_location(root, home)) { close(root); return nil; }
    int journal = clean_journal(root, base.st_dev, !history);
    if (journal < 0) {
        int error = errno;
        close(root);
        if (error == EBUSY) return @[@{@"status": @"Storage history is busy. Try again."}];
        return history && error == ENOENT ? @[] : nil;
    }
    BOOL writable = YES;
    NSMutableArray *warnings = [NSMutableArray array];
    NSArray *past = clean_past(&journal, root, base.st_dev, !history, &writable, warnings);
    NSDictionary *failure = @{@"status": @"Cannot write storage history. Check free space and permissions. Stopped."};
    if (history || !past || !writable) {
        close(journal);
        close(root);
        if (!writable) [warnings addObject:failure];
        return history ? [past arrayByAddingObjectsFromArray:warnings] : (past ? warnings : nil);
    }
    NSArray *scan = undo ? @[] : clean_collect(home, running, NO);
    if (!scan) { close(journal); close(root); return nil; }
    NSSet *fresh = [NSSet setWithArray:scan];
    NSMutableArray *results = [NSMutableArray array];
    for (NSUInteger i = 1; i < parts.count; i++) {
        NSDictionary *row = nil;
        if (undo && [parts[i] length]) {
            for (NSDictionary *item in past) {
                if ([parts[i] isEqual:item[@"trash"]] && clean_valid_location(item) &&
                    ![item[@"state"] isEqual:CleanStarted]) row = item;
            }
        }
        NSString *proof = undo ? (row[@"identity"] ?: @"") : parts[i];
        BOOL eligible = undo ? row != nil : [fresh containsObject:proof];
        NSString *leaf = [proof componentsSeparatedByString:@"\t"].lastObject.lastPathComponent;
        NSDictionary *entry = nil;
        NSString *saved = @"", *post = @"";
        NSString *status = undo ? @"unknown receipt" : @"changed";
        NSNumber *before = eligible && final ? clean_free(root) : nil;
        // History holds the real Trash name before each move. A name taken
        // between choosing and moving closes that attempt and tries another.
        for (unsigned attempt = 0; attempt < 8; attempt++) {
            NSString *dest = undo ? parts[i] : eligible ? clean_trash_name(root, base.st_dev, leaf) : @"";
            entry = clean_begin(op, proof, dest);
            if (!eligible) break;
            if (!clean_append(journal, entry)) { entry = nil; break; }
            if (undo) status = clean_restore(home, root, base.st_dev, row);
            else status = clean_move(home, root, base.st_dev, proof, final, dest, &saved, &post);
            if (![status isEqual:CleanNameTaken] || attempt == 7) break;
            if (!clean_append(journal, clean_finish(entry, @"Trash name taken. Tried another name.", @"", @"", nil))) {
                entry = nil;
                break;
            }
        }
        if (eligible && !entry) {
            [results addObject:failure];
            break;
        }
        NSNumber *after = [status isEqual:@"deleted"] ? clean_free(root) : nil;
        NSNumber *delta = before && after ? @(after.longLongValue - before.longLongValue) : nil;
        NSDictionary *receipt = clean_finish(entry, status, saved, post, delta);
        [results addObject:receipt];
        if (!clean_append(journal, receipt)) {
            [results addObject:failure];
            break;
        }
    }
    close(journal);
    close(root);
    return [results arrayByAddingObjectsFromArray:warnings];
}
