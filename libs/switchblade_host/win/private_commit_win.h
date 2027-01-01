#pragma once

// Keep the checked handle open without FILE_SHARE_WRITE until publication.
static HANDLE sb_open_expected(const wchar_t *path, const uint8_t *expected, uint64_t len) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    BY_HANDLE_FILE_INFORMATION info;
    LARGE_INTEGER size;
    bool ok = GetFileInformationByHandle(h, &info) &&
              !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
              GetFileSizeEx(h, &size) && (uint64_t)size.QuadPart == len;
    uint8_t buf[8192];
    for (uint64_t off = 0; ok && off < len; ) {
        DWORD n = 0;
        ok = ReadFile(h, buf, sizeof(buf), &n, NULL) && n && n <= len - off && !memcmp(buf, expected + off, n);
        off += n;
    }
    if (ok) return h;
    CloseHandle(h);
    return INVALID_HANDLE_VALUE;
}

// Windows has no exchange. Move aside without overwriting, compare the actual
// displaced file, then publish without overwriting either. Unlike ReplaceFileW,
// this preserves the private DACL on the staged file. A competing second save
// keeps the destination and leaves the displaced copy alongside it for recovery.
uint64_t switchblade_mac_replace_private_if_equal(const uint8_t *path, uint64_t path_len, const uint8_t *data, uint64_t data_len, const uint8_t *expected, uint64_t expected_len) {
    wchar_t *dst = sb_wide_from_utf8(path, path_len);
    if (!dst) return 0;
    wchar_t prior[SB_TMP_PATH_CAP], staged[SB_TMP_PATH_CAP];
    LONG64 seq = InterlockedIncrement64(&g_win_tmp_seq);
    int n = swprintf(prior, SB_TMP_PATH_CAP, L"%ls.prior.%lu.%lld", dst, (unsigned long)GetCurrentProcessId(), (long long)seq);
    bool ok = n > 0 && n < (int)SB_TMP_PATH_CAP;
    if (ok) {
        n = swprintf(staged, SB_TMP_PATH_CAP, L"%ls.new", prior);
        ok = n > 0 && n < (int)SB_TMP_PATH_CAP && sb_write_private_wide(staged, data, data_len, true, true);
    }
    if (ok && !MoveFileExW(dst, prior, MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(staged);
        ok = false;
    } else if (ok) {
        HANDLE h = sb_open_expected(prior, expected, expected_len);
        ok = h != INVALID_HANDLE_VALUE && MoveFileExW(staged, dst, MOVEFILE_WRITE_THROUGH);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (ok) DeleteFileW(prior);
        else {
            (void)MoveFileExW(prior, dst, MOVEFILE_WRITE_THROUGH);
            DeleteFileW(staged); // only ever holds our own bytes
        }
    }
    free(dst);
    return ok;
}
