// The launcher's own hands in a folder an extension was allowed to use. Everything goes through an
// open handle: the caller asks for the real name of what was opened and judges that, so nothing that
// is swapped between the question and the act can lead anywhere else. Never follows a link below the
// trusted start (the person's home). Safe on any thread: no state but a counter.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { KS_DENIED = -1, KS_MISSING = -2, KS_IO = -3, KS_TOO_BIG = -4, KS_EXISTS = -5, KS_FULL = -6, KS_AWAY = -7, KS_UNSAFE = -8 };
// What a folder is, told by what lies in it (folder_native_kind).
enum { KS_HOME = 1, KS_APP_DATA = 2, KS_SYSTEM = 4 };
enum { KS_PATH_MAX = 4096, KS_NAME_MAX = 255 };

// One row of a listing: 'd' or 'f', eight bytes of size (little endian), the name, a zero.
static bool put_row(uint8_t *out, uint64_t cap, uint64_t *at, bool dir, uint64_t size, const char *name, size_t n) {
    if (n + 10 > cap - *at) return false;
    out[(*at)++] = dir ? 'd' : 'f';
    for (int i = 0; i < 8; i++) out[(*at)++] = (uint8_t)(size >> (8 * i));
    memcpy(out + *at, name, n);
    *at += n;
    out[(*at)++] = 0;
    return true;
}

static bool plain_part(const char *part, size_t n) {
    return n && n <= KS_NAME_MAX && !(n == 1 && part[0] == '.') && !(n == 2 && part[0] == '.' && part[1] == '.');
}

// The caller's way to ask for one name in the folder: 'd' a folder, 'f' a file, 0 anything else.
typedef char (*ks_look)(const void *folder, const char *name);

static bool any_of(ks_look look, const void *in, char kind, const char *const *names) {
    for (; *names; names++) if (look(in, *names) == kind) return true;
    return false;
}

static bool two_of(ks_look look, const void *in, const char *const *names) {
    int found = 0;
    for (; *names && found < 2; names++) found += look(in, *names) == 'd';
    return found == 2;
}

// Is it a copy of a Library, also a partial one? Names only a Library has weigh two, words a project or a person
// may use weigh one, and three make it one. So no single name closes a folder, nor do two plain words.
static bool library_of(ks_look look, const void *in) {
    static const char *const its_own[] = {"Accounts", "Biome", "IdentityServices", "Suggestions", "Group Containers", "Saved Application State", "Mobile Documents",
        "HTTPStorages", "Preferences", "Cookies", "Caches", "Calendars", "Keyboards", NULL};
    static const char *const words[] = {"Messages", "Mail", "Containers", "Safari", "WebKit", "Photos", NULL};
    int weight = 0;
    for (const char *const *n = its_own; *n && weight < 3; n++) if (look(in, *n) == 'd') weight += 2;
    for (const char *const *n = words; *n && weight < 3; n++) if (look(in, *n) == 'd') weight++;
    return weight >= 3;
}

static int64_t kind_of(ks_look look, const void *in) {
    static const char *const app_data[] = {"Application Support", "LaunchAgents", "LaunchDaemons", "Keychains", NULL};
    // One of these alone can be a person's own folder (a trip); two are app data.
    static const char *const roaming[] = {"Roaming", "Local", "LocalLow", NULL};
    static const char *const own[] = {"Desktop", "Documents", "Downloads", NULL};
    static const char *const home_dirs[] = {"AppData", ".ssh", NULL};
    static const char *const home_files[] = {"NTUSER.DAT", ".CFUserTextEncoding", ".profile", ".bashrc", ".bash_profile", ".bash_history",
        ".zshrc", ".zprofile", ".zsh_history", NULL};
    static const char *const mac[] = {"Library", "Users", NULL};
    static const char *const windows[] = {"Users", "Program Files", NULL};
    int64_t kind = 0;
    if (any_of(look, in, 'd', app_data) || library_of(look, in) || two_of(look, in, roaming)) kind |= KS_APP_DATA;
    if ((look(in, "Library") == 'd' && any_of(look, in, 'd', own)) || any_of(look, in, 'd', home_dirs) || any_of(look, in, 'f', home_files)) kind |= KS_HOME;
    if ((look(in, "System") == 'd' && any_of(look, in, 'd', mac)) || (look(in, "Windows") == 'd' && any_of(look, in, 'd', windows)) ||
        (look(in, "etc") == 'd' && look(in, "usr") == 'd')) kind |= KS_SYSTEM;
    return kind;
}

#ifndef _WIN32
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <strings.h>
#ifdef __APPLE__
#include <stdlib.h>
#include <sys/acl.h>
#include <sys/mount.h>
#else
#include <sys/xattr.h>
#endif
#ifdef __linux__
#include <sys/syscall.h>
#endif

// A test defines these to make a full disk or a failing rename without one.
#ifndef KS_WRITE
#define KS_WRITE write
#endif

static bool cannot(int code) { return code == ENOTSUP || code == EOPNOTSUPP || code == ENOSYS; }

static int64_t why(void) {
    if (cannot(errno)) return KS_UNSAFE;
    switch (errno) {
        case ENOENT: return KS_MISSING;
        case EACCES: case EPERM: case ELOOP: case ENOTDIR: case EROFS: case EISDIR: return KS_DENIED;
        case ENAMETOOLONG: case EILSEQ: case EINVAL: return KS_DENIED;
        case EEXIST: case ENOTEMPTY: return KS_EXISTS;
        case ENOSPC: case EDQUOT: case EFBIG: return KS_FULL;
        default: return KS_IO;
    }
}

static bool real_name(int fd, uint8_t *out, uint64_t cap) {
    if (cap < KS_PATH_MAX + 1) return false;
#ifdef __APPLE__
    return fcntl(fd, F_GETPATH, out) == 0;
#else
    char link[64];
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    ssize_t n = readlink(link, (char *)out, KS_PATH_MAX);
    if (n <= 0 || n >= KS_PATH_MAX || out[0] != '/') return false;
    out[n] = 0;
    return true;
#endif
}

// Opens path; its first `trusted` bytes as they are, every part after them without following a link.
int64_t folder_native_open(const uint8_t *path, uint64_t len, uint64_t trusted, uint64_t folder, uint8_t *real, uint64_t cap) {
    char name[KS_PATH_MAX];
    if (!len || len >= sizeof name || trusted > len || path[0] != '/' || memchr(path, 0, len) ||
        (trusted && trusted < len && path[trusted] != '/')) return KS_DENIED;
    memcpy(name, path, len);
    name[len] = 0;
    const int flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    char start[KS_PATH_MAX];
    memcpy(start, name, trusted);
    start[trusted] = 0;
    int fd = open(trusted ? start : "/", flags | O_DIRECTORY);
    if (fd < 0) return why();
    char *part = name + (trusted ? trusted : 0);
    while (*part == '/') part++;
    bool leaf = *part == 0;
    while (*part) {
        char *slash = strchr(part, '/');
        size_t n = slash ? (size_t)(slash - part) : strlen(part);
        if (slash) *slash = 0;
        if (!plain_part(part, n)) { close(fd); return KS_DENIED; }
        leaf = !slash;
        int next = openat(fd, part, flags | O_NOFOLLOW | (slash || folder ? O_DIRECTORY : 0));
        int64_t code = next < 0 ? why() : 0;
        close(fd);
        if (next < 0) return code;
        fd = next;
        if (!slash) break;
        part = slash + 1;
    }
    struct stat st;
    int64_t code = !leaf || fstat(fd, &st) ? KS_IO : (folder ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) ? 0 : KS_DENIED;
    if (!code && !real_name(fd, real, cap)) code = KS_IO;
    if (code) { close(fd); return code; }
    return fd;
}

void folder_native_close(int64_t handle) { if (handle >= 0) close((int)handle); }

static char look_at(const void *folder, const char *name) {
    struct stat st;
    if (fstatat(*(const int *)folder, name, &st, AT_SYMLINK_NOFOLLOW)) return 0;
    return S_ISDIR(st.st_mode) ? 'd' : S_ISREG(st.st_mode) ? 'f' : 0;
}

// `path` is the real name of a folder. Below zero when it cannot be looked at: the caller refuses then.
int64_t folder_native_kind(const uint8_t *path, uint64_t len) {
    char name[KS_PATH_MAX];
    if (!len || len >= sizeof name || path[0] != '/' || memchr(path, 0, len)) return KS_DENIED;
    memcpy(name, path, len);
    name[len] = 0;
    int fd = open(name, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0) return why();
    int64_t kind = kind_of(look_at, &fd);
    close(fd);
    return kind;
}

static bool below(const char *path, const char *mount) {
    size_t n = strlen(mount);
    return n > 1 && !strncasecmp(path, mount, n) && (path[n] == 0 || path[n] == '/');
}

// 1 when the folder lies on a disk of another computer, which may not answer for minutes. Told from the list of
// disks alone: nothing on the way to the folder is touched.
int64_t folder_native_far(const uint8_t *path, uint64_t len) {
    char name[KS_PATH_MAX];
    if (!len || len >= sizeof name || memchr(path, 0, len)) return 0;
    memcpy(name, path, len);
    name[len] = 0;
    int64_t far = 0;
#ifdef __APPLE__
    int count = getfsstat(NULL, 0, MNT_NOWAIT);
    if (count <= 0) return 0;
    count += 8;
    struct statfs *disks = calloc((size_t)count, sizeof *disks);
    if (!disks) return 0;
    count = getfsstat(disks, count * (int)sizeof *disks, MNT_NOWAIT);
    for (int i = 0; i < count; i++) if (!(disks[i].f_flags & MNT_LOCAL) && below(name, disks[i].f_mntonname)) far = 1;
    free(disks);
#elif defined(__linux__)
    static const char *const kinds[] = {"nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "afs", "ceph", "autofs", "davfs", "fuse.sshfs", "fuse.rclone", "fuse.gvfsd-fuse", "fuse.davfs2", NULL};
    FILE *list = fopen("/proc/self/mounts", "re");
    char line[KS_PATH_MAX * 2], where[KS_PATH_MAX], kind[64];
    while (list && fgets(line, sizeof line, list)) {
        if (sscanf(line, "%*s %4095s %63s", where, kind) != 2) continue;
        // A space in a name stands there as \040.
        for (char *from = where, *to = where;; from++, to++) {
            if (!strncmp(from, "\\040", 4)) { *to = ' '; from += 3; } else *to = *from;
            if (!*to) break;
        }
        for (const char *const *k = kinds; *k; k++) if (!strcmp(kind, *k) && below(name, where)) far = 1;
    }
    if (list) fclose(list);
#endif
    return far;
}

int64_t folder_native_read(int64_t handle, uint8_t *out, uint64_t cap) {
    struct stat st;
    if (fstat((int)handle, &st) || !S_ISREG(st.st_mode)) return KS_DENIED;
    if ((uint64_t)st.st_size >= cap) return KS_TOO_BIG;
#ifdef SF_DATALESS
    // Only its name is on this Mac: reading would wait for the network.
    if (st.st_flags & SF_DATALESS) return KS_AWAY;
#endif
    if (lseek((int)handle, 0, SEEK_SET)) return KS_IO;
    uint64_t at = 0;
    // One byte more than the size says: a file that grows meanwhile is refused, never cut.
    while (at < cap) {
        ssize_t n = read((int)handle, out + at, cap - at);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return KS_IO;
        if (n == 0) return (int64_t)at;
        at += (uint64_t)n;
    }
    return KS_TOO_BIG;
}

int64_t folder_native_list(int64_t handle, uint64_t most, uint8_t *out, uint64_t cap) {
    int copy = openat((int)handle, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (copy < 0) return why();
    DIR *dir = fdopendir(copy);
    if (!dir) { close(copy); return KS_IO; }
    uint64_t at = 0, seen = 0;
    int64_t code = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(dir);
        if (!e) { if (errno) code = KS_IO; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (++seen > most) { code = KS_TOO_BIG; break; }
        if (e->d_name[0] == '.') continue;
        struct stat st;
        if (fstatat(dirfd(dir), e->d_name, &st, AT_SYMLINK_NOFOLLOW)) continue;
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        if (!put_row(out, cap, &at, S_ISDIR(st.st_mode), S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size, e->d_name, strlen(e->d_name))) {
            code = KS_TOO_BIG;
            break;
        }
    }
    closedir(dir);
    return code ? code : (int64_t)at;
}

static int64_t put_all(int fd, const uint8_t *data, uint64_t size) {
    for (uint64_t at = 0; at < size;) {
        ssize_t n = KS_WRITE(fd, data + at, size - at);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n ? why() : KS_FULL;
        at += (uint64_t)n;
    }
    return fsync(fd) ? why() : 0;
}

// The new file gets the group, the rights and the access list of the old one while it is still empty.
static int64_t same_rights(int dir, const char *to, const struct stat *old, int fd, const struct stat *made) {
    mode_t mode = old->st_mode & 0666;
    // A group we may not give: what was meant for the old group is not for another one.
    if (made->st_gid != old->st_gid && fchown(fd, (uid_t)-1, old->st_gid)) mode &= ~(mode_t)060;
    if (fchmod(fd, mode)) return why();
    int from = openat(dir, to, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (from < 0) return why();
    int64_t code = 0;
#ifdef __APPLE__
    acl_t was = acl_get_fd_np(from, ACL_TYPE_EXTENDED), now = acl_get_fd_np(fd, ACL_TYPE_EXTENDED);
    if (was || now) {
        acl_t want = was ? was : acl_init(1);
        if (!want || acl_set_fd_np(fd, want, ACL_TYPE_EXTENDED)) code = KS_IO;
        if (want && !was) acl_free(want);
    }
    if (was) acl_free(was);
    if (now) acl_free(now);
#else
    static const char list[] = "system.posix_acl_access";
    char acl[4096];
    ssize_t n = fgetxattr(from, list, acl, sizeof acl);
    if (n > 0 ? fsetxattr(fd, list, acl, (size_t)n, 0) != 0 : n < 0 && errno != ENODATA && !cannot(errno)) code = KS_IO;
    // One the folder gave the new file, and the old one does not have. A disk without lists has none to take.
    if (n <= 0 && !code) (void)!fremovexattr(fd, list);
#endif
    close(from);
    return code;
}

// Asked only on a disk that shows every file as a program: does it begin like one?
static bool begins_as_program(int dir, const char *name) {
    static const uint8_t starts[][4] = {{0x7f, 'E', 'L', 'F'}, {0xcf, 0xfa, 0xed, 0xfe}, {0xce, 0xfa, 0xed, 0xfe}, {0xca, 0xfe, 0xba, 0xbe}, {0xca, 0xfe, 0xba, 0xbf}};
    uint8_t head[4] = {0};
    int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return true;
    ssize_t n = read(fd, head, sizeof head);
    close(fd);
    if (n < 0 || (n > 1 && (!memcmp(head, "#!", 2) || !memcmp(head, "MZ", 2)))) return true;
    for (size_t i = 0; i < sizeof starts / sizeof *starts; i++) if (n == 4 && !memcmp(head, starts[i], 4)) return true;
    return false;
}

// For a disk that can neither rename without replacing nor give a second name (exFAT): the name itself
// is made new, which fails when it is taken, and filled. Pulling the disk out meanwhile can leave a part of
// this new file; an older file is never touched.
static int64_t write_new(int dir, const char *to, const uint8_t *data, uint64_t size) {
    int fd = openat(dir, to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return why();
    int64_t code = put_all(fd, data, size);
    struct stat ours, there;
    if (code && !fstat(fd, &ours) && !fstatat(dir, to, &there, AT_SYMLINK_NOFOLLOW) && ours.st_ino == there.st_ino && ours.st_dev == there.st_dev) unlinkat(dir, to, 0);
    if (close(fd) && !code) code = why();
    return code;
}

// Never over an existing file, also when one appears at this moment. 1: this disk has no way to do it.
static int publish_new(int dir, const char *from, const char *to) {
#ifdef __APPLE__
    if (!renameatx_np(dir, from, dir, to, RENAME_EXCL)) return 0;
#elif defined(SYS_renameat2)
    if (!syscall(SYS_renameat2, dir, from, dir, to, 1u /* RENAME_NOREPLACE */)) return 0;
#else
    errno = ENOSYS;
#endif
    if (!cannot(errno) && errno != EINVAL) return -1;
    // A disk without that call: a second name fails as well when the name is taken.
    if (linkat(dir, from, dir, to, 0)) return cannot(errno) || errno == EPERM || errno == EINVAL || errno == EMLINK ? 1 : -1;
    unlinkat(dir, from, 0);
    return 0;
}

int64_t folder_native_put(int64_t handle, const uint8_t *name, uint64_t len, const uint8_t *data, uint64_t size, uint64_t replace) {
    char to[KS_NAME_MAX + 1], from[64];
    if (!plain_part((const char *)name, len) || memchr(name, 0, len) || memchr(name, '/', len)) return KS_DENIED;
    memcpy(to, name, len);
    to[len] = 0;
    int dir = (int)handle;
    struct stat old, made;
    bool over = false;
    if (!fstatat(dir, to, &old, AT_SYMLINK_NOFOLLOW)) {
        if (!replace) return KS_EXISTS;
        // A link, a folder, a program (asked below) or a file made read-only is not ours to replace.
        if (!S_ISREG(old.st_mode) || !(old.st_mode & S_IWUSR)) return KS_DENIED;
        over = true;
    } else if (errno != ENOENT) return why();
    static _Atomic unsigned counter;
    int fd = -1;
    for (int i = 0; i < 16 && fd < 0; i++) {
        snprintf(from, sizeof from, ".keystack-%ld-%u.tmp", (long)getpid(), counter++);
        fd = openat(dir, from, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, over ? 0600 : 0644);
        if (fd < 0 && errno != EEXIST) return why();
    }
    if (fd < 0) return KS_IO;
    int64_t code = fstat(fd, &made) ? why() : 0;
    // We never ask for the right to run: a disk that shows it on our file keeps no rights at all (exFAT, FAT32).
    bool bare = !code && (made.st_mode & 0111);
    if (!code && over && (old.st_mode & 0111) && (!bare || begins_as_program(dir, to))) code = KS_DENIED;
    if (!code && over && !bare) code = same_rights(dir, to, &old, fd, &made);
    if (!code) code = put_all(fd, data, size);
    if (close(fd) && !code) code = why();
    bool again = false;
    if (!code && replace && renameat(dir, from, dir, to)) code = why();
    if (!code && !replace) {
        int put = publish_new(dir, from, to);
        if (put < 0) code = why();
        again = put > 0;
    }
    if (code || again) unlinkat(dir, from, 0);
    return again ? write_new(dir, to, data, size) : code;
}
#else
#include <windows.h>
#include <stdlib.h>
#include <wchar.h>

static int64_t why(void) {
    switch (GetLastError()) {
        case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return KS_MISSING;
        case ERROR_ACCESS_DENIED: case ERROR_INVALID_NAME: case ERROR_WRITE_PROTECT: case ERROR_FILENAME_EXCED_RANGE: return KS_DENIED;
        case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: return KS_EXISTS;
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: case ERROR_DISK_QUOTA_EXCEEDED: return KS_FULL;
        case ERROR_NOT_SUPPORTED: case ERROR_INVALID_FUNCTION: return KS_UNSAFE;
        default: return KS_IO;
    }
}

static int wide(const uint8_t *text, uint64_t len, wchar_t *out, int cap) {
    if (!len || len >= KS_PATH_MAX || memchr(text, 0, len)) return 0;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)text, (int)len, out, cap - 1);
    if (n <= 0) return 0;
    out[n] = 0;
    for (int i = 0; i < n; i++) if (out[i] == L'/') out[i] = L'\\';
    return n;
}

// The long name of an open handle, without the \\?\ in front and with forward slashes.
static bool real_name(HANDLE file, uint8_t *out, uint64_t cap) {
    wchar_t *name = malloc(KS_PATH_MAX * sizeof *name);
    if (!name) return false;
    DWORD n = GetFinalPathNameByHandleW(file, name, KS_PATH_MAX, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    int got = 0;
    // A network folder answers \\?\UNC\..., which is no drive: refused.
    if (n > 6 && n < KS_PATH_MAX && !wcsncmp(name, L"\\\\?\\", 4) && name[5] == L':') {
        for (DWORD i = 4; i < n; i++) if (name[i] == L'\\') name[i] = L'/';
        got = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name + 4, -1, (char *)out, (int)cap, NULL, NULL);
    }
    free(name);
    return got > 0;
}

int64_t folder_native_open(const uint8_t *path, uint64_t len, uint64_t trusted, uint64_t folder, uint8_t *real, uint64_t cap) {
    wchar_t *name = malloc(KS_PATH_MAX * sizeof *name);
    if (!name) return KS_IO;
    HANDLE held[64];
    int count = 0;
    int64_t code = KS_DENIED;
    HANDLE file = INVALID_HANDLE_VALUE;
    int n = wide(path, len, name, KS_PATH_MAX);
    int start = 3;
    if (trusted) {
        wchar_t *head = malloc(KS_PATH_MAX * sizeof *head);
        if (head) { int t = wide(path, trusted, head, KS_PATH_MAX); if (t > 3) start = t; free(head); }
    }
    if (n < 4 || name[1] != L':' || name[2] != L'\\' || start > n) goto done;
    // Every folder on the way stays open without sharing deletion: none can be renamed or swapped meanwhile.
    for (int i = start; i <= n; i++) {
        if (i != n && name[i] != L'\\') continue;
        if (i == start && start == 3) continue;
        if (count == 64) goto done;
        wchar_t save = name[i];
        name[i] = 0;
        bool leaf = i == n, home = i == start;
        HANDLE h = CreateFileW(name, leaf && !folder ? GENERIC_READ : (FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES),
            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | (home ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), NULL);
        name[i] = save;
        if (h == INVALID_HANDLE_VALUE) { code = why(); goto done; }
        BY_HANDLE_FILE_INFORMATION info;
        bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &info) &&
                  !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                  ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == (!leaf || folder != 0);
        if (!ok) { CloseHandle(h); code = KS_DENIED; goto done; }
        if (leaf) file = h; else held[count++] = h;
    }
    if (file != INVALID_HANDLE_VALUE && !real_name(file, real, cap)) { CloseHandle(file); file = INVALID_HANDLE_VALUE; code = KS_IO; }
done:
    while (count) CloseHandle(held[--count]);
    free(name);
    return file == INVALID_HANDLE_VALUE ? code : (int64_t)(intptr_t)file;
}

void folder_native_close(int64_t handle) { if (handle >= 0) CloseHandle((HANDLE)(intptr_t)handle); }

// A disk of another computer inside the home is a link here, and links are refused before they are followed.
int64_t folder_native_far(const uint8_t *path, uint64_t len) { (void)path; (void)len; return 0; }

typedef struct { wchar_t *name; int end; } KsLookIn;

static char look_at(const void *folder, const char *name) {
    const KsLookIn *in = folder;
    in->name[in->end] = L'\\';
    int n = MultiByteToWideChar(CP_UTF8, 0, name, -1, in->name + in->end + 1, 64);
    DWORD a = n > 0 ? GetFileAttributesW(in->name) : INVALID_FILE_ATTRIBUTES;
    // "Application Data" of an old home is a link: it counts as a folder.
    return a == INVALID_FILE_ATTRIBUTES ? 0 : (a & FILE_ATTRIBUTE_DIRECTORY) ? 'd' : 'f';
}

int64_t folder_native_kind(const uint8_t *path, uint64_t len) {
    wchar_t *name = malloc((KS_PATH_MAX + 80) * sizeof *name);
    if (!name) return KS_IO;
    int n = wide(path, len, name, KS_PATH_MAX);
    DWORD a = n > 3 ? GetFileAttributesW(name) : INVALID_FILE_ATTRIBUTES;
    int64_t code = KS_DENIED;
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) {
        KsLookIn in = {name, n};
        code = kind_of(look_at, &in);
    }
    free(name);
    return code;
}

int64_t folder_native_read(int64_t handle, uint8_t *out, uint64_t cap) {
    HANDLE file = (HANDLE)(intptr_t)handle;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size)) return KS_IO;
    if ((uint64_t)size.QuadPart >= cap || cap > MAXDWORD) return KS_TOO_BIG;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file, &info)) return KS_IO;
    // OFFLINE, RECALL_ON_OPEN, RECALL_ON_DATA_ACCESS: reading would wait for the network.
    if (info.dwFileAttributes & (0x1000 | 0x40000 | 0x400000)) return KS_AWAY;
    LARGE_INTEGER zero = {0};
    if (!SetFilePointerEx(file, zero, NULL, FILE_BEGIN)) return KS_IO;
    uint64_t at = 0;
    while (at < cap) {
        DWORD n = 0;
        if (!ReadFile(file, out + at, (DWORD)(cap - at), &n, NULL)) return KS_IO;
        if (!n) return (int64_t)at;
        at += n;
    }
    return KS_TOO_BIG;
}

int64_t folder_native_list(int64_t handle, uint64_t most, uint8_t *out, uint64_t cap) {
    HANDLE dir = (HANDLE)(intptr_t)handle;
    enum { ROOM = 65536 };
    uint8_t *buf = malloc(ROOM);
    if (!buf) return KS_IO;
    uint64_t at = 0, seen = 0;
    int64_t code = 0;
    for (FILE_INFO_BY_HANDLE_CLASS kind = FileIdBothDirectoryRestartInfo; !code; kind = FileIdBothDirectoryInfo) {
        if (!GetFileInformationByHandleEx(dir, kind, buf, ROOM)) {
            if (GetLastError() != ERROR_NO_MORE_FILES) code = why();
            break;
        }
        for (uint8_t *p = buf;;) {
            FILE_ID_BOTH_DIR_INFO *e = (FILE_ID_BOTH_DIR_INFO *)p;
            char name[KS_NAME_MAX * 4];
            int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, e->FileName, (int)(e->FileNameLength / 2), name, sizeof name, NULL, NULL);
            bool hidden = e->FileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT);
            bool dots = (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.');
            if (!dots && ++seen > most) { code = KS_TOO_BIG; break; }
            if (n > 0 && name[0] != '.' && !hidden) {
                bool folder = e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY;
                if (!put_row(out, cap, &at, folder, folder ? 0 : (uint64_t)e->EndOfFile.QuadPart, name, (size_t)n)) { code = KS_TOO_BIG; break; }
            }
            if (!e->NextEntryOffset) break;
            p += e->NextEntryOffset;
        }
    }
    free(buf);
    return code ? code : (int64_t)at;
}

int64_t folder_native_put(int64_t handle, const uint8_t *name, uint64_t len, const uint8_t *data, uint64_t size, uint64_t replace) {
    if (!plain_part((const char *)name, len) || memchr(name, '/', len) || memchr(name, '\\', len) || memchr(name, ':', len) || size > MAXDWORD) return KS_DENIED;
    wchar_t *to = malloc(KS_PATH_MAX * 2 * sizeof *to), *from = malloc(KS_PATH_MAX * 2 * sizeof *from), leaf[KS_NAME_MAX + 1];
    int64_t code = KS_IO;
    HANDLE file = INVALID_HANDLE_VALUE;
    PSECURITY_DESCRIPTOR rights = NULL;
    SECURITY_ATTRIBUTES same = {sizeof same, NULL, FALSE};
    if (!to || !from) goto done;
    int n = wide(name, len, leaf, KS_NAME_MAX + 1);
    // The held folder cannot move, so its long name stays right until the caller closes it.
    DWORD base = GetFinalPathNameByHandleW((HANDLE)(intptr_t)handle, to, KS_PATH_MAX, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || !base || base >= KS_PATH_MAX) { code = KS_DENIED; goto done; }
    memcpy(from, to, base * sizeof *to);
    to[base] = L'\\';
    memcpy(to + base + 1, leaf, ((size_t)n + 1) * sizeof *to);
    DWORD old = GetFileAttributesW(to);
    if (old != INVALID_FILE_ATTRIBUTES) {
        if (!replace) { code = KS_EXISTS; goto done; }
        if (old & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_HIDDEN)) { code = KS_DENIED; goto done; }
        // The new file is made with the access list of the old one. A disk without lists (exFAT, FAT32) has none.
        DWORD room = 0;
        GetFileSecurityW(to, DACL_SECURITY_INFORMATION, NULL, 0, &room);
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && room) {
            rights = malloc(room);
            if (!rights || !GetFileSecurityW(to, DACL_SECURITY_INFORMATION, rights, room, &room)) { code = KS_DENIED; goto done; }
            same.lpSecurityDescriptor = rights;
        } else if (GetLastError() != ERROR_NOT_SUPPORTED && GetLastError() != ERROR_INVALID_FUNCTION) { code = why(); goto done; }
    }
    static volatile LONG counter;
    for (int i = 0; i < 16 && file == INVALID_HANDLE_VALUE; i++) {
        _snwprintf(from + base, 64, L"\\.keystack-%lu-%ld.tmp", GetCurrentProcessId(), InterlockedIncrement(&counter));
        file = CreateFileW(from, GENERIC_WRITE, 0, rights ? &same : NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) { code = why(); goto done; }
    }
    if (file == INVALID_HANDLE_VALUE) goto done;
    code = 0;
    for (uint64_t at = 0; at < size && !code;) {
        DWORD put = 0;
        if (!WriteFile(file, data + at, (DWORD)(size - at), &put, NULL)) code = why();
        else if (!put) code = KS_FULL;
        at += put;
    }
    if (!code && !FlushFileBuffers(file)) code = why();
    CloseHandle(file);
    if (!code && !MoveFileExW(from, to, MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) code = why();
    if (code) DeleteFileW(from);
done:
    free(rights);
    free(to);
    free(from);
    return code;
}
#endif
