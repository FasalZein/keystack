// Text in copied images and picture files on Linux: Tesseract through gui2_linux_run_child, one at a
// time (ocr_queue.h). Included by os_linux_scripts_tools.c.
#pragma once

#include "ocr_queue.h"
#include "os_linux_ocr.h"

// Answers not yet taken by the app; the oldest goes first when it is full.
#define LINUX_OCR_CAP 256
// Longest text handed to the app: 64 KiB, 8 times what it keeps (OCR_KEEP_MAX) and all the secret
// check looks at, so patterns and secrets are checked on the whole text before anything is cut.
#define LINUX_OCR_TEXT_MAX 65536u
// The answer when Tesseract is not installed (OCR_NO_READER in src/ocr/ocr_policy.blood). Read text
// has no control characters (os_lin_trim_clean), so it can never look like this.
#define LINUX_OCR_NO_READER "\x01"

static char        *g_ocr_items[LINUX_OCR_CAP];
static OsLinStrRing g_ocr_ring = {
    .mu = PTHREAD_MUTEX_INITIALIZER, .items = g_ocr_items, .cap = LINUX_OCR_CAP,
};

static void linux_ocr_push(const char *path, const char *text) {
    size_t pl = strlen(path), tl = strlen(text);
    char *rec = (char *)malloc(pl + tl + 2);
    if (!rec) return;
    for (size_t i = 0; i < pl; i++) {
        char c = path[i];
        rec[i] = (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
    }
    rec[pl] = '\t';
    memcpy(rec + pl + 1, text, tl + 1);
    os_lin_ring_push(&g_ocr_ring, rec, true);
}

static bool linux_ocr_readable(const char *path) {
    struct stat file;
    return path[0] == '/' && lstat(path, &file) == 0 && S_ISREG(file.st_mode) &&
           file.st_size > 0 && file.st_size <= 32 * 1024 * 1024;
}

// Runs on the queue's one worker thread, which alone uses text. PATH is searched at each reading, so a
// Tesseract installed while the app runs is found.
static void linux_ocr_read(const SbOcrJob *j, const _Atomic bool *stop) {
    static char text[LINUX_OCR_TEXT_MAX + 1u];
    text[0] = '\0';
    char *path = (char *)j->path;
    const char *ext = strrchr(path, '.');
    bool pdf = ext && strcasecmp(ext, ".pdf") == 0;
    bool have = os_lin_has_cmd(pdf ? "pdftotext" : "tesseract");
    if (!have && !pdf) {
        memcpy(text, LINUX_OCR_NO_READER, sizeof(LINUX_OCR_NO_READER));
    } else if (have && linux_ocr_readable(path)) {
        char *doc[] = { (char *)"pdftotext", (char *)"-l", (char *)"12", (char *)"-enc", (char *)"UTF-8", path, (char *)"-", NULL };
        char lang_spec[OS_LIN_OCR_SPEC_CAP] = { 0 };
        bool have_langs = !pdf && os_lin_ocr_detect_langs(lang_spec, sizeof(lang_spec), stop);
        char *image[8] = { (char *)"tesseract", path, (char *)"stdout", NULL, NULL, NULL, NULL, NULL };
        int ac = 3;
        if (have_langs) { image[ac++] = (char *)"-l"; image[ac++] = lang_spec; }
        image[ac++] = (char *)"--psm";
        image[ac++] = (char *)"6";
        Gui2LinuxChildOpts opts = { .timeout_ms = 10000, .merge_stderr = false, .drain_to_eof = true, .cancel = stop };
        int code = 127;
        if (gui2_linux_run_child(pdf ? doc : image, &opts, text, sizeof(text), &code) > 0 && code == 0) {
            os_lin_trim_clean(text);
        } else {
            text[0] = '\0';
        }
    }
    if (atomic_load(stop)) return;
    linux_ocr_push(path, text);
    gui2_linux_shell_post_menu(j->host, GUI2_MENU_CLIP_OCR_READY, 0);
}

static SbOcrQueue g_ocr_queue = {
    .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER, .read = linux_ocr_read,
};

// The queue ends with the app: no Tesseract outlives it.
static void linux_ocr_end(void) { sb_ocr_queue_end(&g_ocr_queue); }
static void linux_ocr_end_with_app(void) { (void)atexit(linux_ocr_end); }

uint64_t switchblade_mac_ocr_image(uint64_t host, const uint8_t *p, uint64_t pl) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    if (!host) return 0;
    (void)pthread_once(&once, linux_ocr_end_with_app);
    return sb_ocr_queue_add(&g_ocr_queue, host, p, pl) ? 1 : 0;
}

uint64_t switchblade_mac_ocr_worker(const uint8_t *p, uint64_t pl, uint64_t nl) {
    (void)p; (void)pl; (void)nl;
    return 1;
}

uint64_t switchblade_mac_ocr_drain(uint64_t host, uint8_t *b, uint64_t c) {
    (void)host;
    return os_lin_ring_drain(&g_ocr_ring, b, c, false);
}
