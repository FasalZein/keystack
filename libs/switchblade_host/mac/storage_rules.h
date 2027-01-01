// macOS facts for Storage. Never infer ownership from an app's display name.
#pragma once
#import <Cocoa/Cocoa.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static BOOL clean_local(struct stat st, dev_t dev) {
    return st.st_dev == dev && st.st_uid == getuid() &&
        !(st.st_flags & (SF_FIRMLINK | SF_RESTRICTED | SF_DATALESS)) &&
        (S_ISDIR(st.st_mode) || (S_ISREG(st.st_mode) && st.st_nlink == 1));
}

// Only printable ASCII names enter a review record. In particular no alternate
// separator, hidden directional control or case/Unicode-normalized look-alike.
static BOOL clean_component(NSString *s) {
    if (!s.length || [s hasPrefix:@"."] || [s hasPrefix:@" "] || [s hasSuffix:@" "]) return NO;
    for (NSUInteger i = 0; i < s.length; i++) {
        unichar ch = [s characterAtIndex:i];
        if (ch < ' ' || ch > '~' || ch == '/' || ch == ':' || ch == '\\') return NO;
    }
    return YES;
}

// A sync root can be anywhere along a fixed scan path. Look for provider
// names and enrollment markers without following links, including in HOME.
// At HOME, only documented sync roots count. Dropbox also stores its
// settings in ~/.dropbox/info.json. Resilio's share identity is .sync/ID.
// https://docs.syncthing.net/users/faq.html
// https://help.dropbox.com/delete-restore/cache-folder
// https://help.resilio.com/hc/en-us/articles/205450225
static BOOL clean_home_synced(int root) {
    struct stat st;
    for (NSString *name in @[@".stfolder", @".dropbox.cache"]) {
        if (!fstatat(root, name.fileSystemRepresentation, &st, AT_SYMLINK_NOFOLLOW)) {
            if (S_ISDIR(st.st_mode)) return YES;
        } else if (errno != ENOENT) return YES;
    }
    int sync = openat(root, ".sync", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (sync < 0) return errno != ENOENT && errno != ENOTDIR;
    BOOL share = !fstatat(sync, "ID", &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT;
    close(sync);
    return share;
}

static BOOL clean_sync_marker(int fd) {
    static const char *const markers[] = {
        ".stfolder", ".stignore", ".dropbox", ".dropbox.cache", ".sync", ".resilio",
        ".nextcloudsync.log", ".owncloudsync.log", ".GoogleDrive", ".gdrive", ".drivefs",
        ".onedrive", ".icloud", ".icloud-drive"
    };
    for (size_t i = 0; i < sizeof markers / sizeof *markers; ++i) {
        struct stat st;
        if (!fstatat(fd, markers[i], &st, AT_SYMLINK_NOFOLLOW) || errno != ENOENT) return YES;
    }
    return NO;
}

static BOOL clean_provider(NSString *name) {
    NSString *low = name.lowercaseString;
    for (NSString *provider in @[@"dropbox", @"icloud", @"onedrive", @"google drive", @"googledrive", @"resilio", @"sync"]) {
        if ([low containsString:provider]) return YES;
    }
    return [low isEqual:@"box"] || [low hasPrefix:@"box "];
}

static int clean_dir(int root, NSString *relative, dev_t dev) {
    if (clean_home_synced(root)) return -1;
    int fd = dup(root);
    for (NSString *part in [relative componentsSeparatedByString:@"/"]) {
        if (fd < 0) return -1;
        int next = openat(fd, part.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(fd);
        if (next < 0) return -1;
        struct stat st;
        if (fstat(next, &st) || !clean_local(st, dev) || clean_provider(part) || clean_sync_marker(next)) {
            close(next);
            return -1;
        }
        fd = next;
    }
    return fd;
}

// Never recurse across the home. Each expansion consumes one level of a
// fixed layout below; unexpected files aren't part of a folder selection.
typedef void (^CleanVisit)(int parent, NSString *name, struct stat st);
static void clean_each(int root, dev_t dev, NSString *rel, CleanVisit visit) {
    int fd = clean_dir(root, rel, dev);
    if (fd < 0) return;
    DIR *dir = fdopendir(fd);
    if (!dir) { close(fd); return; }
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        @autoreleasepool {
            NSString *name = [NSString stringWithUTF8String:entry->d_name];
            struct stat st;
            if (clean_component(name) && !fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) && clean_local(st, dev)) {
                visit(fd, name, st);
            }
        }
    }
    closedir(dir);
}

static BOOL clean_magic(int parent, NSString *name, off_t offset, const char *magic) {
    if (offset < 0) return NO;
    int fd = openat(parent, name.fileSystemRepresentation, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return NO;
    char buf[16];
    size_t n = strlen(magic);
    struct stat st;
    BOOL ok = n <= sizeof buf && !fstat(fd, &st) && S_ISREG(st.st_mode) &&
        pread(fd, buf, n, offset) == (ssize_t)n && !memcmp(buf, magic, n);
    close(fd);
    return ok;
}

// A Rust rlib is an ar archive containing compiler metadata, not any ar
// archive renamed to .rlib. Limit reads to the beginning of the archive.
static BOOL clean_rlib(int parent, NSString *name, struct stat expected) {
    if ([name rangeOfString:@"^lib[A-Za-z0-9_]+-[0-9a-f]{16}\\.rlib$" options:NSRegularExpressionSearch].location != 0) return NO;
    int fd = openat(parent, name.fileSystemRepresentation, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return NO;
    struct stat st;
    char data[4096];
    ssize_t n = -1;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && clean_local(st, expected.st_dev) && st.st_ino == expected.st_ino) {
        n = pread(fd, data, sizeof data, 0);
    }
    close(fd);
    return n >= 17 && !memcmp(data, "!<arch>\n", 8) && memmem(data + 8, (size_t)n - 8, "lib.rmeta", 9);
}

static NSString *clean_record(NSString *kind, struct stat st, NSString *path, uint64_t bytes) {
    return [@[kind, @(st.st_dev), @(st.st_ino), @(st.st_uid), @(st.st_mode), @(st.st_ctimespec.tv_sec),
              @(st.st_ctimespec.tv_nsec), @(st.st_mtimespec.tv_sec), @(st.st_mtimespec.tv_nsec), @(bytes), path]
            componentsJoinedByString:@"\t"];
}

static BOOL clean_manifest(int parent, dev_t dev, const char *name) {
    struct stat st;
    return !fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode) &&
        clean_local(st, dev) && st.st_size > 0;
}

static BOOL clean_bundle_name(NSString *name) {
    NSArray *parts = [name componentsSeparatedByString:@"."];
    if (parts.count < 3) return NO;
    for (NSString *part in parts) {
        if (!part.length || [part rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:
            @"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-"].invertedSet].location != NSNotFound) return NO;
    }
    return YES;
}

// The caller must prove the identifier with Uninstall's Info.plist or
// container receipt first. A display name never establishes ownership.
static NSArray<NSString *> *clean_related(int root, dev_t dev, NSString *bid) {
    if (!clean_bundle_name(bid)) return @[];
    NSMutableArray *paths = [NSMutableArray array];
    for (NSString *dir in @[@"Library/Caches", @"Library/Logs"]) {
        NSString *path = [dir stringByAppendingPathComponent:bid];
        int fd = clean_dir(root, path, dev);
        if (fd < 0) continue;
        char resolved[PATH_MAX];
        if (!fcntl(fd, F_GETPATH, resolved) && [[NSString stringWithUTF8String:resolved].lastPathComponent isEqual:bid]) {
            [paths addObject:path];
        }
        close(fd);
    }
    return paths;
}

#include "storage_rules_zip.h"
#include "storage_rules_caches.h"

static NSArray<NSString *> *clean_collect(NSString *home, NSSet<NSString *> *running, BOOL showStores) {
    if (![home hasPrefix:@"/"] || home.length < 2 || !running) return nil;
    int root = open(home.fileSystemRepresentation, O_RDONLY | O_DIRECTORY | O_NOFOLLOW_ANY | O_CLOEXEC);
    if (root < 0) return nil;
    struct stat base;
    if (fstat(root, &base) || !clean_local(base, base.st_dev)) { close(root); return nil; }
    dev_t dev = base.st_dev;
    NSMutableArray *rows = [NSMutableArray array];
    void (^files)(NSString *, NSString *) = ^(NSString *dir, NSString *rule) {
        clean_each(root, dev, dir, ^(int fd, NSString *name, struct stat st) {
            if (!S_ISREG(st.st_mode) || !st.st_size) return;
            NSString *kind = nil;
            if ([rule isEqual:@"downloads"]) {
                if ([name hasSuffix:@".zip"] && clean_zip(fd, name, st)) kind = @"package";
                if (([name hasSuffix:@".pkg"] || [name hasSuffix:@".xip"]) && clean_magic(fd, name, 0, "xar!")) kind = @"package";
                if (([name hasSuffix:@".dmg"] && clean_magic(fd, name, st.st_size - 512, "koly")) ||
                    ([name hasSuffix:@".iso"] && clean_magic(fd, name, 32769, "CD001"))) kind = @"image";
            } else if ([rule isEqual:@"app-log"] && [name hasSuffix:@".log"]) kind = rule;
            else if ([rule isEqual:@"app-cache"] && [name hasSuffix:@".cache"]) kind = rule;
            else if ([rule isEqual:@"brew"] && [name rangeOfString:@"^[0-9a-f]{64}--.+\\.bottle(\\.[1-9][0-9]*)?\\.tar\\.gz$" options:NSRegularExpressionSearch].location == 0 && clean_magic(fd, name, 0, "\x1f\x8b")) kind = rule;
            else if ([rule isEqual:@"crate"] && st.st_size >= 18 && [name rangeOfString:@"^[A-Za-z0-9_-]+-[0-9]+\\.[0-9]+\\.[0-9]+\\.crate$" options:NSRegularExpressionSearch].location == 0 && clean_magic(fd, name, 0, "\x1f\x8b\x08")) kind = rule;
            else if ([rule isEqual:@"clang"] && [name hasSuffix:@".pcm"] && clean_magic(fd, name, 0, "CPCH")) kind = rule;
            else if ([rule isEqual:@"cargo"] && clean_rlib(fd, name, st)) kind = rule;
            else if ([rule isEqual:@"webpack"] && [name hasSuffix:@".pack"] && clean_magic(fd, name, 0, "wpc\001")) kind = rule;
            if (kind) [rows addObject:clean_record(kind, st, [dir stringByAppendingPathComponent:name], st.st_blocks * 512ULL)];
        });
    };
    if (showStores) clean_stores(root, dev, running, rows);
    NSString *registry = @".cargo/registry/cache";
    clean_each(root, dev, registry, ^(int fd, NSString *name, struct stat st) {
        (void)fd;
        if (S_ISDIR(st.st_mode) && [name rangeOfString:@"^index\\.crates\\.io-[0-9a-f]{16}$" options:NSRegularExpressionSearch].location == 0) {
            files([registry stringByAppendingPathComponent:name], @"crate");
        }
    });
    files(@"Downloads", @"downloads");
    files(@"Library/Caches/Homebrew/downloads", @"brew");
    for (NSString *dir in @[@"Library/Caches", @"Library/Logs", @"Library/Developer/Xcode/DerivedData/ModuleCache.noindex"]) {
        clean_each(root, dev, dir, ^(int fd, NSString *name, struct stat st) {
            (void)fd;
            if (!S_ISDIR(st.st_mode)) return;
            NSString *path = [dir stringByAppendingPathComponent:name];
            if ([dir hasSuffix:@".noindex"]) { if (![running containsObject:@"com.apple.dt.xcode"]) files(path, @"clang"); }
            else if (clean_bundle_name(name) && ![running containsObject:name.lowercaseString]) {
                files(path, [dir hasSuffix:@"Logs"] ? @"app-log" : @"app-cache");
            }
        });
    }
    for (NSString *dir in @[@"Dev", @"Projects", @"Developer"]) {
        clean_each(root, dev, dir, ^(int fd, NSString *name, struct stat st) {
            if (!S_ISDIR(st.st_mode)) return;
            NSString *project = [dir stringByAppendingPathComponent:name];
            (void)fd;
            int child = clean_dir(root, project, dev);
            if (child < 0) return;
            if (clean_manifest(child, dev, "Cargo.toml")) {
                files([project stringByAppendingString:@"/target/debug/deps"], @"cargo");
                files([project stringByAppendingString:@"/target/release/deps"], @"cargo");
            }
            if (clean_manifest(child, dev, "package.json")) {
                NSString *packs = [project stringByAppendingString:@"/node_modules/.cache/webpack"];
                clean_each(root, dev, packs, ^(int parent, NSString *profile, struct stat meta) {
                    (void)parent;
                    if (S_ISDIR(meta.st_mode)) files([packs stringByAppendingPathComponent:profile], @"webpack");
                });
            }
            close(child);
        });
    }
    close(root);
    return rows;
}

static NSArray<NSString *> *clean_inventory(NSString *home, NSSet<NSString *> *running) {
    return clean_collect(home, running, YES);
}
