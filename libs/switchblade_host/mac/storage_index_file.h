#pragma once
// Private snapshot. No names or paths on disk: the current directory listing
// supplies them, and cleanup identities always come from the live descriptor.
#include <CommonCrypto/CommonDigest.h>
#include <inttypes.h>
#define STORAGE_FILE "storage-v1.index"

typedef struct {
    uint64_t magic, profile, session;
    int64_t stamp;
    uint32_t len, version;
    dev_t device;
    uid_t owner;
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
} StorageHeader;
static const uint64_t storage_magic = UINT64_C(0x4b53434f554e5431);
static _Atomic uint64_t storage_epoch;
static void storage_expire_projections(void) {
    atomic_fetch_add(&storage_epoch, 1);
}

static uint64_t storage_session(void) {
    static dispatch_once_t once;
    static uint64_t token;
    dispatch_once(&once, ^{ arc4random_buf(&token, sizeof(token)); });
    return token + atomic_load(&storage_epoch);
}

static int storage_data_dir(uint64_t *profile) {
    const char *root = getenv("SWITCHBLADE_HOME");
    char path[PATH_MAX];
    if (!root || !*root) {
        const char *home = getenv("HOME");
        if (!home || snprintf(path, sizeof(path), "%s/.switchblade-studio", home) >= (int)sizeof(path)) return -1;
        root = path;
    }
    if (*root != '/') return -1;
    int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int parent = open(root, flags);
    if (parent < 0) return -1;
    struct stat st;
    if (fstat(parent, &st) || st.st_uid != getuid() || (st.st_mode & 0022)) { close(parent); return -1; }
    int fd = openat(parent, "share", flags);
    if (fd < 0 && errno == ENOENT && !mkdirat(parent, "share", 0700)) fd = openat(parent, "share", flags);
    close(parent);
    if (fd < 0) return -1;
    if (fstat(fd, &st) || st.st_uid != getuid() || (st.st_mode & 0022)) { close(fd); return -1; }
    *profile = st.st_ino;
    return fd;
}

static void storage_digest(StorageHeader h, const StorageBranch *rows, unsigned char *out) {
    CC_SHA256_CTX ctx;
    CC_SHA256_Init(&ctx);
    CC_SHA256_Update(&ctx, &h, offsetof(StorageHeader, digest));
    CC_SHA256_Update(&ctx, rows, (CC_LONG)(h.len * sizeof(*rows)));
    CC_SHA256_Final(out, &ctx);
}

// Keep v1 files independently replaceable. Bound both the cold lookup work and
// the total space: one maximal tree (240 MB) beside smaller ones, 32 roots at most. Slot zero is
// also the single-file index from earlier releases.
enum { STORAGE_ROOTS = 32, STORAGE_BYTES = 320 * 1024 * 1024 };
typedef struct {
    int slot;
    char name[48];
    struct timespec modified;
    off_t size;
} StorageFile;
static pthread_mutex_t storage_files_mu = PTHREAD_MUTEX_INITIALIZER;

static int storage_newest(const void *a, const void *b) {
    const StorageFile *x = a, *y = b;
    if (!x->size && !y->size) return x->slot - y->slot;
    if (x->modified.tv_sec != y->modified.tv_sec) return x->modified.tv_sec > y->modified.tv_sec ? -1 : 1;
    return (y->modified.tv_nsec > x->modified.tv_nsec) - (y->modified.tv_nsec < x->modified.tv_nsec);
}

static void storage_files(int dir, StorageFile *files) {
    for (int i = 0; i < STORAGE_ROOTS; i++) {
        StorageFile *f = &files[i];
        f->slot = i;
        if (i) snprintf(f->name, sizeof(f->name), "storage-v1.%d.index", i);
        else strcpy(f->name, STORAGE_FILE);
        struct stat st;
        if (!fstatat(dir, f->name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode)) {
            f->modified = st.st_mtimespec;
            f->size = st.st_size;
        }
    }
    qsort(files, STORAGE_ROOTS, sizeof(*files), storage_newest);
}

static bool storage_replace(int dir, const char *tmp, StorageHeader *h, uint64_t inode, uint64_t seq) {
    StorageFile files[STORAGE_ROOTS] = {0};
    storage_files(dir, files);
    int replace = -1;
    for (int i = 0; i < STORAGE_ROOTS; i++) {
        if (!files[i].size) { replace = i; break; }
        int fd = openat(dir, files[i].name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (fd < 0) continue;
        StorageHeader old;
        StorageBranch root;
        bool same = read(fd, &old, sizeof(old)) == sizeof(old) && old.magic == storage_magic &&
                    old.device == h->device && read(fd, &root, sizeof(root)) == sizeof(root) && root.inode == inode;
        close(fd);
        if (same) { replace = i; break; }
    }
    if (replace < 0) replace = STORAGE_ROOTS - 1;
    pthread_mutex_lock(&storage_flights_mu);
    bool ok = storage_current(seq) && !renameat(dir, tmp, dir, files[replace].name);
    pthread_mutex_unlock(&storage_flights_mu);
    if (ok) {
        off_t left = STORAGE_BYTES - sizeof(*h) - h->len * sizeof(StorageBranch);
        for (int i = 0; i < STORAGE_ROOTS; i++) {
            if (i == replace || !files[i].size) continue;
            if (files[i].size > left) unlinkat(dir, files[i].name, 0);
            else left -= files[i].size;
        }
    }
    return ok;
}

static void storage_tree_save(StorageTree *tree, dev_t device, int64_t stamp, uint64_t seq) {
    if (!tree->len || tree->dropped || !storage_current(seq)) return;
    StorageHeader h = { .magic = storage_magic, .version = 1, .len = tree->len, .owner = getuid(),
                        .device = device, .stamp = stamp, .session = storage_session() };
    int dir = storage_data_dir(&h.profile);
    if (dir < 0) return;
    char tmp[80];
    snprintf(tmp, sizeof(tmp), ".storage-%08x%08x", arc4random(), arc4random());
    int fd = openat(dir, tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) { close(dir); return; }
    storage_digest(h, tree->rows, h.digest);
    size_t bytes = tree->len * sizeof(StorageBranch);
    bool ok = write(fd, &h, sizeof(h)) == sizeof(h) && write(fd, tree->rows, bytes) == (ssize_t)bytes && !fsync(fd);
    if (close(fd)) ok = false;
    pthread_mutex_lock(&storage_files_mu);
    ok = ok && storage_replace(dir, tmp, &h, tree->rows[0].inode, seq);
    pthread_mutex_unlock(&storage_files_mu);
    if (!ok) unlinkat(dir, tmp, 0);
    close(dir);
}

// Ancestor walks can reuse a completed Home subtree. Its directory rows
// must travel with its byte count or a later drill would walk Home again.
static void storage_graft(StorageTree *tree, uint32_t branch, const StorageBranch *rows, uint32_t len) {
    if (!len || branch >= tree->len || tree->rows[branch].inode != rows[0].inode ||
        tree->rows[branch].bytes != rows[0].bytes || tree->rows[branch].count != rows[0].count ||
        len - 1 > STORAGE_INDEX_MAX - tree->len) return;
    uint32_t offset = tree->len - 1;
    for (uint32_t i = 1; i < len; i++) {
        StorageBranch child = rows[i];
        if (child.parent >= i) return;
        child.parent = child.parent ? offset + child.parent : branch;
        tree->rows[offset + i] = child;
    }
    tree->len = offset + len;
}

static StorageListing *storage_file_read(int fd, uint64_t profile, dev_t device, uint64_t inode,
                                         StorageTree *tree, uint32_t branch) {
    StorageHeader h;
    struct stat st;
    StorageListing *out = nil;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == getuid() && (st.st_mode & 0777) == 0600 &&
        st.st_nlink == 1 && read(fd, &h, sizeof(h)) == sizeof(h) && h.version == 1 && h.magic == storage_magic &&
        h.profile == profile && h.owner == getuid() && h.device == device && h.stamp > 0 && h.stamp <= time(NULL) &&
        h.len && h.len <= STORAGE_INDEX_MAX && (uint64_t)st.st_size == sizeof(h) + h.len * sizeof(StorageBranch)) {
        size_t bytes = h.len * sizeof(StorageBranch);
        StorageBranch *rows = storage_rows_alloc(h.len);
        if (rows && read(fd, rows, bytes) == (ssize_t)bytes) {
            unsigned char digest[CC_SHA256_DIGEST_LENGTH];
            storage_digest(h, rows, digest);
            if (!memcmp(digest, h.digest, sizeof(digest))) {
                if (tree) {
                    if (rows[0].inode == inode) storage_graft(tree, branch, rows, h.len);
                }
                else {
                    out = storage_listing(rows, h.len, inode, h.stamp);
                    out.preview = h.session != storage_session() || h.stamp + 900 <= time(NULL) ||
                                  rows[0].inode == inode || out.branch.skipped;
                }
            }
        }
        storage_rows_release(rows, h.len);
    }
    close(fd);
    return out;
}

// Probe root identities before loading a potentially 240 MB directory table.
// The walk cannot cross devices or descend past depth 256. A failed parent
// lookup is inconclusive, so retain the old full search in that case.
static size_t storage_ancestor_ids(int root, dev_t device, uint64_t inode, uint64_t ids[258]) {
    ids[0] = inode;
    if (root < 0) return 1; // splice: only a matching tree root can be grafted
    size_t n = 1;
    int cur = root;
    while (n <= 256) {
        int parent = openat(cur, "..", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (cur != root) close(cur);
        cur = parent;
        struct stat st;
        if (cur < 0 || fstat(cur, &st)) {
            if (cur >= 0) close(cur);
            return 0;
        }
        storage_resolve_real_id(cur, &st);
        if (st.st_dev != device || st.st_ino == ids[n - 1]) break;
        ids[n++] = st.st_ino;
    }
    if (cur != root) close(cur);
    // A firmlink's logical parent can be on the system volume instead of Data.
    struct stat data;
    if (!fstatat(AT_FDCWD, "/System/Volumes/Data", &data, AT_REALDEV | AT_SYMLINK_NOFOLLOW) && data.st_dev == device)
        ids[n++] = data.st_ino;
    return n;
}

static StorageListing *storage_tree_read(dev_t device, uint64_t inode, int root, StorageTree *tree, uint32_t branch) {
    uint64_t profile;
    int dir = storage_data_dir(&profile);
    if (dir < 0) return nil;
    StorageFile files[STORAGE_ROOTS] = {0};
    storage_files(dir, files);
    uint64_t ids[258];
    size_t n = files[0].size ? storage_ancestor_ids(root, device, inode, ids) : 0;
    StorageListing *out = nil;
    uint32_t before = tree ? tree->len : 0;
    for (int i = 0; i < STORAGE_ROOTS; i++) {
        if (!files[i].size) continue;
        int fd = openat(dir, files[i].name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
        if (fd < 0) continue;
        uint64_t saved;
        if (n && pread(fd, &saved, sizeof(saved), sizeof(StorageHeader)) == sizeof(saved)) {
            size_t j = 0;
            while (j < n && ids[j] != saved) j++;
            if (j == n) { close(fd); continue; }
        }
        out = storage_file_read(fd, profile, device, inode, tree, branch);
        if (out || (tree && tree->len != before)) break;
    }
    close(dir);
    return out;
}

static bool storage_clear_index(void) {
    storage_cache_invalidate_path(@"/");
    uint64_t profile;
    int dir = storage_data_dir(&profile);
    if (dir < 0) return false;
    bool ok = true;
    pthread_mutex_lock(&storage_files_mu);
    StorageFile files[STORAGE_ROOTS] = {0};
    storage_files(dir, files);
    for (int i = 0; i < STORAGE_ROOTS; i++) {
        if (unlinkat(dir, files[i].name, 0) && errno != ENOENT) ok = false;
    }
    pthread_mutex_unlock(&storage_files_mu);
    close(dir);
    return ok;
}
