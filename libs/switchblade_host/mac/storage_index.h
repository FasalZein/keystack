// One compact entry per directory. Parent numbers are assigned before
// publishing child jobs, so one reverse pass totals the whole tree.
#pragma once
#include <os/lock.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/mman.h>

typedef struct {
    uint64_t inode, bytes, count, shared;
    uint32_t parent, skipped;
} StorageBranch;

typedef struct {
    StorageBranch *rows;
    uint32_t len;
    bool dropped;
    os_unfair_lock lock;
} StorageTree;

// Counted on a developer's Mac: 3.4 million folders. Past the limit a place is
// never saved and is counted from the start on every visit.
#ifndef STORAGE_INDEX_ROWS
#define STORAGE_INDEX_ROWS 6000000
#endif
enum { STORAGE_INDEX_MAX = STORAGE_INDEX_ROWS };

// Reserve address space, fault in only the rows we use. Unmapping returns
// those pages to the kernel instead of leaving large idle malloc regions.
// Never map the snapshot file itself: another process can truncate it.
static StorageBranch *storage_rows_alloc(uint32_t count) {
    size_t bytes = count * sizeof(StorageBranch);
    void *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

static void storage_rows_release(StorageBranch *rows, uint32_t count) {
    if (rows) munmap(rows, count * sizeof(StorageBranch));
}

static uint32_t storage_branch_begin(StorageTree *tree, uint64_t inode, uint32_t parent, uint64_t own) {
    os_unfair_lock_lock(&tree->lock);
    if (!tree->rows && !tree->dropped) tree->rows = storage_rows_alloc(STORAGE_INDEX_MAX);
    if (!tree->rows || tree->len == STORAGE_INDEX_MAX) tree->dropped = true;
    uint32_t i = UINT32_MAX;
    if (!tree->dropped) {
        i = tree->len++;
        if (i > 0) { tree->rows[parent].bytes += own; tree->rows[parent].count++; }
        tree->rows[i] = (StorageBranch){ .inode = inode, .parent = parent };
    }
    os_unfair_lock_unlock(&tree->lock);
    return i;
}

static void storage_branch_end(StorageTree *tree, uint32_t i, StorageBranch local) {
    if (i == UINT32_MAX) return;
    os_unfair_lock_lock(&tree->lock);
    StorageBranch *row = &tree->rows[i];
    row->bytes += local.bytes;
    row->count += local.count;
    row->shared = local.shared;
    row->skipped = local.skipped;
    os_unfair_lock_unlock(&tree->lock);
}

static void storage_tree_finish(StorageTree *tree) {
    if (tree->dropped) return;
    for (uint32_t i = tree->len; i > 1; i--) {
        const StorageBranch *child = &tree->rows[i - 1];
        StorageBranch *parent = &tree->rows[child->parent];
        parent->bytes += child->bytes;
        parent->count += child->count;
        parent->shared += child->shared;
        parent->skipped += child->skipped;
    }
}

@interface StorageListing : NSObject
@property(nonatomic) StorageBranch branch;
@property(nonatomic) int64_t stamp;
@property(nonatomic) bool preview;
@property(nonatomic, strong) NSMutableDictionary<NSNumber *, NSValue *> *children;
@end
@implementation StorageListing
@end

static StorageListing *storage_listing(const StorageBranch *rows, uint32_t len, uint64_t inode, int64_t stamp) {
    for (uint32_t i = 0; i < len; i++) {
        if (rows[i].inode != inode) continue;
        StorageListing *listing = [StorageListing new];
        listing.branch = rows[i];
        listing.stamp = stamp;
        listing.children = [NSMutableDictionary dictionary];
        for (uint32_t child = i + 1; child < len; child++) {
            if (rows[child].parent == i)
                listing.children[@(rows[child].inode)] = [NSValue valueWithBytes:&rows[child] objCType:@encode(StorageBranch)];
        }
        return listing;
    }
    return nil;
}

#include "storage_index_file.h"
