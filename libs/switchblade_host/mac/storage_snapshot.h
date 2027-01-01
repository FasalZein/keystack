#pragma once
typedef struct { uint64_t bytes, inode, shared; void *name; uint16_t parent; bool folder; } StorageSnapItem;
typedef struct {
    uint64_t host, seq, available, total, count, skipped, denied, unreadable, deep, entries, shared;
    int64_t scanned_at_s;
    dev_t device;
    bool checked; // shared amounts come from extent flags, not hard links alone
    StorageSnapItem *items;
    size_t rows, children;
} StorageSnap;

static bool storage_snap_capture(SBStorageScan *s, bool scanning, StorageSnap *out) {
    *out = (StorageSnap){
        .host = s->host, .seq = s->seq, .available = s->available, .total = s->total,
        .shared = s->shared, .count = s->count, .skipped = s->skipped, .denied = s->denied,
        .unreadable = s->unreadable, .deep = s->deep, .entries = s->entries, .device = s->device,
        .checked = s->fork == STORAGE_FORK_SHARED,
    };
    size_t rlim = scanning ? MIN(s->rows.count, 32u) : s->rows.count;
    size_t clim = MIN(rlim, 48u), ctotal = 0;
    for (size_t i = 0; i < clim; i++) ctotal += s->rows[i].children.count;
    if (rlim + ctotal) {
        out->items = malloc((rlim + ctotal) * sizeof(StorageSnapItem));
        if (!out->items) return false;
    }
    for (size_t i = 0; i < rlim; i++) {
        SBStorageEntry *e = s->rows[i];
        out->items[i] = (StorageSnapItem){ e.bytes, e.inode, e.shared, (__bridge_retained void *)e.name, 0, e.folder };
    }
    size_t idx = rlim;
    for (size_t i = 0; i < clim; i++) {
        for (SBStorageEntry *c in s->rows[i].children)
            out->items[idx++] = (StorageSnapItem){ c.bytes, 0, c.shared, (__bridge_retained void *)c.name, (uint16_t)i, c.folder };
    }
    out->rows = rlim;
    out->children = ctotal;
    return true;
}

// Only a screenful crosses the UI boundary during a walk. Always send the
// complete ranked list on completion, before releasing the native scan state.
// A sized screen has every number but the shared amount: its last header
// field is "-" (not yet known, never 0) until the shared pass fills it in.
static NSString *storage_snap_emit(StorageSnap *snap, NSString *directory, NSString *status, NSString *measuring) {
    @autoreleasepool {
        bool scanning = measuring != nil;
        NSMutableString *result = [NSMutableString stringWithCapacity:scanning ? 4096 : 16384];
        [result appendFormat:@"%llu\t%@\t%llu\t%llu\t%llu\t%llu\t",
            snap->seq, status, snap->total, snap->count, snap->skipped, snap->available];
        if (scanning) storage_append_field(result, measuring);
        else [result appendFormat:@"%llu", snap->entries];
        bool sized = [status isEqualToString:@"sized"], shared = snap->checked && snap->shared;
        if (snap->skipped || snap->scanned_at_s > 0 || shared || sized)
            [result appendFormat:@"\t%llu:%llu:%llu", snap->denied, snap->unreadable, snap->deep];
        if (snap->scanned_at_s > 0 || shared || sized)
            [result appendFormat:@"\t%lld", (long long)snap->scanned_at_s];
        if (sized) [result appendString:@"\t-"];
        else if (shared) [result appendFormat:@"\t%llu", snap->shared];
        [result appendString:@"\n"];
        NSString *home = scanning ? nil : NSHomeDirectory();
        for (size_t i = 0; i < snap->rows + snap->children; i++) {
            StorageSnapItem *it = &snap->items[i];
            NSString *name = (__bridge_transfer NSString *)it->name;
            if (i < snap->rows) [result appendFormat:@"row\t%llu\t%d\t", it->bytes, it->folder ? 1 : 0];
            else [result appendFormat:@"%u\t%llu\t%d\t", (unsigned)it->parent, it->bytes, it->folder ? 1 : 0];
            storage_append_field(result, name);
            if (i < snap->rows && !scanning && it->inode &&
                storage_cleanup_path([directory stringByAppendingPathComponent:name], home)) {
                [result appendFormat:@"\t%d\t%llu", snap->device, it->inode];
                if (snap->checked && it->shared) [result appendFormat:@"\t%llu", it->shared];
            }
            [result appendString:@"\n"];
        }
        free(snap->items);
        storage_publish(snap->host, snap->seq, result, !scanning && !sized);
        return result;
    }
}

// The first screen of every walk: it runs, and this much of the disk is free.
// Reading a saved index or a big folder can take a while before the first row.
static void storage_snap_started(SBStorageScan *s) {
    StorageSnap snap = { .host = s->host, .seq = s->seq, .available = s->available };
    storage_snap_emit(&snap, nil, @"scan", @"");
}
