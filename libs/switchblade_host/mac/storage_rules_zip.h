// PKWARE APPNOTE 4.3.7, 4.3.12 and 4.3.16. A deliberately small, read-only
// ZIP subset: no extraction, encryption, split archives, alternate names,
// comments, data descriptors, Zip64, links or gaps between local entries.
#pragma once
#include <libkern/OSByteOrder.h>

static BOOL clean_zip_layout(int fd, off_t length) {
    uint8_t end[22];
    if (length < 22 || length > 512 * 1024 * 1024 || pread(fd, end, sizeof end, length - 22) != sizeof end ||
        memcmp(end, "PK\005\006", 4) || OSReadLittleInt32(end, 4) || OSReadLittleInt16(end, 20)) return NO;
    unsigned count = OSReadLittleInt16(end, 10);
    off_t cursor = OSReadLittleInt32(end, 16), limit = length - 22, next = 0, localEnd = cursor;
    if (!count || count > 4096 || count != OSReadLittleInt16(end, 8) || cursor + OSReadLittleInt32(end, 12) != limit) return NO;
    NSString *app = nil;
    BOOL plist = NO, executable = NO;
    NSMutableSet *seen = [NSMutableSet set];
    for (unsigned i = 0; i < count; i++) @autoreleasepool {
        uint8_t entry[46], local[30];
        if (cursor + 46 > limit || pread(fd, entry, 46, cursor) != 46 || memcmp(entry, "PK\001\002", 4) ||
            OSReadLittleInt32(entry, 42) != next || next + 30 > localEnd ||
            pread(fd, local, 30, next) != 30 || memcmp(local, "PK\003\004", 4) || memcmp(entry + 6, local + 4, 24)) return NO;
        unsigned size = OSReadLittleInt16(entry, 28), method = OSReadLittleInt16(entry, 10);
        unsigned mode = OSReadLittleInt16(entry, 40) & S_IFMT;
        if (!size || size > 1024 || (mode && mode != S_IFREG && mode != S_IFDIR) ||
            (OSReadLittleInt16(entry, 8) & ~0x0800) || (method != 0 && method != 8) ||
            OSReadLittleInt32(entry, 30) || OSReadLittleInt16(entry, 34) || OSReadLittleInt16(local, 28)) return NO;
        char name[1024], other[1024];
        if (cursor + 46 + size > limit || next + 30 + size > localEnd ||
            pread(fd, name, size, cursor + 46) != size || pread(fd, other, size, next + 30) != size || memcmp(name, other, size)) return NO;
        cursor += 46 + size;
        next += 30 + size + (off_t)OSReadLittleInt32(entry, 20);
        if (next > localEnd) return NO;
        NSString *path = [[NSString alloc] initWithBytes:name length:size encoding:NSASCIIStringEncoding];
        if (!path || [seen containsObject:path.lowercaseString]) return NO;
        [seen addObject:path.lowercaseString];
        BOOL isDir = [path hasSuffix:@"/"];
        if (isDir) path = [path substringToIndex:path.length - 1];
        NSArray *parts = [path componentsSeparatedByString:@"/"];
        for (NSString *part in parts) if (!clean_component(part)) return NO;
        NSString *top = parts.firstObject;
        if (count == 1 && parts.count == 1 && !isDir && ([top hasSuffix:@".pkg"] || [top hasSuffix:@".xip"])) {
            return cursor == limit && next == localEnd && OSReadLittleInt32(entry, 24) > 0;
        }
        if (![top hasSuffix:@".app"] || (app && ![top isEqual:app]) || (parts.count == 1 && !isDir)) return NO;
        app = top;
        if (parts.count >= 2 && ![parts[1] isEqual:@"Contents"]) return NO;
        if (isDir || !OSReadLittleInt32(entry, 24)) continue;
        if (parts.count == 3 && [parts[2] isEqual:@"Info.plist"]) plist = YES;
        if (parts.count == 4 && [parts[2] isEqual:@"MacOS"]) executable = YES;
    }
    return plist && executable && cursor == limit && next == localEnd;
}

static BOOL clean_zip(int parent, NSString *name, struct stat expected) {
    int fd = openat(parent, name.fileSystemRepresentation, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return NO;
    struct stat st;
    BOOL ok = !fstat(fd, &st) && st.st_dev == expected.st_dev && st.st_ino == expected.st_ino &&
        S_ISREG(st.st_mode) && clean_zip_layout(fd, st.st_size);
    close(fd);
    return ok;
}
