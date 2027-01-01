// macOS: a program below Homebrew's folders may lie in a folder the admin group writes; nowhere else, and never
// when the file itself, another group or everybody may write. Needs an account in the admin group.
// cc -Wall -Wextra tests/program_brew_test.c -o /tmp/program-brew && /tmp/program-brew
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static char brew[1024];
#define KS_BREW_PLACES {brew}
#include "../src/plugins/program_native.c"

static uint64_t size_of(const char *path) {
    struct stat st;
    return stat(path, &st) ? 0 : (uint64_t)st.st_size;
}
static bool taken(const char *path) {
    uint8_t key[sizeof(KsImageStamp)], digest[64];
    uint64_t cap = size_of(path);
    uint8_t *data = malloc(cap + 1);
    bool ok = cap && ks_image_read((const uint8_t *)path, strlen(path), 1, data, cap, key, sizeof key, digest, sizeof digest) == cap;
    free(data);
    return ok;
}

int main(int argc, char **argv) {
    char dir[900], cellar[1000], tool[1024], command[2200];
    // Not below /tmp: everybody may write there, which is refused on the way.
    snprintf(dir, sizeof dir, "%s/ks-brew-XXXXXX", getenv("HOME"));
    assert(mkdtemp(dir));
    snprintf(cellar, sizeof cellar, "%s/Cellar", dir);
    snprintf(tool, sizeof tool, "%s/tool", cellar);
    assert(!mkdir(cellar, 0755) && !chown(cellar, (uid_t)-1, 80));
    snprintf(command, sizeof command, "cp /usr/bin/wc '%s' && chmod 0555 '%s'", tool, tool);
    assert(!system(command));
    snprintf(brew, sizeof brew, "/nowhere/");
    assert(taken(tool));
    assert(!chmod(cellar, 0775) && !taken(tool));
    snprintf(brew, sizeof brew, "%s/", dir);
    assert(taken(tool));
    // A folder above the place gets no exception.
    assert(!chown(dir, (uid_t)-1, 80) && !chmod(dir, 0775) && taken(tool));
    snprintf(brew, sizeof brew, "%s/", cellar);
    assert(!taken(tool) && !chmod(dir, 0700) && taken(tool));
    snprintf(brew, sizeof brew, "%s/", dir);
    assert(!chmod(cellar, 0777) && !taken(tool));
    assert(!chmod(cellar, 0775) && !chmod(tool, 0775) && !taken(tool) && !chmod(tool, 0555));
    assert(!chown(cellar, (uid_t)-1, 20 /* staff */) && !chmod(cellar, 0775) && !taken(tool));
    snprintf(command, sizeof command, "rm -r '%s'", dir);
    assert(!system(command));
    for (int i = 1; i < argc; i++) {
        snprintf(brew, sizeof brew, "/opt/homebrew/");
        printf("%s: %s\n", argv[i], taken(argv[i]) ? "taken" : "refused");
    }
    puts("program brew: ok");
}
