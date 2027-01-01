// Little-endian frames. Only the initial request accepts the trial's EOF
// framing, recognized by its js/ts prefix. Broker requests always start '#'.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

uint32_t js_receive(uint8_t *p, uint64_t capacity, uint32_t initial) {
    if (initial) {
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        if (putchar('+') == EOF || fflush(stdout)) return 0;
        int prefix = getchar();
        if (prefix != '#') {
            if ((prefix != 'j' && prefix != 't') || !capacity) return 0;
            p[0] = (uint8_t)prefix;
            size_t n = fread(p + 1, 1, capacity - 1, stdin);
            return !feof(stdin) || n >= 73728 ? 0 : (uint32_t)n + 1;
        }
    }
    uint32_t n;
    if (!capacity || fread(&n, sizeof n, 1, stdin) != 1 || !n || n > capacity) return 0;
    return fread(p, 1, n, stdin) == n ? n : 0;
}

uint32_t js_send(uint32_t op, const uint8_t *p, uint64_t n) {
    if (op > 255 || n > 65536) return 0;
    uint32_t len = (uint32_t)n;
    if (putchar((int)op) == EOF || fwrite(&len, sizeof len, 1, stdout) != 1) return 0;
    return fwrite(p, 1, n, stdout) == n && !fflush(stdout);
}
