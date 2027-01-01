// A reviewed operation is always one ordinary file. Never use a recursive
// delete, resolve an arbitrary argv path, or re-open the source after a move.
#pragma once
#import "storage_rules.h"
#include <sys/mount.h>
#include <libproc.h>

static BOOL clean_regenerate(NSString *kind) {
    return [@[@"cargo", @"webpack", @"clang"] containsObject:kind];
}

static BOOL clean_matches(int parent, NSString *name, dev_t dev, NSString *proof) {
    struct stat st;
    if (fstatat(parent, name.fileSystemRepresentation, &st, AT_SYMLINK_NOFOLLOW) ||
        !S_ISREG(st.st_mode) || !clean_local(st, dev)) return NO;
    NSArray *fields = [proof componentsSeparatedByString:@"\t"];
    return fields.count == 11 && [proof isEqual:clean_record(fields[0], st, fields.lastObject, st.st_blocks * 512ULL)];
}

static BOOL clean_same_location(int fd, NSString *expected) {
    char path[PATH_MAX];
    return !fcntl(fd, F_GETPATH, path) && !strcmp(path, expected.fileSystemRepresentation);
}

static BOOL clean_busy_or_synced(NSString *path, NSString *kind) {
    pid_t pid;
    if (proc_listpidspath(PROC_ALL_PIDS, 0, path.fileSystemRepresentation, 0, &pid, sizeof pid) != 0) return YES;
    NSNumber *cloud = nil;
    NSURL *url = [NSURL fileURLWithPath:path isDirectory:NO];
    if (![url getResourceValue:&cloud forKey:NSURLIsUbiquitousItemKey error:NULL] || cloud.boolValue) return YES;
    if ([kind isEqual:@"clang"] && [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.dt.Xcode"].count) return YES;
    return NO;
}

static BOOL clean_marker_now(int root, dev_t dev, NSString *rel, NSString *kind) {
    if (![kind isEqual:@"cargo"] && ![kind isEqual:@"webpack"]) return YES;
    NSArray *parts = [rel componentsSeparatedByString:@"/"];
    if (parts.count < 3 || !clean_component(parts[0]) || !clean_component(parts[1])) return NO;
    int project = clean_dir(root, [parts[0] stringByAppendingPathComponent:parts[1]], dev);
    if (project < 0) return NO;
    BOOL present = clean_manifest(project, dev, [kind isEqual:@"cargo"] ? "Cargo.toml" : "package.json");
    close(project);
    return present;
}

// Finder style: the file keeps its name; on a clash a number goes before the
// ending ("Foo 2.pkg"), within NAME_MAX bytes. This only proposes a name: the
// exclusive rename decides, and a clash that appears meanwhile is retried.
static NSString *const CleanNameTaken = @"Trash name taken";
static NSString *clean_trash_name(int root, dev_t dev, NSString *leaf) {
    int trash = clean_dir(root, @".Trash", dev);
    if (trash < 0) return leaf;
    NSString *ext = leaf.pathExtension;
    NSString *tail = ext.length && ext.length <= 32 ? [@"." stringByAppendingString:ext] : @"";
    NSString *stem = tail.length ? leaf.stringByDeletingPathExtension : leaf;
    NSString *name = leaf;
    struct stat st;
    for (unsigned n = 2; n < 100000 && !fstatat(trash, name.fileSystemRepresentation, &st, AT_SYMLINK_NOFOLLOW); n++) {
        NSString *suffix = [NSString stringWithFormat:@" %u%@", n, tail];
        NSString *head = stem;
        while (head.length > 1 && strlen(head.fileSystemRepresentation) + strlen(suffix.fileSystemRepresentation) > NAME_MAX) {
            head = [head substringToIndex:[head rangeOfComposedCharacterSequenceAtIndex:head.length - 1].location];
        }
        name = [head stringByAppendingString:suffix];
    }
    close(trash);
    return name;
}

static NSString *clean_move(NSString *home, int root, dev_t dev, NSString *proof, BOOL final,
                            NSString *dest, NSString **saved, NSString **savedProof) {
    NSArray *fields = [proof componentsSeparatedByString:@"\t"];
    if (fields.count != 11) return @"invalid";
    NSString *kind = fields.firstObject;
    if (!clean_regenerate(kind) && (final || ![@[@"brew", @"crate", @"package"] containsObject:kind])) return @"protected";
    NSString *rel = fields.lastObject;
    if (clean_busy_or_synced([home stringByAppendingPathComponent:rel], kind)) return @"open or synced";
    NSString *dir = rel.stringByDeletingLastPathComponent;
    NSString *leaf = rel.lastPathComponent;
    int from = clean_dir(root, dir, dev);
    if (from < 0) return @"changed";
    int trash = clean_dir(root, @".Trash", dev);
    NSString *status = @"changed";
    if (trash < 0) status = @"trash unavailable";
    else if (clean_same_location(from, [home stringByAppendingPathComponent:dir]) &&
             clean_same_location(trash, [home stringByAppendingString:@"/.Trash"]) &&
             clean_marker_now(root, dev, rel, kind) && clean_matches(from, leaf, dev, proof)) {
        if (renameatx_np(from, leaf.fileSystemRepresentation, trash, dest.fileSystemRepresentation, RENAME_EXCL)) {
            status = errno == EEXIST ? CleanNameTaken : @"move failed";
        } else {
            // A path can race the last check. Check the moved entry before
            // allowing a final unlink. Never overwrite a new file on rollback.
            struct stat moved;
            if (fstatat(trash, dest.fileSystemRepresentation, &moved, AT_SYMLINK_NOFOLLOW) ||
                !S_ISREG(moved.st_mode) || !clean_local(moved, dev) || ![fields[2] isEqual:@(moved.st_ino).stringValue] ||
                ![fields[7] isEqual:@(moved.st_mtimespec.tv_sec).stringValue] ||
                ![fields[8] isEqual:@(moved.st_mtimespec.tv_nsec).stringValue]) {
                if (renameatx_np(trash, dest.fileSystemRepresentation, from, leaf.fileSystemRepresentation, RENAME_EXCL)) {
                    *saved = dest;
                    status = @"changed, check Trash";
                }
            } else {
                NSString *post = clean_record(kind, moved, rel, moved.st_blocks * 512ULL);
                if (final && clean_matches(trash, dest, dev, post) && !unlinkat(trash, dest.fileSystemRepresentation, 0)) {
                    status = @"deleted";
                } else {
                    *saved = dest;
                    *savedProof = post;
                    status = final ? @"delete failed, in Trash" : @"trashed";
                }
            }
        }
    }
    if (trash >= 0) close(trash);
    close(from);
    return status;
}
