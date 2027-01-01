// cc tests/updater_digest_test.c -o digest && ./digest
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../libs/switchblade_host/updater_digest.h"

// SHA-256 known answers, including a two-block padding case and binary input.
static int check(const uint8_t *bytes, size_t len, const char expected[65]) {
    for (size_t split = 0; split <= len; ++split) {
        SbSha256Ctx ctx;
        char out[65];
        memset(out, '?', sizeof out);
        sb_sha256_init(&ctx);
        sb_sha256_update(&ctx, bytes, split);
        sb_sha256_update(&ctx, bytes + split, len - split);
        sb_sha256_final_hex(&ctx, out);
        if (memcmp(out, expected, sizeof out)) {
            fprintf(stderr, "digest mismatch: %zu bytes split at %zu\n", len, split);
            return 1;
        }
    }
    return 0;
}

int main(void) {
    uint8_t bytes[256];
    for (size_t i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)i;
    return check(bytes, 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") ||
           check((const uint8_t *)"abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") ||
           check((const uint8_t *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") ||
           check(bytes, sizeof bytes, "40aff2e9d2d8922e47afd4648e6967497158785fbd1da870e7110266bf944880");
}
