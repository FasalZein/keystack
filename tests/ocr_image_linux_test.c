// Text in images on Linux with a stand-in Tesseract: found when installed later, one at a time, whole
// text up to 64 KiB, and none left running after the app ends. No display needed.
//   clang -std=c11 -O2 -Wall -Wextra -Werror -Ilibs/gui2/linux -Ilibs/ui/mac -Ilibs/switchblade_host/mac
//     tests/ocr_image_linux_test.c libs/gui2/linux/os_linux.c tests/no_wm_linux.c
//     libs/gui2/linux/os_linux_scripts_tools.c -lpthread -o .build/ocr_image_linux_test
#define _GNU_SOURCE
#include "os_linux_internal.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

bool gui2_linux_shell_is_headless(uint64_t host) { (void)host; return true; }
uint64_t gui2_linux_shell_set_panel_height(uint64_t host, uint64_t h, bool sync_tx) { (void)host; (void)h; (void)sync_tx; return 1; }
void gui2_linux_shell_post_menu(uint64_t host, int32_t menu, int32_t val) { (void)host; (void)menu; (void)val; }

static char g_dir[] = "/tmp/sb-ocr-image-XXXXXX";
static char g_rec[80000];

static const char *at(const char *name) {
    static char p[4][256];
    static int i;
    i = (i + 1) % 4;
    snprintf(p[i], sizeof(p[i]), "%s/%s", g_dir, name);
    return p[i];
}

static void put(const char *name, const char *body) {
    FILE *f = fopen(at(name), "w");
    CHECK(f && fputs(body, f) >= 0 && fclose(f) == 0 && chmod(at(name), 0755) == 0);
}

static void get(const char *name, char *buf, size_t cap) {
    FILE *f = fopen(at(name), "r");
    size_t n = f ? fread(buf, 1, cap - 1u, f) : 0u;
    buf[n] = '\0';
    if (f) fclose(f);
}

static void nap(void) {
    struct timespec ts = { 0, 10000000L };
    nanosleep(&ts, NULL);
}

static void ask(const char *name) {
    const char *p = at(name);
    CHECK(switchblade_mac_ocr_image(1, (const uint8_t *)p, strlen(p)) == 1);
}

static const char *answer(void) {
    uint64_t n = 0;
    for (int i = 0; i < 1000 && !n; i++) {
        n = switchblade_mac_ocr_drain(1, (uint8_t *)g_rec, sizeof(g_rec) - 1u);
        if (!n) nap();
    }
    CHECK(n > 0);
    g_rec[n] = '\0';
    char *tab = strchr(g_rec, '\t');
    CHECK(tab);
    return tab + 1;
}

int main(void) {
    char body[1024], log[1024] = { 0 };
    CHECK(mkdtemp(g_dir));
    put("a.png", "x");

    // A Tesseract that hangs ends with the app. In a child: it must not share this process's worker.
    snprintf(body, sizeof(body), "#!/bin/sh\n[ \"$1\" = --list-langs ] && exit 1\necho $$ > %s\nexec sleep 30\n", at("pid"));
    put("tesseract", body);
    snprintf(body, sizeof(body), "%s:/usr/bin:/bin", g_dir);
    CHECK(setenv("PATH", body, 1) == 0);
    pid_t app = fork();
    CHECK(app >= 0);
    if (app == 0) {
        ask("a.png");
        for (int i = 0; i < 500 && !log[0]; i++) { nap(); get("pid", log, sizeof(log)); }
        exit(0);
    }
    int status = -1;
    uint64_t begin = os_lin_mono_ns();
    CHECK(waitpid(app, &status, 0) == app && WIFEXITED(status) && os_lin_mono_ns() - begin < 10000000000uLL);
    get("pid", log, sizeof(log));
    CHECK(atoi(log) > 1 && kill(atoi(log), 0) != 0);

    // Not installed: said so. Installed a moment later: read, without a restart.
    CHECK(unlink(at("tesseract")) == 0 && setenv("PATH", g_dir, 1) == 0);
    ask("a.png");
    CHECK(strcmp(answer(), "\x01") == 0);
    snprintf(body, sizeof(body),
        "#!/bin/sh\nPATH=/usr/bin:/bin\n[ \"$1\" = --list-langs ] && exit 1\necho start >> %s\nsleep 0.1\necho end >> %s\nprintf 'Invoice\\n42\\n'\n",
        at("log"), at("log"));
    put("tesseract", body);
    for (int i = 0; i < 4; i++) ask("a.png");
    for (int i = 0; i < 4; i++) CHECK(strcmp(answer(), "Invoice 42") == 0);
    get("log", log, sizeof(log));
    CHECK(strcmp(log, "start\nend\nstart\nend\nstart\nend\nstart\nend\n") == 0);

    // The whole text up to 64 KiB reaches the app.
    put("tesseract", "#!/bin/sh\nPATH=/usr/bin:/bin\n[ \"$1\" = --list-langs ] && exit 1\nhead -c 70000 /dev/zero | tr '\\0' a\n");
    ask("a.png");
    CHECK(strlen(answer()) == 65536u);

    // A Tesseract that fails gives an empty answer.
    put("tesseract", "#!/bin/sh\nexit 1\n");
    ask("a.png");
    CHECK(answer()[0] == '\0');

    const char *made[] = { "a.png", "pid", "log", "tesseract" };
    for (size_t i = 0; i < 4; i++) (void)unlink(at(made[i]));
    (void)rmdir(g_dir);
    puts("ocr_image_linux_test: ok");
    return 0;
}
