// Load exactly the reviewed executable, not a link to it or a path through a link.
// The launcher's program policy is enforced again immediately before argv dispatch.
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../libs/switchblade_host/ks_image_stamp.h"

// Per-thread and bounded. A hit still requires the full path, mode and ACL checks.
typedef struct { KsImageStamp stamp; uint8_t digest[64]; } KsImageEntry;
static _Thread_local KsImageEntry cache[16];
static _Thread_local unsigned cursor;

uint64_t ks_image_remember(const uint8_t *key, uint64_t len, const uint8_t *digest, uint64_t n) {
    if (len != sizeof(KsImageStamp) || n != 64) return 0;
    KsImageEntry *entry = &cache[cursor++ % 16];
    memcpy(&entry->stamp, key, len);
    memcpy(entry->digest, digest, n);
    return 1;
}

static bool cached(const KsImageStamp *stamp, uint8_t *digest) {
    for (unsigned i = 0; i < 16; i++) {
        if (!memcmp(&cache[i].stamp, stamp, sizeof *stamp)) {
            memcpy(digest, cache[i].digest, 64);
            return true;
        }
    }
    return false;
}

// Probe with no data buffer first. A miss reads exactly the second handle's bytes,
// and only returns its key if the identity and both timestamps survived the read.
#define KS_READ_ARGS const uint8_t *path, uint64_t len, uint64_t program, uint8_t *out, uint64_t cap, \
                     uint8_t *key, uint64_t key_len, uint8_t *digest, uint64_t digest_len

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <sys/acl.h>
#include <arpa/inet.h>
#else
#include <elf.h>
#endif

// Homebrew lets the admin group write its folders. Who is in it can already become root, and the
// SHA-256 of the file is asked again before each start. Only its place and the folders in it, not those above.
#ifndef KS_BREW_PLACES
#define KS_BREW_PLACES {"/opt/homebrew/", "/usr/local/"}
#endif
static size_t brew_from(const char *path) {
#ifdef __APPLE__
    static const char *const places[] = KS_BREW_PLACES;
    for (size_t i = 0; i < sizeof places / sizeof *places; i++) if (!strncmp(path, places[i], strlen(places[i]))) return strlen(places[i]) - 1;
#endif
    (void)path;
    return SIZE_MAX;
}

static bool safe_mode(int fd, bool directory, bool brew, struct stat *st) {
    if (fstat(fd, st) || (st->st_uid != 0 && st->st_uid != geteuid()) || (st->st_mode & S_IWOTH)) return false;
    if ((st->st_mode & S_IWGRP) && !(brew && directory && st->st_gid == 80 /* admin */)) return false;
    if (directory ? !S_ISDIR(st->st_mode) : !S_ISREG(st->st_mode)) return false;
#ifdef __APPLE__
    // An extended ACL can independently grant writes even when the POSIX bits do not.
    acl_t acl = acl_get_fd_np(fd, ACL_TYPE_EXTENDED);
    if (!acl) return errno == ENOENT; // Darwin: descriptor has no extended ACL.
    acl_entry_t entry;
    int rc = acl_get_entry(acl, ACL_FIRST_ENTRY, &entry);
    while (rc == 0) {
        acl_tag_t tag;
        if (acl_get_tag_type(entry, &tag) != 0 || tag != ACL_EXTENDED_DENY) {
            acl_free(acl);
            return false;
        }
        rc = acl_get_entry(acl, ACL_NEXT_ENTRY, &entry);
    }
    acl_free(acl);
#endif
    return true;
}

#ifdef __APPLE__
static bool mach_executable(const uint8_t *data, uint64_t n) {
    struct mach_header_64 header;
    if (n < sizeof header) return false;
    memcpy(&header, data, sizeof header);
    return header.magic == MH_MAGIC_64 && header.filetype == MH_EXECUTE && header.ncmds &&
           header.sizeofcmds <= n - sizeof header;
}
#endif

static bool native_format(const uint8_t *data, uint64_t n) {
#ifdef __APPLE__
    if (mach_executable(data, n)) return true;
    struct fat_header header;
    if (n < sizeof header) return false;
    memcpy(&header, data, sizeof header);
    if (ntohl(header.magic) != FAT_MAGIC) return false;
    uint32_t count = ntohl(header.nfat_arch);
    if (!count || count > (n - sizeof header) / sizeof(struct fat_arch)) return false;
    for (uint32_t i = 0; i < count; i++) {
        struct fat_arch arch;
        memcpy(&arch, data + sizeof header + i * sizeof arch, sizeof arch);
        uint64_t off = ntohl(arch.offset), len = ntohl(arch.size);
        if (off > n || len > n - off || !mach_executable(data + off, len)) return false;
    }
    return true;
#else
    Elf64_Ehdr header;
    if (n < sizeof header) return false;
    memcpy(&header, data, sizeof header);
    return !memcmp(header.e_ident, ELFMAG, SELFMAG) && header.e_ident[EI_CLASS] == ELFCLASS64 &&
           header.e_ident[EI_DATA] == ELFDATA2LSB && (header.e_type == ET_EXEC || header.e_type == ET_DYN) &&
           header.e_entry && header.e_phnum && header.e_phoff <= n && header.e_phentsize == sizeof(Elf64_Phdr) &&
           header.e_phnum <= (n - header.e_phoff) / sizeof(Elf64_Phdr);
#endif
}

uint64_t ks_image_read(KS_READ_ARGS) {
    char name[PATH_MAX];
    if (!len || (program && path[0] != '/') || len >= sizeof name || memchr(path, 0, len) ||
        key_len != sizeof(KsImageStamp) || digest_len != 64) return 0;
    memcpy(name, path, len);
    name[len] = 0;
    int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
    int fd = program ? open("/", flags | O_DIRECTORY) : open(name, flags);
    if (fd < 0) return 0;
    struct stat meta;
    uint64_t result = 0;
    KsImageStamp before, after;
    if (program) {
        const size_t brew = brew_from(name);
        for (char *part = name + 1;;) {
            // fd is the folder in front of part.
            if (!safe_mode(fd, true, (size_t)(part - name) - 1 >= brew, &meta)) goto done;
            char *slash = strchr(part, '/');
            if (slash) *slash = 0;
            if (!*part || !strcmp(part, ".") || !strcmp(part, "..")) goto done;
            int next = openat(fd, part, flags | (slash ? O_DIRECTORY : 0));
            if (next < 0) goto done;
            close(fd);
            fd = next;
            if (!slash) break;
            part = slash + 1;
        }
        if (!safe_mode(fd, false, false, &meta) || meta.st_size < 1 ||
            (meta.st_mode & (S_ISUID | S_ISGID)) || !(meta.st_mode & 0111)) goto done;
        // Apple's system whoami and id are hard links; preserve this pre-existing grant.
        if (meta.st_nlink != 1 && !(meta.st_uid == 0 && len == 15 && !memcmp(path, "/usr/bin/whoami", 15))) goto done;
    }
    if (!ks_image_stamp(fd, program, &before)) goto done;
    if (!cap) { result = cached(&before, digest); goto done; }
    if (before.fields[3] != cap) goto done;
    for (uint64_t n = 0; n < cap;) {
        ssize_t count = read(fd, out + n, cap - n);
        if (count <= 0) goto done;
        n += (uint64_t)count;
    }
    if (ks_image_stamp(fd, program, &after) && !memcmp(&before, &after, sizeof before) &&
        (!program || native_format(out, cap))) result = cap;
done:
    if (result) memcpy(key, &before, sizeof before);
    close(fd);
    return result;
}
#else
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

static bool trusted_sid(PSID sid, PSID user, PSID installer) {
    return sid && (EqualSid(sid, user) || EqualSid(sid, installer) ||
        IsWellKnownSid(sid, WinLocalSystemSid) || IsWellKnownSid(sid, WinBuiltinAdministratorsSid));
}

// Adding a sibling cannot replace an existing child. Keep the stricter check
// on the executable and its immediate parent (except the volume root).
#define KS_ANCESTOR_DENY (GENERIC_WRITE | GENERIC_ALL | DELETE | WRITE_DAC | WRITE_OWNER | FILE_DELETE_CHILD | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA)
_Static_assert(!(KS_ANCESTOR_DENY & (FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY)), "allow sibling creation on ancestors");
static bool safe_acl(HANDLE file, PSID user, PSID installer, bool ancestor) {
    DWORD deny = KS_ANCESTOR_DENY;
    if (!ancestor) deny |= FILE_WRITE_DATA | FILE_APPEND_DATA;
    PSID owner = NULL;
    PACL acl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD rc = GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                               &owner, NULL, &acl, NULL, &sd);
    if (rc != ERROR_SUCCESS) return false;
    bool ok = acl && trusted_sid(owner, user, installer);
    for (DWORD i = 0; ok && i < acl->AceCount; i++) {
        ACCESS_ALLOWED_ACE *ace;
        if (!GetAce(acl, i, (void **)&ace)) { ok = false; break; }
        if ((ace->Header.AceFlags & INHERIT_ONLY_ACE) || ace->Header.AceType == ACCESS_DENIED_ACE_TYPE) continue;
        if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) { ok = false; break; }
        if (ace->Mask & deny) {
            ok = trusted_sid(&ace->SidStart, user, installer);
        }
    }
    LocalFree(sd);
    return ok;
}

uint64_t ks_image_read(KS_READ_ARGS) {
    if (!len || len > 4095 || memchr(path, 0, len) || cap > MAXDWORD || key_len != sizeof(KsImageStamp) || digest_len != 64) return 0;
    if (program && (len < 4 || path[1] != ':' || path[2] != '/' || memchr(path, '~', len) ||
        (cap && cap < sizeof(IMAGE_DOS_HEADER)))) return 0;
    wchar_t name[4096];
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)path, (int)len, name, 4095);
    if (!count || (program && count < 4)) return 0;
    name[count] = 0;
    KsImageStamp before, after;
    if (!program) {
        HANDLE file = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file == INVALID_HANDLE_VALUE) return 0;
        DWORD got;
        uint64_t result = 0;
        if (ks_image_stamp(file, false, &before)) {
            if (!cap) result = cached(&before, digest);
            else if (before.fields[4] == cap && ReadFile(file, out, (DWORD)cap, &got, NULL) && got == cap &&
                     ks_image_stamp(file, false, &after) && !memcmp(&before, &after, sizeof before)) result = cap;
        }
        CloseHandle(file);
        if (result) memcpy(key, &before, sizeof before);
        return result;
    }
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return 0;
    BYTE storage[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD needed;
    BOOL valid = GetTokenInformation(token, TokenUser, storage, sizeof storage, &needed);
    CloseHandle(token);
    PSID installer = NULL;
    if (!valid || !ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &installer)) return 0;
    uint64_t result = 0;
    name[2] = L'\\';
    for (int i = 3; i <= count; i++) {
        if (i != 3 && i != count && name[i] != '/') continue;
        wchar_t save = name[i];
        name[i] = 0;
        bool leaf = i == count;
        bool ancestor = i == 3 || (!leaf && wcschr(name + i + 1, L'/') != NULL);
        HANDLE file = CreateFileW(name, GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, NULL, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
        name[i] = (save == '/') ? L'\\' : save;
        if (file == INVALID_HANDLE_VALUE) break;
        BY_HANDLE_FILE_INFORMATION info;
        bool ok = GetFileInformationByHandle(file, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                  ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != leaf &&
                  safe_acl(file, ((TOKEN_USER *)storage)->User.Sid, installer, ancestor);
        if (leaf && ok && ks_image_stamp(file, true, &before) && info.nFileSizeHigh == 0 && (!cap || info.nFileSizeLow == cap) &&
            (info.nNumberOfLinks == 1 || !_wcsicmp(name, L"C:\\Windows\\System32\\whoami.exe") ||
             !_wcsicmp(name, L"C:\\Windows\\System32\\hostname.exe"))) {
            DWORD got;
            if (!cap) result = cached(&before, digest);
            else if (ReadFile(file, out, (DWORD)cap, &got, NULL) && got == cap && ks_image_stamp(file, true, &after) &&
                     !memcmp(&before, &after, sizeof before)) {
                IMAGE_DOS_HEADER dos;
                memcpy(&dos, out, sizeof dos);
                if (dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew > 0 &&
                    (uint64_t)dos.e_lfanew + sizeof(IMAGE_NT_HEADERS64) <= cap) {
                    IMAGE_NT_HEADERS64 pe;
                    memcpy(&pe, out + dos.e_lfanew, sizeof pe);
                    if (pe.Signature == IMAGE_NT_SIGNATURE && (pe.FileHeader.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) &&
                        !(pe.FileHeader.Characteristics & IMAGE_FILE_DLL)) result = cap;
                }
            }
        }
        CloseHandle(file);
        if (!ok) break;
    }
    if (result) memcpy(key, &before, sizeof before);
    LocalFree(installer);
    return result;
}
#endif
