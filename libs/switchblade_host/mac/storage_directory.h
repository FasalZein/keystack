// Physical, descriptor-relative directory cursor. Like Blood walk's darwin_bulk,
// request the metadata for a whole batch instead of stat'ing each path.
#pragma once
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/attr.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <unistd.h>

enum { STORAGE_BULK_BUF_SIZE = 65536 };

typedef struct {
    const char *name;
    uint64_t bytes, clone_id, shared;
    ino_t inode;
    dev_t device;
    bool folder, regular, linked, mount, dataless, checked;
} StorageLeaf;

// The walk asks only for the clone id; the extent flags cost about a fifth of
// a scan and are read only for the files a Trash question names.
enum { STORAGE_FORK_WALK = ATTR_CMNEXT_CLONEID, STORAGE_FORK_SHARED = ATTR_CMNEXT_CLONEID | ATTR_CMNEXT_EXT_FLAGS };

#include "dataless_mac.h"

// Skip cloud-only folders before opening them; dataless files are never opened
// and keep their reported on-disk allocation (typically 0).
static bool storage_leaf_skip_dataless(const StorageLeaf *leaf) {
    return leaf->folder && leaf->dataless;
}

// Resolve the underlying device and file ID so root identity matches
// getattrlistbulk's FSOPT_RETURN_REALDEV across APFS volume groups.
static void storage_resolve_real_id(int fd, struct stat *base) {
    struct attrlist req = {
        .bitmapcount = ATTR_BIT_MAP_COUNT,
        .commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_DEVID | ATTR_CMN_FILEID,
    };
    uint8_t buf[sizeof(uint32_t) + sizeof(attribute_set_t) + sizeof(dev_t) + sizeof(uint64_t)];
    if (fgetattrlist(fd, &req, buf, sizeof(buf), FSOPT_RETURN_REALDEV) != 0) return;
    uint32_t len = 0;
    memcpy(&len, buf, sizeof(len));
    if (len < sizeof(uint32_t) + sizeof(attribute_set_t) || len > sizeof(buf)) return;
    attribute_set_t ret;
    memcpy(&ret, buf + sizeof(uint32_t), sizeof(ret));
    const uint8_t *p = buf + sizeof(uint32_t) + sizeof(ret);
    const uint8_t *end = buf + len;
    if ((ret.commonattr & ATTR_CMN_DEVID) && (size_t)(end - p) >= sizeof(dev_t)) {
        memcpy(&base->st_dev, p, sizeof(dev_t));
        p += sizeof(dev_t);
    }
    if ((ret.commonattr & ATTR_CMN_FILEID) && (size_t)(end - p) >= sizeof(uint64_t)) {
        uint64_t ino = 0;
        memcpy(&ino, p, sizeof(ino));
        base->st_ino = (ino_t)ino;
    }
}

// Reject a dataless scan root before open, and recheck after fstat across a race.
static int storage_open_root(const char *path, int flags, struct stat *base) {
    if (lstat(path, base) == 0 && S_ISDIR(base->st_mode) && g2_flags_dataless(base->st_flags)) {
        errno = EDEADLK;
        return -1;
    }
    int fd = open(path, flags);
    if (fd < 0) return -1;
    if (fstat(fd, base) != 0) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    if (g2_flags_dataless(base->st_flags)) {
        close(fd);
        errno = EDEADLK;
        return -1;
    }
    storage_resolve_real_id(fd, base);
    return fd;
}

static bool storage_stat_leaf(int fd, const char *name, StorageLeaf *leaf) {
    struct stat st;
    errno = 0;
    if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW | AT_REALDEV) != 0) return false;
    *leaf = (StorageLeaf){
        .name = name, .bytes = st.st_blocks > 0 ? (uint64_t)st.st_blocks * 512 : 0,
        .shared = st.st_nlink > 1 && st.st_blocks > 0 ? (uint64_t)st.st_blocks * 512 : 0,
        .inode = st.st_ino, .device = st.st_dev, .folder = S_ISDIR(st.st_mode), .regular = S_ISREG(st.st_mode),
        .linked = st.st_nlink > 1, .mount = (st.st_flags & SF_FIRMLINK) != 0,
        .dataless = g2_flags_dataless(st.st_flags),
    };
    return true;
}

// Darwin packs attributes in bitmap order on four-byte boundaries, omitting
// unsupported fields. An incomplete record with a usable name gets one stat.
static bool storage_decode_leaf(int fd, const uint8_t *p, const uint8_t *end, StorageLeaf *leaf) {
#define READ_ATTR(field) do { \
    if ((size_t)(end - p) < sizeof(field)) { errno = 0; return false; } \
    memcpy(&(field), p, sizeof(field)); p += sizeof(field); \
} while (0)
    attribute_set_t attrs;
    READ_ATTR(attrs);
    attrgroup_t common = attrs.commonattr;
    uint32_t error = 0;
    if (common & ATTR_CMN_ERROR) READ_ATTR(error);
    if (!(common & ATTR_CMN_NAME)) { errno = 0; return false; }
    const uint8_t *base = p;
    attrreference_t ref;
    READ_ATTR(ref);
    if (ref.attr_dataoffset < (int)sizeof(ref) || (size_t)ref.attr_dataoffset > (size_t)(end - base)) { errno = 0; return false; }
    const char *name = (const char *)(base + ref.attr_dataoffset);
    size_t len = ref.attr_length;
    if (len < 2 || len > (size_t)((const char *)end - name) || name[len - 1] != 0) { errno = 0; return false; }
    const attrgroup_t required = ATTR_CMN_DEVID | ATTR_CMN_OBJTYPE | ATTR_CMN_FLAGS | ATTR_CMN_FILEID;
    if (error || (common & required) != required) return storage_stat_leaf(fd, name, leaf);
    dev_t device;
    uint32_t type, flags, mounted = 0, links = 1;
    uint64_t inode;
    off_t bytes = 0;
    READ_ATTR(device);
    READ_ATTR(type);
    READ_ATTR(flags);
    READ_ATTR(inode);
    if (type == VDIR) {
        if (!(attrs.dirattr & ATTR_DIR_MOUNTSTATUS)) return storage_stat_leaf(fd, name, leaf);
        READ_ATTR(mounted);
        if (!(attrs.dirattr & ATTR_DIR_ALLOCSIZE)) return storage_stat_leaf(fd, name, leaf);
        READ_ATTR(bytes);
    } else {
        const attrgroup_t needed = ATTR_FILE_LINKCOUNT | ATTR_FILE_ALLOCSIZE;
        if (!type || (attrs.fileattr & needed) != needed) return storage_stat_leaf(fd, name, leaf);
        READ_ATTR(links);
        READ_ATTR(bytes);
    }
    uint64_t clone_id = 0;
    uint64_t extent_flags = 0;
    if (attrs.forkattr & ATTR_CMNEXT_CLONEID) READ_ATTR(clone_id);
    bool checked = (attrs.forkattr & ATTR_CMNEXT_EXT_FLAGS) != 0;
    if (checked) READ_ATTR(extent_flags);
#undef READ_ATTR
    // APFS gives a data stream a new clone id when a copy diverges, so the id
    // alone names one allocation: totals count each id once. Sharing with
    // files outside the walk needs the extent flags: without them only hard
    // links are known shared, and Trash promises stay "up to" until checked.
    bool pure_clone = (extent_flags & EF_SHARES_ALL_BLOCKS) != 0;
    *leaf = (StorageLeaf){
        .name = name, .bytes = bytes > 0 ? (uint64_t)bytes : 0, .inode = inode,
        .clone_id = type != VREG ? 0 : !checked || pure_clone ? clone_id : 0,
        .shared = type != VREG || bytes <= 0 ? 0 : links > 1 || pure_clone ? (uint64_t)bytes :
            (extent_flags & EF_MAY_SHARE_BLOCKS) ? (uint64_t)bytes : 0,
        .checked = checked,
        .device = device, .folder = type == VDIR, .regular = type == VREG, .linked = links > 1,
        .mount = mounted != 0 || (flags & SF_FIRMLINK) != 0,
        .dataless = g2_flags_dataless(flags),
    };
    return true;
}

// The identity that charges a file once, or 0 when it cannot be shared: the
// clone id of a regular file, or the inode of a hard link without one.
static inline uint64_t storage_leaf_key(const StorageLeaf *leaf) {
    if (!leaf->regular || !(leaf->linked || leaf->clone_id)) return 0;
    return leaf->clone_id ?: (uint64_t)leaf->inode;
}

typedef bool (^StorageVisit)(const StorageLeaf *leaf);

// A volume may reject bulk attributes entirely. Use this only before the
// first successful batch, so switching methods never charges an item twice.
static bool storage_read_plain(int fd, StorageVisit visit) {
    int copy = dup(fd);
    if (copy < 0) return false;
    DIR *dir = fdopendir(copy);
    if (!dir) { int err = errno; close(copy); errno = err; return false; }
    bool ok = true;
    int err = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(dir);
        if (!e) { err = errno; ok = err == 0; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        StorageLeaf leaf;
        if (!visit(storage_stat_leaf(fd, e->d_name, &leaf) ? &leaf : NULL)) break;
    }
    closedir(dir);
    if (!ok) errno = err;
    return ok;
}

static bool storage_read_directory_fork(int fd, uint8_t *buf, size_t cap, attrgroup_t fork, StorageVisit visit) {
    struct attrlist req = {
        .bitmapcount = ATTR_BIT_MAP_COUNT,
        .commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_ERROR | ATTR_CMN_NAME |
                      ATTR_CMN_DEVID | ATTR_CMN_OBJTYPE | ATTR_CMN_FLAGS | ATTR_CMN_FILEID,
        .dirattr = ATTR_DIR_MOUNTSTATUS | ATTR_DIR_ALLOCSIZE,
        .fileattr = ATTR_FILE_LINKCOUNT | ATTR_FILE_ALLOCSIZE,
        .forkattr = fork,
    };
    bool first = true, ok = true;
    int err = 0;
    for (;;) {
        errno = 0;
        int n = getattrlistbulk(fd, &req, buf, cap, FSOPT_NOFOLLOW | FSOPT_RETURN_REALDEV | FSOPT_ATTR_CMN_EXTENDED);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            // EDEADLK means a dataless folder refused materialization, not an
            // unsupported bulk-attribute volume; do not retry through readdir.
            ok = first && errno != EDEADLK && storage_read_plain(fd, visit);
            if (!ok) err = errno;
            break;
        }
        if (!n) break;
        first = false;
        const uint8_t *p = buf;
        for (int i = 0; i < n; i++) {
            uint32_t size;
            if ((size_t)(buf + cap - p) < sizeof(size)) { ok = false; err = 0; goto done; }
            memcpy(&size, p, sizeof(size));
            if (size < sizeof(size) || size > (size_t)(buf + cap - p)) { ok = false; err = 0; goto done; }
            StorageLeaf leaf;
            bool valid = storage_decode_leaf(fd, p + sizeof(size), p + size, &leaf);
            p += size;
            if (valid && (!strcmp(leaf.name, ".") || !strcmp(leaf.name, ".."))) continue;
            if (!visit(valid ? &leaf : NULL)) goto done;
        }
    }
done:
    if (!ok) errno = err;
    return ok;
}

static inline bool storage_read_directory_buf(int fd, uint8_t *buf, size_t cap, StorageVisit visit) {
    return storage_read_directory_fork(fd, buf, cap, STORAGE_FORK_WALK, visit);
}

static inline bool storage_read_directory(int fd, StorageVisit visit) {
    uint8_t *buf = malloc(STORAGE_BULK_BUF_SIZE);
    if (!buf) return false;
    bool ok = storage_read_directory_buf(fd, buf, STORAGE_BULK_BUF_SIZE, visit);
    int err = errno;
    free(buf);
    if (!ok) errno = err;
    return ok;
}
