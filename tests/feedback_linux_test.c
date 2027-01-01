// cc -std=c11 tests/feedback_linux_test.c libs/gui2/linux/notify_linux.c -o feedback-test
// Exercise all three notification commands without a shell or desktop session.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../libs/gui2/linux/gui2_linux.h"

extern uint64_t ks_set_feedback(uint64_t enabled);
static const char *backend;
static bool expected;
static const char *wanted = "complete";
static unsigned calls;

bool gui2_linux_shell_is_headless(uint64_t host) { return host == 0; }
bool gui2_linux_has_cmd(const char *name) { return !strcmp(name, backend); }
bool gui2_linux_spawn_detached(char *const argv[]) {
    bool named = false, sound = false, suppressed = false, title = false;
    assert(!strcmp(argv[0], backend));
    for (unsigned i = 1; argv[i]; i++) {
        sound |= strstr(argv[i], "sound-name") != NULL;
        named |= strstr(argv[i], wanted) != NULL;
        suppressed |= strstr(argv[i], "suppress-sound") != NULL;
        title |= strstr(argv[i], "Demo") != NULL;
    }
    assert(title && sound == expected && named == expected);
    assert(suppressed == (!expected && strcmp(backend, "notify-send") != 0));
    calls++;
    return true;
}

int main(void) {
    const char *commands[] = {"notify-send", "busctl", "gdbus"};
    for (unsigned i = 0; i < 3; i++) {
        backend = commands[i];
        for (unsigned j = 0; j < 3; j++) {
            expected = j != 1;
            assert(ks_set_feedback(expected));
            assert(switchblade_mac_notify(1, (const uint8_t *)"Demo", 4, (const uint8_t *)"Done", 4));
        }
    }
    const char *names[] = {"complete", "message", "bell", "dialog-information", "no sound"};
    for (unsigned i = 0; i < 3; i++) {
        backend = commands[i];
        for (unsigned j = 0; j < 5; j++) {
            wanted = names[j];
            expected = j != 4;
            assert(ks_set_feedback(1u | (uint64_t)j << 8));
            assert(switchblade_mac_notify(1, (const uint8_t *)"Demo", 4, (const uint8_t *)"Done", 4));
        }
    }
    assert(calls == 24);
    puts("24 isolated banners: all three notification commands followed on/off/on and every chosen sound");
}
