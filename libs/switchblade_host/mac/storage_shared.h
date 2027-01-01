// The second, quiet pass of a walk: the extent flags say how much of a place
// shares its blocks with files elsewhere. It fills in the sized screen's
// shared amounts and keeps its sizes, rows and date.
#pragma once

// Rebuild a sized header as done. Without a pass the shared field stays "-".
static void storage_shared_head(NSMutableString *out, NSArray<NSString *> *head, SBStorageScan *pass) {
    [out appendFormat:@"%@\tdone\t%@\t%@\t%@\t%@\t%@", head[0], head[2], head[3], head[4], head[5], head[6]];
    if (!pass) {
        [out appendFormat:@"\t%@\t%@\t-\n", head[7], head[8]];
        return;
    }
    bool skipped = ![head[4] isEqualToString:@"0"], dated = head[8].longLongValue > 0, shared = pass->shared > 0;
    if (skipped || dated || shared) [out appendFormat:@"\t%@", head[7]];
    if (dated || shared) [out appendFormat:@"\t%@", head[8]];
    if (shared) [out appendFormat:@"\t%llu", pass->shared];
    [out appendString:@"\n"];
}

// nil when a row of the screen is missing from the pass: the place changed
// between the walks, so the pass's own screen replaces it.
static NSString *storage_shared_fill(NSString *sized, SBStorageScan *pass) {
    NSArray<NSString *> *lines = [sized componentsSeparatedByString:@"\n"];
    NSArray<NSString *> *head = [lines[0] componentsSeparatedByString:@"\t"];
    if (head.count != 10 || ![head[1] isEqualToString:@"sized"]) return nil;
    NSMutableDictionary<NSString *, NSNumber *> *shared = [NSMutableDictionary dictionaryWithCapacity:pass ? pass->rows.count : 0];
    for (SBStorageEntry *e in pass ? pass->rows : @[]) {
        NSMutableString *name = [NSMutableString string];
        storage_append_field(name, e.name);
        shared[name] = @(e.shared);
    }
    NSMutableString *out = [NSMutableString stringWithCapacity:sized.length + 64];
    storage_shared_head(out, head, pass);
    for (NSUInteger i = 1; i < lines.count; i++) {
        NSString *line = lines[i];
        if (!line.length) continue;
        [out appendString:line];
        NSArray<NSString *> *f = [line componentsSeparatedByString:@"\t"];
        if (pass && f.count == 6 && [f[0] isEqualToString:@"row"]) {
            NSNumber *bytes = shared[f[3]];
            if (!bytes) return nil;
            if (bytes.unsignedLongLongValue) [out appendFormat:@"\t%llu", bytes.unsignedLongLongValue];
        }
        [out appendString:@"\n"];
    }
    return out;
}

// End a sized screen unchanged, still without a shared amount, when the pass
// cannot finish.
static void storage_settle(uint64_t host, uint64_t seq, NSString *sized) {
    NSString *done = storage_shared_fill(sized, nil);
    if (done) storage_publish(host, seq, done, true);
}
