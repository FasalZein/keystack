#pragma once
// Display a measured folder with one listing of its immediate entries.
// Every subfolder total comes from the same generation. Changed membership,
// incomplete counts and mismatched allocation fall back to the real walk.
// Returns the sized screen it published, for the shared pass to replace.
static NSString *storage_project(SBStorageScan *s, uint64_t inode) {
    StorageListing *listing = storage_tree_read(s->device, inode, s->root_fd, NULL, 0);
    if (!listing) return nil;
    StorageInodeSet *seen = storage_links_create();
    if (!seen) return nil;
    NSMutableArray<SBStorageEntry *> *rows = [NSMutableArray array];
    __block bool valid = true;
    __block uint64_t bytes = 0, count = 0, entries = 0, shared = 0;
    int cursor = openat(s->root_fd, ".", storage_open_flags);
    bool ok = cursor >= 0 && storage_read_directory(cursor, ^bool(const StorageLeaf *leaf) {
        if (!leaf || !storage_current(s->seq)) { valid = false; return false; }
        if (leaf->device != s->device || leaf->mount) return true;
        count++;
        if (leaf->folder) {
            NSValue *boxed = listing.children[@(leaf->inode)];
            if (!boxed || storage_leaf_skip_dataless(leaf)) { valid = false; return false; }
            StorageBranch child;
            [boxed getValue:&child size:sizeof(child)];
            count += child.count;
            bytes += child.bytes + leaf->bytes;
            shared += child.shared;
            SBStorageEntry *row = storage_entry_new(leaf->name, YES, child.bytes + leaf->bytes, leaf->inode, false);
            row.shared = child.shared;
            storage_rank(rows, 512, row);
        } else {
            if (storage_leaf_key(leaf)) {
                int result = storage_links_insert(seen, storage_leaf_key(leaf));
                if (result == STORAGE_LINK_DUP) return true;
                if (result == STORAGE_LINK_OOM) { valid = false; return false; }
            }
            bytes += leaf->bytes;
            shared += leaf->shared;
            storage_top_add(rows, 512, leaf);
        }
        entries++;
        return true;
    });
    storage_links_destroy(seen);
    if (cursor >= 0) close(cursor);
    if (!ok || !valid || count != listing.branch.count || bytes != listing.branch.bytes) return nil;
    SBStorageScan *page = [SBStorageScan new];
    page->seq = s->seq; page->host = s->host; page->available = s->available; page->device = s->device;
    page->rows = rows;
    page->total = bytes;
    page->count = count;
    page->shared = shared;
    page->entries = entries;
    page->skipped = listing.branch.skipped;
    StorageSnap snap;
    if (!storage_snap_capture(page, false, &snap)) return nil;
    snap.scanned_at_s = listing.stamp;
    NSString *shown = storage_snap_emit(&snap, s->directory, listing.preview ? @"scan" : @"sized", listing.preview ? @"Checking" : nil);
    return listing.preview ? nil : shown;
}
