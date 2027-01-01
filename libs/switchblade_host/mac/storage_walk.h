#pragma once
// The thread of one walk: it waits for the workers, saves and shows the sizes.
// Every folder is read and the totals stand: save them and show them. False
// when a parked or newly chosen walk has to say it again.
static bool storage_walk_end(SBStorageScan *s, NSString *sized, NSString **counted) {
    bool failed = atomic_load_explicit(&s->failed, memory_order_relaxed);
    uint64_t seq = s->seq;
    NSString *root = s->root;
    StorageSnap snap;
    if (sized) {
        NSString *filled = failed ? nil : storage_shared_fill(sized, s);
        if (filled) storage_publish(s->host, seq, filled, true);
        else if (!failed && storage_snap_capture(s, false, &snap)) storage_snap_emit(&snap, s->directory, @"done", nil);
        else storage_settle(s->host, seq, sized);
        return true;
    }
    CFAbsoluteTime oldest = (s->has_splice && s->splice.at < s->started) ? s->splice.at : s->started;
    if (!failed && !s->tree.dropped && s->tree.len) {
        // Once: a walk that was parked while it saved comes here again.
        if (!s->summed) {
            storage_tree_finish(&s->tree);
            if (s->has_splice) (void)storage_tree_read(s->device, s->splice.inode, -1, &s->tree, s->graft);
            s->summed = true;
        }
        StorageBranch first = s->tree.rows[0];
        if (first.bytes == s->total && first.count == s->count)
            storage_tree_save(&s->tree, s->device, (int64_t)(oldest + kCFAbsoluteTimeIntervalSince1970), seq);
    }
    if (!failed && storage_cache_eligible(root)) {
        uint64_t *inodes = NULL; size_t n = 0; bool z = false;
        if (storage_links_export(s->links, STORAGE_SPLICE_MAX_INODES, &inodes, &n, &z)) {
            CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
            StorageSplice meta = { s->device, s->root_inode, s->total, s->count,
                s->skipped, s->denied, s->unreadable, s->deep, oldest, s->shared };
            storage_cache_put(root, meta, inodes, n, z, now, ^bool{ return storage_current(seq); });
        }
    }
    if (!storage_snap_capture(s, false, &snap)) failed = true;
    if (!failed && (s->has_splice || s->resumed)) {
        double epoch = floor(oldest + kCFAbsoluteTimeIntervalSince1970);
        if (epoch > 0.0 && epoch < (double)INT64_MAX) snap.scanned_at_s = (int64_t)epoch;
    }
    snap.seq = seq; // the number that saved: a newer one saves again
    NSString *done = storage_snap_emit(&snap, s->directory, failed ? @"error" : @"sized", nil);
    if (storage_unheard(s)) return false;
    *counted = failed ? nil : done;
    return true;
}

// The workers read until the queue is empty. Parked, the thread leaves and the
// object waits; storage_wake gives it a thread again.
static void storage_walk_count(SBStorageScan *s, NSString *sized) {
    G2DatalessGuard guard = g2_dataless_enter();
    NSString *counted = nil;
    bool over = false, anew = false, splice = true;
    while (!over) {
        if (s->root_fd < 0) {
            struct stat base;
            int fd = storage_open_root(s->root.fileSystemRepresentation, storage_open_flags, &base);
            if (fd < 0 || base.st_dev != s->device || base.st_ino != s->root_inode) {
                if (fd >= 0) close(fd);
                over = true;
                anew = storage_forget(s);
                continue;
            }
            s->root_fd = fd;
        }
        storage_queue_start(s);
        dispatch_group_wait(s->jobs, DISPATCH_TIME_FOREVER);
        StorageFate fate = storage_fate(s);
        if (fate == StorageRests) {
            storage_queue_close(s);
            // Past a true storage_rest another thread may have the walk.
            if (storage_rest(s)) { g2_dataless_leave(guard); return; }
            continue;
        }
        bool failed = atomic_load_explicit(&s->failed, memory_order_relaxed);
        if (fate == StorageGoes && !failed && storage_queued(s)) continue; // chosen again as its workers left
        close(s->root_fd);
        s->root_fd = -1;
        if (fate == StorageOver) over = true;
        else if (!failed && s->has_splice && !atomic_load_explicit(&s->splice_used, memory_order_relaxed)) {
            // The verified subtree vanished or was skipped before splicing, so pre-seeded
            // inodes may have suppressed outside hard links. Retry once without splicing.
            over = true;
            splice = false;
            anew = storage_forget(s);
        } else over = storage_walk_end(s, sized, &counted);
    }
    g2_dataless_leave(guard);
    if (anew) storage_walk(s->host, s->seq, s->root, !splice);
    else storage_check_shared(s->host, s->seq, s->root, counted);
}
