// Offline round trips and rejection of mixed, remote and malformed selections.
#include <assert.h>
#include <stdio.h>
#include "../libs/gui2/linux/os_linux_clip_files.h"

int main(void) {
    unsigned char buf[8192];
    for (int b = 32; b < 256; b++) {
        if (b == 127) continue;
        unsigned char paths[] = "/demo/a?%\n/tmp/x y";
        paths[7] = (unsigned char)b;
        size_t n = clip_uri_encode(paths, sizeof(paths) - 1, buf, sizeof(buf));
        assert(n > 0);
        assert(clip_uri_decode(buf, n) == sizeof(paths) - 1);
        assert(!memcmp(paths, buf, sizeof(paths) - 1));
    }
    const char *bad[] = { "file://remote/foo", "file:////share", "file:///a%0Ab", "file:///a%00",
        "file:///ok\nhttps://example.org", "file:///a/%2e./x", "file:///x%", "file:///x%XZ" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        memcpy(buf, bad[i], strlen(bad[i]));
        assert(!clip_uri_decode(buf, strlen(bad[i])));
    }
    puts("file URI group checks passed");
}
