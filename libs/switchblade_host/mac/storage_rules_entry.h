#pragma once
#import "storage_rules_move.h"

// Each attempt has one id and at most one terminal receipt. Pre-journal
// receipts without an id are complete. Recovery never repeats a mutation.
typedef NSString *CleanEntryState NS_TYPED_ENUM;
static CleanEntryState const CleanStarted = @"started";
static CleanEntryState const CleanFinished = @"finished";

static NSDictionary *clean_begin(NSString *op, NSString *proof, NSString *dest) {
    return @{@"id": NSUUID.UUID.UUIDString, @"state": CleanStarted, @"when": @((long long)time(NULL)),
             @"method": op, @"identity": proof, @"trash": dest,
             @"path": [proof componentsSeparatedByString:@"\t"].lastObject};
}

static NSDictionary *clean_finish(NSDictionary *entry, NSString *status, NSString *saved, NSString *identity, id delta) {
    NSMutableDictionary *result = [entry mutableCopy];
    result[@"state"] = CleanFinished;
    result[@"status"] = status;
    result[@"trash"] = saved;
    result[@"identity"] = identity;
    // A rename frees nothing. Even after unlink, other activity and shared
    // APFS blocks make a volume-wide observation different from item savings.
    result[@"freeDelta"] = NSNull.null;
    result[@"volumeFreeChangeBytes"] = delta ?: NSNull.null;
    NSArray *proof = [entry[@"identity"] componentsSeparatedByString:@"\t"];
    if (proof.count == 11) result[@"allocatedBytes"] = @([proof[9] longLongValue]);
    return result;
}

static BOOL clean_valid_location(NSDictionary *receipt) {
    NSString *saved = receipt[@"trash"], *proof = receipt[@"identity"], *relative = receipt[@"path"];
    if (![saved isKindOfClass:NSString.class] || !clean_component(saved) ||
        ![proof isKindOfClass:NSString.class] || ![relative isKindOfClass:NSString.class] ||
        ![[proof componentsSeparatedByString:@"\t"].lastObject isEqual:relative]) return NO;
    NSArray *parts = [relative componentsSeparatedByString:@"/"];
    if ([relative hasPrefix:@".cargo/registry/cache/"] && parts.count == 5) {
        return clean_component(parts[3]) && clean_component(parts[4]) && [proof hasPrefix:@"crate\t"];
    }
    if (parts.count < 2 || ![@[@"Library", @"Downloads", @"Dev", @"Developer", @"Projects"] containsObject:parts.firstObject]) return NO;
    for (NSString *part in parts) if (!clean_component(part) && ![part isEqual:@".cache"]) return NO;
    return YES;
}

// nil means inaccessible or changed, not proof of absence. Rename updates
// ctime; require all other review fields, then seal the new ctime for Undo.
static NSString *clean_observe(int root, dev_t dev, NSString *dir, NSString *name, NSString *proof, BOOL *replaced) {
    int parent = clean_dir(root, dir, dev);
    if (parent < 0) return nil;
    struct stat st;
    int rc = fstatat(parent, name.fileSystemRepresentation, &st, AT_SYMLINK_NOFOLLOW);
    int error = errno;
    close(parent);
    if (rc) return error == ENOENT ? @"" : nil;
    NSArray *fields = [proof componentsSeparatedByString:@"\t"];
    if (fields.count != 11) return nil;
    if (![fields[1] isEqual:@(st.st_dev).stringValue] || ![fields[2] isEqual:@(st.st_ino).stringValue]) {
        *replaced = YES;
        return @""; // observed name now belongs to a different object
    }
    if (!S_ISREG(st.st_mode) || !clean_local(st, dev)) return nil;
    NSString *now = clean_record(fields.firstObject, st, fields.lastObject, st.st_blocks * 512ULL);
    NSArray *observed = [now componentsSeparatedByString:@"\t"];
    for (NSUInteger i = 0; i < fields.count; ++i) {
        if (i != 5 && i != 6 && ![fields[i] isEqual:observed[i]]) return nil;
    }
    return now;
}

static NSDictionary *clean_recover(int root, dev_t dev, NSDictionary *entry) {
    NSString *path = entry[@"path"], *saved = entry[@"trash"], *proof = entry[@"identity"];
    if (!clean_valid_location(entry)) return nil;
    BOOL replaced = NO;
    NSString *trash = clean_observe(root, dev, @".Trash", saved, proof, &replaced);
    if (trash.length) return clean_finish(entry, @"trashed", saved, trash, nil);
    NSString *source = clean_observe(root, dev, path.stringByDeletingLastPathComponent, path.lastPathComponent, proof, &replaced);
    if (source.length) {
        NSString *status = [entry[@"method"] isEqual:@"undo"] ? @"restored" : @"still there";
        return clean_finish(entry, status, @"", @"", nil);
    }
    if (source && trash) {
        NSString *status = replaced ? @"Item replaced. Original not found; replacement untouched." : @"gone";
        return clean_finish(entry, status, @"", @"", nil);
    }
    return nil; // leave open so a later restart can check inaccessible folders
}
