// The stamp of a private file this thread wrote (private_commit_posix.h), for Blood. Included once, by os_linux.c.
#pragma once
#include "os_linux_internal.h"
#include "../../switchblade_host/private_commit_posix.h"

uint64_t switchblade_mac_private_wrote(uint8_t *out, uint64_t cap) {
    return sb_private_wrote_read(out, cap);
}

uint64_t switchblade_mac_private_unchanged(const uint8_t *path, uint64_t path_len, const uint8_t *stamp, uint64_t stamp_len) {
    if (!path || !path_len || path_len >= 1024 || memchr(path, 0, path_len)) return 0;
    char p[1024]; os_lin_cstr_from_slice(p, sizeof(p), path, path_len);
    return sb_private_unchanged(p, stamp, stamp_len);
}
