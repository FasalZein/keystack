// An opaque process-local cache key, never persisted. Sample on the open file.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint64_t fields[8]; } KsImageStamp;

#ifdef _WIN32
#include <windows.h>
static inline bool ks_image_stamp(HANDLE file, bool program, KsImageStamp *out) {
    FILE_BASIC_INFO times;
    FILE_ID_INFO id;
    FILE_STANDARD_INFO info;
    if (!GetFileInformationByHandleEx(file, FileIdInfo, &id, sizeof id) ||
        !GetFileInformationByHandleEx(file, FileBasicInfo, &times, sizeof times) ||
        !GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof info) ||
        (times.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
        !times.ChangeTime.QuadPart || info.DeletePending || GetFileType(file) != FILE_TYPE_DISK) return false;
    *out = (KsImageStamp){{program, id.VolumeSerialNumber, 0, 0, info.EndOfFile.QuadPart,
                           times.LastWriteTime.QuadPart, times.ChangeTime.QuadPart, times.CreationTime.QuadPart}};
    memcpy(&out->fields[2], id.FileId.Identifier, sizeof id.FileId.Identifier);
    return true;
}
#else
#include <sys/stat.h>
static inline bool ks_image_stamp(int fd, bool program, KsImageStamp *out) {
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) return false;
#ifdef __APPLE__
    struct timespec m = st.st_mtimespec, c = st.st_ctimespec;
#else
    struct timespec m = st.st_mtim, c = st.st_ctim;
#endif
    *out = (KsImageStamp){{program, st.st_dev, st.st_ino, st.st_size, m.tv_sec, m.tv_nsec, c.tv_sec, c.tv_nsec}};
    return true;
}
#endif
