// cc -std=gnu11 -Wall -Wextra -Werror tests/browsers_linux_test.c -lpthread -o .build/browsers_linux_test
// The reader of .desktop files alone, with one made-up folder. Runs on Linux and macOS.
#define _GNU_SOURCE
#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../libs/gui2/linux/gui2_linux.h"

typedef bool (*Visit)(const char *, const char *, size_t, const struct stat *, void *);
static char root[256];

int gui2_linux_collect_app_dirs(const char *home, bool existing, Gui2LinuxAppDir *dirs, int max) {
    (void)home; (void)existing; (void)max;
    snprintf(dirs[0].dir, sizeof(dirs[0].dir), "%s", root);
    return 1;
}

static bool os_lin_walk_desktop_dir(const char *dir, Visit fn, void *ctx) {
    DIR *d = opendir(dir);
    if (!d) return true;
    struct dirent *e;
    bool go = true;
    while (go && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        go = fn(full, e->d_name, strlen(e->d_name), NULL, ctx);
    }
    closedir(d);
    return go;
}

#include "../libs/gui2/linux/os_linux_browsers.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n%s\n", __FILE__, __LINE__, #x, out); exit(1); } } while (0)

static void put(const char *name, const char *body) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    FILE *f = fopen(path, "w");
    if (!f || fputs(body, f) < 0 || fclose(f) != 0) { perror(path); exit(1); }
}

int main(void) {
    static char out[20000];
    snprintf(root, sizeof(root), "/tmp/sb-browsers-XXXXXX");
    CHECK(mkdtemp(root));
    put("editor.desktop", "[Desktop Entry]\nName=Editor\nExec=editor %U\nMimeType=text/html;x-scheme-handler/httpsx;\n");
    CHECK(gui2_linux_browsers(out, sizeof(out)) == 0u);

    put("org.gnome.Epiphany.desktop", "[Desktop Entry]\nName=Web\nExec=epiphany %U\nMimeType=text/html;x-scheme-handler/http;x-scheme-handler/https;\n");
    char longest[9000] = "[Desktop Entry]\nStartupWMClass=Foxy\nExec=env A=/b/c \"/snap/bin/fox-run\" %u\nMimeType=";
    while (strlen(longest) < 8000u) strcat(longest, "image/x-made-up;");
    strcat(longest, "x-scheme-handler/https\n[Desktop Action new]\nExec=never-this\nMimeType=text/plain\n");
    put("fox_fox.desktop", longest);
    size_t n = gui2_linux_browsers(out, sizeof(out) - 1u);
    CHECK(n > 0u && n < sizeof(out));
    out[n] = 0;
    for (size_t i = 0u; i < 5u; i++) {
        const char *want[] = { "BROWSER\torg.gnome.Epiphany\n", "BROWSER\tepiphany\n", "BROWSER\tfox_fox\n", "BROWSER\tFoxy\n", "BROWSER\tfox-run\n" };
        CHECK(strstr(out, want[i]));
    }
    CHECK(!strstr(out, "editor") && !strstr(out, "never-this") && strcmp(out + n - 9u, "BROWSERS\n") == 0);
    // Kept, and never cut short.
    CHECK(gui2_linux_browsers(out, 20u) == 0u && gui2_linux_browsers(out, sizeof(out)) == n);
    const char *made[] = { "editor", "org.gnome.Epiphany", "fox_fox" };
    for (size_t i = 0u; i < 3u; i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.desktop", root, made[i]);
        unlink(path);
    }
    rmdir(root);
    printf("browsers_linux_test: ok\n");
    return 0;
}
