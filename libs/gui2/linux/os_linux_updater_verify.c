// Linux self-updater verification helpers: FIPS 180-4 SHA-256, URL/UTF-8 checks, bounded curl, ELF64 & marker I/O.
#define _GNU_SOURCE
#include "os_linux_updater_internal.h"

void sb_upd_sha256_init(LinuxSha256Ctx *ctx) {
    sb_sha256_init(ctx);
}

void sb_upd_sha256_update(LinuxSha256Ctx *ctx, const uint8_t *data, size_t len) {
    sb_sha256_update(ctx, data, len);
}

void sb_upd_sha256_final_hex(LinuxSha256Ctx *ctx, char out_hex[65]) {
    sb_sha256_final_hex(ctx, out_hex);
}

bool sb_upd_sha256_file(const char *path, char out_hex[65], uint64_t *size_out) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd);
        return false;
    }
    LinuxSha256Ctx ctx;
    sb_upd_sha256_init(&ctx);
    uint8_t buf[32768];
    uint64_t total = 0;
    for (;;) {
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        if (r == 0) break;
        sb_upd_sha256_update(&ctx, buf, (size_t)r);
        total += (uint64_t)r;
    }
    close(fd);
    sb_upd_sha256_final_hex(&ctx, out_hex);
    if (size_out) *size_out = total;
    return true;
}

bool sb_upd_no_crlf(const char *s) {
    if (!s) return true;
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20u || c == 0x7fu) return false;
    }
    return true;
}

static bool upd_loopback_override_active(void) {
    const char *ov = getenv("SWITCHBLADE_UPDATE_SERVICE");
    if (!ov || !ov[0]) return false;
    return strncmp(ov, "http://127.0.0.1", 16) == 0 || strncmp(ov, "http://localhost", 16) == 0;
}

bool sb_upd_url_allowed(const char *url, bool *out_allow_http) {
    if (out_allow_http) *out_allow_http = false;
    if (!url || !url[0] || url[0] == '-' || !sb_upd_no_crlf(url)) return false;
    for (size_t i = 0; url[i]; i++) {
        if (url[i] == ' ') return false;
    }
    if (strncmp(url, "https://", 8) == 0 && url[8] && url[8] != '/') return true;
    if (upd_loopback_override_active()) {
        if ((strncmp(url, "http://127.0.0.1:", 17) == 0 || strncmp(url, "http://127.0.0.1/", 17) == 0 ||
             strncmp(url, "http://localhost:", 17) == 0 || strncmp(url, "http://localhost/", 17) == 0)) {
            if (out_allow_http) *out_allow_http = true;
            return true;
        }
    }
    return false;
}

bool sb_upd_is_valid_utf8(const uint8_t *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        uint8_t b0 = s[i];
        if (b0 == 0) return false;
        if (b0 < 0x80u) { i++; continue; }
        if ((b0 & 0xE0u) == 0xC0u) {
            if (i + 1 >= n || b0 < 0xC2u || (s[i + 1] & 0xC0u) != 0x80u) return false;
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u) {
            if (i + 2 >= n || (s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)(s[i + 1] & 0x3Fu) << 6) | (s[i + 2] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) return false;
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u) {
            if (i + 3 >= n || b0 > 0xF4u || (s[i + 1] & 0xC0u) != 0x80u ||
                (s[i + 2] & 0xC0u) != 0x80u || (s[i + 3] & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)(s[i + 1] & 0x3Fu) << 12) |
                          ((uint32_t)(s[i + 2] & 0x3Fu) << 6) | (s[i + 3] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

bool sb_upd_rm_rf_nofollow(const char *path, int depth) {
    if (!path || !path[0] || depth > 8) return false;
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    int dfd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) return false;
    DIR *d = fdopendir(dfd);
    if (!d) {
        close(dfd);
        return false;
    }
    bool ok = true;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char child[LINUX_UPD_PATH_MAX];
        int w = snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
        if (w <= 0 || (size_t)w >= sizeof(child) || !sb_upd_rm_rf_nofollow(child, depth + 1)) ok = false;
    }
    closedir(d);
    if (rmdir(path) != 0) ok = false;
    return ok;
}

bool sb_upd_resolve_self_exe(char *out, size_t out_sz) {
    if (!out || out_sz < 2) return false;
    ssize_t n = readlink("/proc/self/exe", out, out_sz - 1);
    if (n <= 0) { out[0] = 0; return false; }
    out[n] = 0;
    const char *del_sfx = " (deleted)";
    size_t sfx_len = strlen(del_sfx);
    if ((size_t)n > sfx_len && strcmp(out + (size_t)n - sfx_len, del_sfx) == 0) {
        out[(size_t)n - sfx_len] = 0;
    }
    return out[0] == '/';
}

#ifndef SB_UPD_OPT_PREFIX
#define SB_UPD_OPT_PREFIX "/opt/"
#endif

static bool upd_path_owned_by_pkg(const char *exe_path) {
    Gui2LinuxChildOpts opts = { .timeout_ms = 2000, .merge_stderr = false, .drain_to_eof = true };
    char sink[128];
    int code = 127;
    if (os_lin_has_cmd("dpkg-query")) {
        char *argv[] = { (char *)"dpkg-query", (char *)"-S", (char *)"--", (char *)exe_path, NULL };
        (void)gui2_linux_run_child(argv, &opts, sink, sizeof(sink), &code);
        if (code == 0) return true;
    } else if (os_lin_has_cmd("dpkg")) {
        char *argv[] = { (char *)"dpkg", (char *)"-S", (char *)"--", (char *)exe_path, NULL };
        (void)gui2_linux_run_child(argv, &opts, sink, sizeof(sink), &code);
        if (code == 0) return true;
    }
    if (os_lin_has_cmd("rpm")) {
        char *argv[] = { (char *)"rpm", (char *)"-qf", (char *)"--", (char *)exe_path, NULL };
        code = 127;
        (void)gui2_linux_run_child(argv, &opts, sink, sizeof(sink), &code);
        if (code == 0) return true;
    }
    if (os_lin_has_cmd("pacman")) {
        char *argv[] = { (char *)"pacman", (char *)"-Qo", (char *)"--", (char *)exe_path, NULL };
        code = 127;
        (void)gui2_linux_run_child(argv, &opts, sink, sizeof(sink), &code);
        if (code == 0) return true;
    }
    return false;
}

bool sb_upd_check_exe_replaceable(const char *exe_path, char *err_out, size_t err_sz) {
    if (err_out && err_sz > 0) err_out[0] = 0;
    const char *appimage = getenv("APPIMAGE");
    if (appimage && appimage[0]) {
        if (err_out) snprintf(err_out, err_sz, "AppImage install: download the latest AppImage to update");
        return false;
    }
    if (!exe_path || exe_path[0] != '/') {
        if (err_out) snprintf(err_out, err_sz, "could not resolve running executable");
        return false;
    }
    if (strncmp(exe_path, "/nix/store/", 11) == 0 ||
        strncmp(exe_path, "/usr/bin/", 9) == 0 ||
        strncmp(exe_path, "/usr/lib/", 9) == 0) {
        if (err_out) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
        return false;
    }
    const size_t opt_len = strlen(SB_UPD_OPT_PREFIX);
    const bool in_opt = (strncmp(exe_path, SB_UPD_OPT_PREFIX, opt_len) == 0);
    const uid_t euid = geteuid();
    if (in_opt && euid == 0) {
        if (err_out) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
        return false;
    }

    char parent[LINUX_UPD_PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", exe_path);
    char *slash = strrchr(parent, '/');
    if (!slash) {
        if (err_out) snprintf(err_out, err_sz, "invalid executable path");
        return false;
    }
    if (slash == parent) strcpy(parent, "/");
    else *slash = 0;

    if (in_opt) {
        // Standalone user-owned installs under /opt/<dir>/ are replaceable only when the parent
        // directory is a real, canonical, non-symlink subdirectory and both parent and binary are
        // owned by the current non-root user, not group/world-writable, and not package-owned.
        if (strlen(parent) < opt_len) {
            if (err_out) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
            return false;
        }
        struct stat pst;
        if (lstat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode)) {
            if (err_out) snprintf(err_out, err_sz, "%s is not a real directory", parent);
            return false;
        }
        char real_parent[PATH_MAX];
        if (!realpath(parent, real_parent) || strcmp(real_parent, parent) != 0) {
            if (err_out) snprintf(err_out, err_sz, "%s contains a symlink or non-canonical segment", parent);
            return false;
        }
        if (pst.st_uid != euid) {
            if (err_out) {
                if (pst.st_uid == 0) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
                else snprintf(err_out, err_sz, "%s is owned by another user", parent);
            }
            return false;
        }
        if ((pst.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            if (err_out) snprintf(err_out, err_sz, "%s must not be group- or world-writable", parent);
            return false;
        }
        if (access(parent, W_OK | X_OK) != 0) {
            if (err_out) snprintf(err_out, err_sz, "%s is not writable", parent);
            return false;
        }
        struct stat est;
        if (lstat(exe_path, &est) != 0 || !S_ISREG(est.st_mode)) {
            if (err_out) snprintf(err_out, err_sz, "%s is not a regular file", exe_path);
            return false;
        }
        if (est.st_uid != euid) {
            if (err_out) {
                if (est.st_uid == 0) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
                else snprintf(err_out, err_sz, "%s is owned by another user", exe_path);
            }
            return false;
        }
        if ((est.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
            if (err_out) snprintf(err_out, err_sz, "%s must not be group- or world-writable", exe_path);
            return false;
        }
        if (upd_path_owned_by_pkg(exe_path)) {
            if (err_out) snprintf(err_out, err_sz, "Managed by your system package manager; update through it");
            return false;
        }
        return true;
    }

    struct stat pst;
    if (stat(parent, &pst) != 0 || !S_ISDIR(pst.st_mode) || access(parent, W_OK | X_OK) != 0) {
        if (err_out) snprintf(err_out, err_sz, "%s is not writable", parent);
        return false;
    }
    struct stat est;
    if (lstat(exe_path, &est) == 0) {
        if (S_ISDIR(est.st_mode)) {
            if (err_out) snprintf(err_out, err_sz, "%s is a directory", exe_path);
            return false;
        }
        if (!S_ISREG(est.st_mode) && !S_ISLNK(est.st_mode)) {
            if (err_out) snprintf(err_out, err_sz, "%s is not a regular file", exe_path);
            return false;
        }
        if (est.st_uid != euid) {
            if (err_out) snprintf(err_out, err_sz, "%s is owned by another user", exe_path);
            return false;
        }
    }
    return true;
}

int sb_upd_run_curl(
    const char *url,
    const char *ua,
    const char *etag,
    bool allow_http,
    int max_time_s,
    uint64_t max_bytes,
    const char *hdr_path,
    const char *body_path,
    char *etag_out,
    size_t etag_sz,
    char *err_out,
    size_t err_sz
) {
    if (etag_out && etag_sz > 0) etag_out[0] = 0;
    if (err_out && err_sz > 0) err_out[0] = 0;
    if (!os_lin_has_cmd("curl")) {
        if (err_out) snprintf(err_out, err_sz, "curl is not installed");
        return -1;
    }
    char max_time_s_buf[32], max_bytes_buf[32], inm_hdr[600];
    snprintf(max_time_s_buf, sizeof(max_time_s_buf), "%d", max_time_s);
    snprintf(max_bytes_buf, sizeof(max_bytes_buf), "%llu", (unsigned long long)max_bytes);
    bool has_etag = etag && etag[0] && sb_upd_no_crlf(etag) && strlen(etag) < 512u;
    if (has_etag) snprintf(inm_hdr, sizeof(inm_hdr), "If-None-Match: %s", etag);

    int err_pipe[2];
    if (pipe(err_pipe) != 0) {
        if (err_out) snprintf(err_out, err_sz, "pipe failed");
        return -1;
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(err_pipe[0]);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            if (dn > 2) close(dn);
        }
        dup2(err_pipe[1], STDERR_FILENO);
        close(err_pipe[1]);

        const char *proto = allow_http ? "=http,https" : "=https";
        char *argv[32];
        int ac = 0;
        argv[ac++] = (char *)"curl";
        argv[ac++] = (char *)"--fail-with-body";
        argv[ac++] = (char *)"--silent";
        argv[ac++] = (char *)"--show-error";
        argv[ac++] = (char *)"--location";
        argv[ac++] = (char *)"--max-redirs"; argv[ac++] = (char *)"5";
        argv[ac++] = (char *)"--proto";      argv[ac++] = (char *)proto;
        argv[ac++] = (char *)"--proto-redir"; argv[ac++] = (char *)proto;
        argv[ac++] = (char *)"--connect-timeout"; argv[ac++] = (char *)"10";
        argv[ac++] = (char *)"--max-time";   argv[ac++] = max_time_s_buf;
        argv[ac++] = (char *)"--max-filesize"; argv[ac++] = max_bytes_buf;
        argv[ac++] = (char *)"-A";           argv[ac++] = (char *)(ua && ua[0] ? ua : "switchblade/local/0.1.0");
        if (has_etag) { argv[ac++] = (char *)"-H"; argv[ac++] = inm_hdr; }
        argv[ac++] = (char *)"-D";           argv[ac++] = (char *)hdr_path;
        argv[ac++] = (char *)"-o";           argv[ac++] = (char *)body_path;
        argv[ac++] = (char *)"--";
        argv[ac++] = (char *)url;
        argv[ac] = NULL;
        execvp("curl", argv);
        _exit(127);
    }
    if (pid < 0) {
        close(err_pipe[0]);
        close(err_pipe[1]);
        if (err_out) snprintf(err_out, err_sz, "fork failed");
        return -1;
    }
    close(err_pipe[1]);
    char cerr[512];
    size_t cerr_n = 0;
    while (cerr_n + 1 < sizeof(cerr)) {
        ssize_t r = read(err_pipe[0], cerr + cerr_n, sizeof(cerr) - 1 - cerr_n);
        if (r < 0) { if (errno == EINTR) continue; break; }
        if (r == 0) break;
        cerr_n += (size_t)r;
    }
    cerr[cerr_n] = 0;
    close(err_pipe[0]);
    int wstatus = -1;
    pid_t wr = os_lin_waitpid_nointr(pid, &wstatus, 0);
    os_lin_trim_nl(cerr);

    int http_status = 0;
    int hfd = open(hdr_path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    FILE *hf = hfd >= 0 ? fdopen(hfd, "r") : NULL;
    if (!hf && hfd >= 0) close(hfd);
    if (hf) {
        char line[1024];
        bool at_bol = true;
        while (fgets(line, sizeof(line), hf)) {
            size_t ll = strlen(line);
            bool has_nl = ll > 0 && line[ll - 1] == '\n';
            if (!at_bol) {
                at_bol = has_nl;
                continue;
            }
            at_bol = has_nl;
            while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = 0;
            if (strncmp(line, "HTTP/", 5) == 0) {
                const char *sp = strchr(line, ' ');
                if (sp) {
                    http_status = (int)gui2_parse_u64(sp + 1, NULL);
                    if (etag_out && etag_sz > 0) etag_out[0] = 0;
                }
            } else if (etag_out && etag_sz > 0 && strncasecmp(line, "etag:", 5) == 0) {
                const char *v = line + 5;
                while (*v == ' ' || *v == '\t') v++;
                snprintf(etag_out, etag_sz, "%s", v);
            }
        }
        fclose(hf);
    }

    bool exited_ok = (wr == pid) && WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 0;
    if (!exited_ok && http_status < 400) {
        if (wr == pid && WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 63) {
            if (err_out) snprintf(err_out, err_sz, "response exceeds size limit");
        } else if (cerr[0]) {
            if (err_out) snprintf(err_out, err_sz, "%s", cerr);
        } else {
            if (err_out) snprintf(err_out, err_sz, "network error");
        }
        return -1;
    }
    return http_status;
}

bool sb_upd_is_elf64_bin(const char *path) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 64) {
        close(fd);
        return false;
    }
    uint8_t hdr[20];
    ssize_t r = read(fd, hdr, sizeof(hdr));
    close(fd);
    if (r < 20) return false;
    if (hdr[0] != 0x7fu || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F') return false;
    if (hdr[4] != 2u || hdr[5] != 1u) return false; // ELFCLASS64, ELFDATA2LSB
    uint16_t etype = (uint16_t)hdr[16] | ((uint16_t)hdr[17] << 8);
    uint16_t emach = (uint16_t)hdr[18] | ((uint16_t)hdr[19] << 8);
    if (etype != 2u && etype != 3u) return false; // ET_EXEC or ET_DYN (PIE)
#if defined(__x86_64__)
    return emach == 62u; // EM_X86_64
#elif defined(__aarch64__)
    return emach == 183u; // EM_AARCH64
#else
    return emach == 62u || emach == 183u;
#endif
}

bool sb_upd_scan_unpacked_tree(
    const char *dir, int depth, uint64_t *io_bytes, char *elf_out, size_t elf_sz, int *io_elf_count
) {
    if (depth > 4) return false;
    int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dfd < 0) return false;
    DIR *d = fdopendir(dfd);
    if (!d) {
        close(dfd);
        return false;
    }
    struct dirent *de;
    bool ok = true;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[LINUX_UPD_PATH_MAX];
        int w = snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        if (w <= 0 || (size_t)w >= sizeof(full)) { ok = false; break; }
        struct stat st;
        if (lstat(full, &st) != 0 || S_ISLNK(st.st_mode)) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) {
            if (!sb_upd_scan_unpacked_tree(full, depth + 1, io_bytes, elf_out, elf_sz, io_elf_count)) { ok = false; break; }
        } else if (S_ISREG(st.st_mode)) {
            if (st.st_size < 0 || (uint64_t)st.st_size > LINUX_UPD_ARTIFACT_MAX - *io_bytes) { ok = false; break; }
            *io_bytes += (uint64_t)st.st_size;
            if (sb_upd_is_elf64_bin(full)) {
                (*io_elf_count)++;
                if (*io_elf_count == 1 || strcmp(de->d_name, "switchblade") == 0 || strncmp(de->d_name, "switchblade-", 12) == 0) {
                    snprintf(elf_out, elf_sz, "%s", full);
                }
            }
        } else {
            ok = false;
            break;
        }
    }
    closedir(d);
    return ok;
}

bool sb_upd_write_hex_marker(const char *path, const char hex[65]) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    (void)fchmod(fd, 0600);
    ssize_t w = write(fd, hex, 64);
    close(fd);
    return w == 64;
}

bool sb_upd_read_hex_marker(const char *path, char out_hex[65]) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t r = read(fd, out_hex, 64);
    close(fd);
    if (r != 64) return false;
    out_hex[64] = 0;
    for (int i = 0; i < 64; i++) {
        if (os_lin_hex_val(out_hex[i]) < 0) return false;
    }
    return true;
}
