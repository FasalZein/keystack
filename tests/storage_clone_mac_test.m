// The walk counts each data stream once by clone id, without extent flags.
// Walk a made-up tree both ways (clone id plus extent flags, as before, and
// clone id alone) and compare every folder's total, in both orders, with each
// folder opened alone and with a sub-folder seeded first like a saved index.
//
// Run on macOS (APFS temp folder): scripts/test-storage.sh

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/clonefile.h>
#include <unistd.h>

static attrgroup_t last_fork;
static int test_bulk(int fd, struct attrlist *req, void *buf, size_t cap, uint64_t opts) {
    last_fork = req->forkattr;
    return getattrlistbulk(fd, req, buf, cap, opts);
}
#define getattrlistbulk test_bulk
#pragma clang diagnostic ignored "-Wunused-function"
#include "storage_directory.h"
#undef getattrlistbulk
#include "storage_links.h"

enum { MAX_FOLDERS = 64, MAX_ENTRIES = 64 };
typedef struct { char rel[256]; uint64_t bytes; } Folder;
typedef struct { Folder f[MAX_FOLDERS]; int n; } Totals;
typedef struct { char name[256]; StorageLeaf leaf; } Entry;
typedef struct { const char *skip; uint64_t skip_bytes; bool reverse, plain; attrgroup_t fork; } Walk;

static int by_name(const void *a, const void *b) { return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name); }
static int by_name_desc(const void *a, const void *b) { return -by_name(a, b); }

static uint64_t walk(int fd, const char *rel, const Walk *w, StorageInodeSet *set, Totals *out) {
    Entry *items = calloc(MAX_ENTRIES, sizeof(Entry));
    __block int n = 0;
    StorageVisit visit = ^bool(const StorageLeaf *leaf) {
        assert(leaf && n < MAX_ENTRIES);
        snprintf(items[n].name, sizeof(items[n].name), "%s", leaf->name);
        items[n].leaf = *leaf;
        n++;
        return true;
    };
    uint8_t *buf = malloc(STORAGE_BULK_BUF_SIZE);
    bool ok = w->plain ? storage_read_plain(fd, visit) : storage_read_directory_fork(fd, buf, STORAGE_BULK_BUF_SIZE, w->fork, visit);
    assert(ok);
    free(buf);
    qsort(items, (size_t)n, sizeof(Entry), w->reverse ? by_name_desc : by_name);
    uint64_t total = 0;
    for (int i = 0; i < n; i++) {
        items[i].leaf.name = items[i].name;
        const StorageLeaf *leaf = &items[i].leaf;
        char sub[256];
        snprintf(sub, sizeof(sub), "%s%s%s", rel, *rel ? "/" : "", leaf->name);
        if (leaf->folder) {
            if (w->skip && !strcmp(sub, w->skip)) { total += w->skip_bytes; continue; }
            int child = openat(fd, leaf->name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
            if (child < 0) { fprintf(stderr, "FAIL open %s: %s\n", sub, strerror(errno)); abort(); }
            total += leaf->bytes + walk(child, sub, w, set, out);
            close(child);
            continue;
        }
        uint64_t key = storage_leaf_key(leaf);
        int r = key ? storage_links_insert(set, key) : STORAGE_LINK_NEW;
        assert(r != STORAGE_LINK_OOM);
        if (r == STORAGE_LINK_NEW) total += leaf->bytes;
    }
    free(items);
    assert(out->n < MAX_FOLDERS);
    snprintf(out->f[out->n].rel, sizeof(out->f[out->n].rel), "%s", rel);
    out->f[out->n++].bytes = total;
    return total;
}

static uint64_t walk_rel(int root, const char *rel, const Walk *w, StorageInodeSet *set, Totals *out) {
    int fd = openat(root, *rel ? rel : ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    assert(fd >= 0);
    uint64_t total = walk(fd, rel, w, set, out);
    close(fd);
    return total;
}

static void same_totals(const Totals *a, const Totals *b, const char *what) {
    if (a->n != b->n) { fprintf(stderr, "FAIL %s: %d folders with flags, %d by clone id\n", what, a->n, b->n); abort(); }
    for (int i = 0; i < a->n; i++) {
        if (strcmp(a->f[i].rel, b->f[i].rel) || a->f[i].bytes != b->f[i].bytes) {
            fprintf(stderr, "FAIL %s: '%s' flags %llu, clone id %llu\n", what, a->f[i].rel,
                    (unsigned long long)a->f[i].bytes, (unsigned long long)b->f[i].bytes);
            abort();
        }
    }
}

static void write_at(int root, const char *rel, off_t off, size_t len) {
    int fd = openat(root, rel, O_WRONLY | O_CREAT, 0644);
    assert(fd >= 0);
    char *b = malloc(len);
    for (size_t i = 0; i < len; i++) b[i] = (char)(i * 31 + (size_t)off + strlen(rel));
    assert(pwrite(fd, b, len, off) == (ssize_t)len);
    assert(fsync(fd) == 0);
    close(fd);
    free(b);
}

static void clone_at(int root, const char *from, const char *to) {
    int rc = clonefileat(root, from, root, to, 0);
    assert(rc == 0);
}

static void cut_at(int root, const char *rel, off_t len) {
    int fd = openat(root, rel, O_WRONLY);
    assert(fd >= 0 && ftruncate(fd, len) == 0 && fsync(fd) == 0);
    close(fd);
}

// Every kind of copy: whole, changed, cut, grown, orphaned, sparse, linked and compressed. Twins lie in other folders on purpose.
static void make_tree(const char *base, int root) {
    const char *dirs[] = { "a", "b", "c", "c/deep", "d", "e" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) { int rc = mkdirat(root, dirs[i], 0755); assert(rc == 0); }
    write_at(root, "a/src", 0, 1 << 20);
    clone_at(root, "a/src", "a/plain");
    clone_at(root, "a/src", "b/start"); write_at(root, "b/start", 0, 4096);
    clone_at(root, "a/src", "b/middle"); write_at(root, "b/middle", 1 << 19, 4096);
    clone_at(root, "a/src", "b/end"); write_at(root, "b/end", (1 << 20) - 4096, 4096);
    clone_at(root, "a/src", "b/cut"); cut_at(root, "b/cut", 1 << 19);
    clone_at(root, "a/src", "b/grown"); write_at(root, "b/grown", 1 << 20, 65536);
    clone_at(root, "a/src", "b/rewritten"); write_at(root, "b/rewritten", 0, 1 << 20);
    clone_at(root, "a/plain", "c/copy_of_copy");
    clone_at(root, "b/middle", "c/deep/copy_of_changed");
    int rc = linkat(root, "a/plain", root, "c/deep/link_to_copy", 0);
    assert(rc == 0);
    write_at(root, "d/gone", 0, 1 << 19);
    clone_at(root, "d/gone", "d/orphan");
    clone_at(root, "d/gone", "e/orphan_twin");
    rc = unlinkat(root, "d/gone", 0);
    assert(rc == 0);
    write_at(root, "d/sparse", 8 << 20, 4096);
    clone_at(root, "d/sparse", "e/sparse_copy");
    write_at(root, "d/single", 0, 12345);
    rc = linkat(root, "d/single", root, "e/single_link", 0);
    assert(rc == 0);
    char cmd[PATH_MAX * 2 + 64];
    snprintf(cmd, sizeof(cmd), "ditto --hfsCompression '%s/a/src' '%s/e/compressed'", base, base);
    rc = system(cmd);
    assert(rc == 0);
    clone_at(root, "e/compressed", "a/compressed_copy");
}

static void compare(int root, const char *rel, Walk w, const char *seed_rel) {
    Totals *before = calloc(1, sizeof(Totals)), *after = calloc(1, sizeof(Totals));
    for (int mode = 0; mode < 2; mode++) {
        Walk m = w;
        m.fork = mode ? STORAGE_FORK_WALK : STORAGE_FORK_SHARED;
        StorageInodeSet *set = storage_links_create();
        Totals *out = mode ? after : before;
        if (seed_rel) {
            // A saved place: its keys suppress twins outside it, its total is reused.
            Totals *scratch = calloc(1, sizeof(Totals));
            StorageInodeSet *alone = storage_links_create();
            m.skip = seed_rel;
            m.skip_bytes = walk_rel(root, seed_rel, &m, alone, scratch);
            free(scratch);
            uint64_t *keys = NULL; size_t count = 0; bool zero = false;
            bool exported = storage_links_export(alone, 1 << 20, &keys, &count, &zero);
            assert(exported);
            for (size_t i = 0; i < count; i++) { int r = storage_links_insert(set, keys[i]); assert(r != STORAGE_LINK_OOM); }
            free(keys);
            storage_links_destroy(alone);
        }
        walk_rel(root, rel, &m, set, out);
        storage_links_destroy(set);
    }
    char what[256];
    snprintf(what, sizeof(what), "'%s'%s%s%s", rel, w.reverse ? " reversed" : "", seed_rel ? " seeded by " : "", seed_rel ? seed_rel : "");
    same_totals(before, after, what);
    free(before);
    free(after);
}

int main(void) {
    // The walk itself never asks for extent flags.
    int self = open(".", O_RDONLY | O_DIRECTORY);
    bool read = self >= 0 && storage_read_directory(self, ^bool(const StorageLeaf *l) { (void)l; return true; });
    assert(read);
    close(self);
    if (!(last_fork & ATTR_CMNEXT_CLONEID) || (last_fork & ATTR_CMNEXT_EXT_FLAGS)) {
        fprintf(stderr, "FAIL the walk asks for fork attributes 0x%x\n", last_fork);
        abort();
    }

    char base[PATH_MAX];
    snprintf(base, sizeof(base), "%s/sb-clone-XXXXXX", getenv("TMPDIR") ?: "/tmp");
    char *made = mkdtemp(base);
    assert(made);
    int root = open(base, O_RDONLY | O_DIRECTORY);
    assert(root >= 0);
    make_tree(base, root);

    const char *places[] = { "", "a", "b", "c", "c/deep", "d", "e" };
    for (size_t i = 0; i < sizeof(places) / sizeof(*places); i++)
        for (int reverse = 0; reverse < 2; reverse++) compare(root, places[i], (Walk){ .reverse = reverse }, NULL);
    const char *seeds[] = { "a", "b", "c", "c/deep", "e" };
    for (size_t i = 0; i < sizeof(seeds) / sizeof(*seeds); i++)
        for (int reverse = 0; reverse < 2; reverse++) compare(root, "", (Walk){ .reverse = reverse }, seeds[i]);

    Totals *t = calloc(1, sizeof(Totals)), *naive = calloc(1, sizeof(Totals));
    StorageInodeSet *set = storage_links_create();
    uint64_t total = walk_rel(root, "", &(Walk){ .fork = STORAGE_FORK_WALK }, set, t);
    storage_links_destroy(set);
    // Without clone ids (the stat path) hard links still count once, copies twice.
    set = storage_links_create();
    uint64_t plain_total = walk_rel(root, "", &(Walk){ .plain = true }, set, naive);
    storage_links_destroy(set);
    assert(plain_total > total);
    printf("storage clone: %d folders equal both ways, total %llu, without clone ids %llu\n",
           t->n, (unsigned long long)total, (unsigned long long)plain_total);
    free(t);
    free(naive);
    close(root);
    char cmd[PATH_MAX + 16];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", base);
    return system(cmd) == 0 ? 0 : 1;
}
