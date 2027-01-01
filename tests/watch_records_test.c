// cc tests/watch_records_test.c -o records && ./records
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "../libs/switchblade_host/watch_records.h"

int main(void) {
    uint8_t scratch[10], pending[10];
    const uint8_t expected[] = "U\ta\nD\tbcd\n";
    for (size_t cap = 4; cap <= sizeof scratch; ++cap) {
        memset(scratch, '?', sizeof scratch);
        size_t n = 0;
        assert(sb_watch_append_record(scratch, cap, &n, 'U', "a", 1));
        assert(n == 4 && !memcmp(scratch, expected, n));
        bool fits = sb_watch_append_record(scratch, cap, &n, 'D', "bcd", 3);
        assert(fits == (cap == 10));
        assert(n == (fits ? 10 : 4) && !memcmp(scratch, expected, n));
        if (!fits) assert(scratch[4] == '?');

        size_t used = sb_watch_merge_records(pending, cap, 0, scratch, 0, false);
        assert(used == 0);
        used = sb_watch_merge_records(pending, cap, used, scratch, 4, false);
        assert(used == 4 && !memcmp(pending, expected, used));
        used = sb_watch_merge_records(pending, cap, used, scratch, 0, false);
        assert(used == 4 && !memcmp(pending, expected, used));
        used = sb_watch_merge_records(pending, cap, used, expected + 4, 6, false);
        if (fits) assert(used == 10 && !memcmp(pending, expected, used));
        else assert(used == 3 && !memcmp(pending, "F\t\n", used));
        used = sb_watch_merge_records(pending, cap, used, scratch, 0, true);
        assert(used == 3 && !memcmp(pending, "F\t\n", used));
    }
    return 0;
}
