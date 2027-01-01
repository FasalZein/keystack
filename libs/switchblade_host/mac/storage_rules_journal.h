#pragma once
#import "storage_rules_entry.h"
#include <sys/file.h>

#ifndef CLEAN_ROTATION_BYTES
#define CLEAN_ROTATION_BYTES (8 * 1024 * 1024)
#endif
static NSString *const clean_temp_prefix = @".keystack-storage-new-";
static NSString *const clean_damage_prefix = @".keystack-storage-damaged-";
static const char clean_log[] = ".keystack-storage-history.jsonl";

// One private journal per home. Never chmod a caller-supplied file, follow
// a symlink or truncate a previous run's evidence. Serialize whole batches.
static int clean_journal(int root, dev_t dev, BOOL write) {
    int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (write ? O_RDWR | O_APPEND | O_CREAT : O_RDONLY);
    // A reader may be racing a rotation. Retry the *name*, not a retired
    // inode. Bound the wait so a stuck writer cannot hang a CLI invocation.
    for (int attempt = 0; attempt < (write ? 1 : 21); ++attempt) {
        if (attempt) usleep(10000);
        int fd = openat(root, clean_log, flags, 0600);
        if (fd < 0) return -1;
        struct stat st, current;
        if (fstat(fd, &st) || !S_ISREG(st.st_mode) || !clean_local(st, dev) || (st.st_mode & 07777) != 0600) {
            close(fd);
            errno = EPERM;
            return -1;
        }
        if (!flock(fd, (write ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
            if (!fstatat(root, clean_log, &current, AT_SYMLINK_NOFOLLOW) &&
                current.st_ino == st.st_ino && current.st_dev == st.st_dev) return fd;
        } else if (errno != EWOULDBLOCK && errno != EINTR) {
            close(fd);
            errno = EPERM;
            return -1;
        }
        close(fd);
    }
    errno = EBUSY;
    return -1;
}

static NSData *clean_line(NSDictionary *receipt) {
    NSData *json = [NSJSONSerialization dataWithJSONObject:receipt options:0 error:NULL];
    if (!json.length) return nil;
    NSMutableData *line = [json mutableCopy];
    [line appendBytes:"\n" length:1];
    return line;
}

static BOOL clean_append(int fd, NSDictionary *receipt) {
    NSData *line = clean_line(receipt);
    off_t start = lseek(fd, 0, SEEK_END);
    if (!line || start < 0) return NO;
    if (write(fd, line.bytes, line.length) != (ssize_t)line.length) {
        // A crash before rollback is handled just like any other torn tail.
        (void)ftruncate(fd, start);
        return NO;
    }
    return !fsync(fd);
}

// Keep the lock on the old inode until its replacement is locked, durable
// and visible. Openers of a retired inode must fail the identity check above.
static BOOL clean_replace(int root, int *journal, NSArray *rows) {
    NSString *tmp = [clean_temp_prefix stringByAppendingString:NSUUID.UUID.UUIDString];
    int fd = openat(root, tmp.fileSystemRepresentation, O_CREAT | O_EXCL | O_RDWR | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) return NO;
    BOOL ok = !flock(fd, LOCK_EX | LOCK_NB);
    for (NSDictionary *row in rows) @autoreleasepool {
        NSData *line = clean_line(row);
        if (!ok || !line || write(fd, line.bytes, line.length) != (ssize_t)line.length) { ok = NO; break; }
    }
    if (!ok || fsync(fd) || renameat(root, tmp.fileSystemRepresentation, root, clean_log)) {
        close(fd);
        unlinkat(root, tmp.fileSystemRepresentation, 0);
        return NO;
    }
    close(*journal);
    *journal = fd;
    return YES;
}

// Serialized by the current journal's exclusive lock. Never remove a
// prefix match, another user's file, a link or anything with wider access.
static NSString *clean_sweep(int root, dev_t dev, NSData *damaged) {
    int list = openat(root, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (list < 0) return nil;
    DIR *dir = fdopendir(list);
    if (!dir) { close(list); return nil; }
    NSString *copy = nil;
    struct dirent *e;
    while ((e = readdir(dir))) @autoreleasepool {
        if (strncmp(e->d_name, ".keystack-storage-", 18)) continue;
        NSString *name = [NSString stringWithUTF8String:e->d_name];
        BOOL temp = [name hasPrefix:clean_temp_prefix];
        NSString *prefix = temp ? clean_temp_prefix : clean_damage_prefix;
        if (!temp && (!damaged.length || copy || ![name hasPrefix:prefix])) continue;
        NSString *suffix = [name substringFromIndex:prefix.length];
        if (suffix.length != 36 || ![[[NSUUID alloc] initWithUUIDString:suffix].UUIDString isEqual:suffix]) continue;
        struct stat st;
        if (fstatat(root, e->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode) ||
            !clean_local(st, dev) || (st.st_mode & 07777) != 0600) continue;
        if (temp) {
            unlinkat(root, e->d_name, 0);
        } else if (st.st_size == (off_t)damaged.length) {
            int fd = openat(root, e->d_name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
            if (fd < 0) continue;
            struct stat current;
            NSMutableData *saved = [NSMutableData dataWithLength:damaged.length];
            if (!fstat(fd, &current) && current.st_dev == dev && current.st_ino == st.st_ino &&
                pread(fd, saved.mutableBytes, saved.length, 0) == (ssize_t)saved.length && [saved isEqual:damaged]) copy = name;
            close(fd);
        }
    }
    closedir(dir);
    return copy;
}

static NSString *clean_quarantine(int root, NSData *damaged) {
    NSString *name = [clean_damage_prefix stringByAppendingString:NSUUID.UUID.UUIDString];
    NSString *tmp = [clean_temp_prefix stringByAppendingString:NSUUID.UUID.UUIDString];
    int fd = openat(root, tmp.fileSystemRepresentation, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return nil;
    BOOL ok = write(fd, damaged.bytes, damaged.length) == (ssize_t)damaged.length && !fsync(fd) &&
              !renameatx_np(root, tmp.fileSystemRepresentation, root, name.fileSystemRepresentation, RENAME_EXCL);
    close(fd);
    if (!ok) unlinkat(root, tmp.fileSystemRepresentation, 0);
    return ok ? name : nil;
}

static BOOL clean_valid_entry(NSDictionary *item) {
    if (![item isKindOfClass:NSDictionary.class] || ![item[@"when"] isKindOfClass:NSNumber.class] ||
        ![@[@"undo", @"trash", @"delete-final"] containsObject:item[@"method"]] ||
        ![item[@"path"] isKindOfClass:NSString.class] || ![item[@"trash"] isKindOfClass:NSString.class]) return NO;
    if (item[@"id"] || item[@"state"]) {
        if (![item[@"id"] isKindOfClass:NSString.class] || ![[NSUUID alloc] initWithUUIDString:item[@"id"]]) return NO;
        if ([item[@"state"] isEqual:CleanStarted]) return clean_valid_location(item);
        if (![item[@"state"] isEqual:CleanFinished]) return NO;
    }
    if (![item[@"status"] isKindOfClass:NSString.class] || ![item[@"status"] length]) return NO;
    if ([item[@"trash"] length] && ![item[@"status"] isEqual:@"changed, check Trash"]) return clean_valid_location(item);
    return !item[@"identity"] || [item[@"identity"] isKindOfClass:NSString.class];
}

// The rotation threshold is soft: live Undo records outrank the size
// target. Missing access to Trash is not evidence that a file is gone.
static NSArray *clean_rotate(int root, dev_t dev, NSArray *rows) {
    const NSUInteger recent = 512;
    if (rows.count <= recent) return rows;
    int trash = clean_dir(root, @".Trash", dev);
    NSMutableArray *keep = [NSMutableArray array];
    for (NSUInteger i = 0; i < rows.count; ++i) {
        NSDictionary *row = rows[i];
        if (i >= rows.count - recent || [row[@"state"] isEqual:CleanStarted]) {
            [keep addObject:row];
            continue;
        }
        NSString *name = row[@"trash"];
        if (!clean_component(name)) continue;
        struct stat st;
        if (trash < 0 || !fstatat(trash, name.fileSystemRepresentation, &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT)
            [keep addObject:row];
    }
    if (trash >= 0) close(trash);
    return keep;
}

// Replay is observational. Only an exclusive writer publishes the resolved
// receipts or performs maintenance, before its own operation starts.
static NSArray *clean_past(int *journal, int root, dev_t dev, BOOL maintain, BOOL *writable, NSMutableArray *warnings) {
    struct stat st;
    if (fstat(*journal, &st) || st.st_size < 0) return nil;
    NSMutableData *data = [NSMutableData dataWithLength:(NSUInteger)st.st_size];
    if (pread(*journal, data.mutableBytes, data.length, 0) != st.st_size) return nil;
    NSMutableData *damaged = [NSMutableData data];
    NSMutableArray *rows = [NSMutableArray array];
    NSMutableDictionary *pending = [NSMutableDictionary dictionary];
    const uint8_t *start = data.bytes;
    for (NSUInteger offset = 0; offset < data.length;) @autoreleasepool {
        const uint8_t *line = start + offset;
        const uint8_t *end = memchr(line, '\n', data.length - offset);
        NSUInteger len = end ? (NSUInteger)(end - line) + 1 : data.length - offset;
        offset += len;
        NSData *bytes = [NSData dataWithBytes:line length:len];
        NSDictionary *item = end ? [NSJSONSerialization JSONObjectWithData:bytes options:0 error:NULL] : nil;
        if (!clean_valid_entry(item)) { [damaged appendData:bytes]; continue; }
        if ([item[@"freeDelta"] isKindOfClass:NSNumber.class] && !item[@"volumeFreeChangeBytes"]) {
            NSMutableDictionary *legacy = [item mutableCopy];
            legacy[@"freeDeltaNote"] = @"Legacy estimate: whole-volume change, negative values recorded as zero.";
            item = legacy;
        }
        NSString *key = item[@"id"];
        NSNumber *slot = key ? pending[key] : nil;
        if (slot && (![item[@"state"] isEqual:CleanFinished] ||
            ![rows[slot.unsignedIntegerValue][@"path"] isEqual:item[@"path"]] ||
            ![rows[slot.unsignedIntegerValue][@"method"] isEqual:item[@"method"]])) {
            [damaged appendData:bytes];
            continue;
        }
        if (slot) {
            rows[slot.unsignedIntegerValue] = item;
            [pending removeObjectForKey:key];
        } else {
            if (key && [item[@"state"] isEqual:CleanStarted]) pending[key] = @(rows.count);
            [rows addObject:item];
        }
    }
    NSString *prior = maintain ? clean_sweep(root, dev, damaged) : nil;
    if (!maintain && damaged.length) {
        [warnings addObject:@{@"status": @"Skipped damaged storage history lines. They remain in the journal until the next write."}];
    } else if (damaged.length) {
        NSString *name = prior ?: clean_quarantine(root, damaged);
        *writable = name != nil;
        if (name) [warnings addObject:@{@"status": @"Set damaged storage history lines aside.", @"quarantine": name}];
        else [warnings addObject:@{@"status": @"Skipped damaged lines. Cannot save them separately; original history retained."}];
    }
    BOOL rotate = maintain && st.st_size >= CLEAN_ROTATION_BYTES;
    BOOL rewrite = maintain && (rotate || damaged.length);
    for (NSNumber *index in pending.allValues) {
        NSUInteger i = index.unsignedIntegerValue;
        NSDictionary *resolved = clean_recover(root, dev, rows[i]);
        if (resolved) {
            rows[i] = resolved;
            if (maintain && *writable && !rewrite && !clean_append(*journal, resolved)) *writable = NO;
        } else {
            NSMutableDictionary *open = [rows[i] mutableCopy];
            open[@"status"] = @"Interrupted. Cannot verify the original or Trash yet.";
            rows[i] = open;
        }
    }
    NSArray *retained = rotate ? clean_rotate(root, dev, rows) : rows;
    if (rewrite && *writable) *writable = clean_replace(root, journal, retained);
    return retained;
}
