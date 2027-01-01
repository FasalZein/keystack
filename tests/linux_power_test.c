// Table test of the Linux power source over made-up sysfs folders (no Linux needed):
//   clang -std=c11 -O2 -Wall -Wextra -Werror -Ilibs/gui2/linux tests/linux_power_test.c \
//     -o .build/linux_power_test && .build/linux_power_test
#define _DEFAULT_SOURCE
#include "os_linux_power.h"
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { const char *name, *type, *scope, *online, *status; } Supply;

static void put(const char *dir, const char *field, const char *value) {
    if (!value) return;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, field);
    FILE *f = fopen(path, "w");
    assert(f);
    fprintf(f, "%s\n", value);
    fclose(f);
}

static uint64_t run(const char *base, int row, const Supply *s, int n) {
    char root[256];
    snprintf(root, sizeof root, "%s/case%d", base, row);
    assert(mkdir(root, 0700) == 0);
    for (int i = 0; i < n; i++) {
        char dir[512];
        snprintf(dir, sizeof dir, "%s/%s", root, s[i].name);
        assert(mkdir(dir, 0700) == 0);
        put(dir, "type", s[i].type);
        put(dir, "scope", s[i].scope);
        put(dir, "online", s[i].online);
        put(dir, "status", s[i].status);
    }
    return os_lin_power_source_at(root);
}

int main(void) {
    char base[] = "/tmp/sb_linux_power_XXXXXX";
    assert(mkdtemp(base));
    const Supply mouse = { "hid-00:11-battery", "Battery", "Device", NULL, "Discharging" };
    const Supply phone = { "usb-phone", "USB", "Device", "1", NULL };
    const Supply bat_out = { "BAT0", "Battery", NULL, NULL, "Discharging" };
    const Supply bat_sys = { "BAT1", "Battery", "System", NULL, "Discharging" };
    const Supply bat_full = { "BAT0", "Battery", NULL, NULL, "Full" };
    const Supply ac_on = { "AC", "Mains", NULL, "1", NULL };
    const Supply ac_off = { "AC", "Mains", NULL, "0", NULL };
    const Supply usbc_on = { "ucsi-source-psy-1", "USB", "System", "1", NULL };
    struct { const char *what; Supply s[3]; int n; uint64_t want; } rows[] = {
        { "empty tree", { {0} }, 0, 0 },
        { "desktop, no Mains entry, wireless mouse", { mouse }, 1, 0 },
        { "desktop, mouse and a charging phone", { mouse, phone }, 2, 0 },
        { "laptop on AC, mouse", { ac_on, bat_full, mouse }, 3, 1 },
        { "laptop on battery", { ac_off, bat_out }, 2, 2 },
        { "laptop on battery with System scope", { bat_sys }, 1, 2 },
        { "laptop on battery, mouse", { bat_out, mouse }, 2, 2 },
        { "laptop on USB-C power", { usbc_on, bat_full }, 2, 1 },
        { "AC online wins over a discharging battery", { ac_on, bat_out }, 2, 1 },
    };
    int failed = 0;
    for (int i = 0; i < (int)(sizeof rows / sizeof rows[0]); i++) {
        uint64_t got = run(base, i, rows[i].s, rows[i].n);
        if (got != rows[i].want) { printf("FAIL %s: got %llu want %llu\n", rows[i].what, (unsigned long long)got, (unsigned long long)rows[i].want); failed++; }
    }
    char missing[300];
    snprintf(missing, sizeof missing, "%s/none", base);
    if (os_lin_power_source_at(missing) != 0) { printf("FAIL missing folder\n"); failed++; }
    // The low-power profile is the battery saver; any other profile, or none, is not.
    char acpi[320];
    snprintf(acpi, sizeof acpi, "%s/acpi", base);
    assert(mkdir(acpi, 0700) == 0);
    if (os_lin_battery_saver_at(base) != 1) { printf("FAIL no platform profile\n"); failed++; }
    put(acpi, "platform_profile", "balanced");
    if (os_lin_battery_saver_at(base) != 1) { printf("FAIL balanced profile\n"); failed++; }
    put(acpi, "platform_profile", "low-power");
    if (os_lin_battery_saver_at(base) != 2) { printf("FAIL low-power profile\n"); failed++; }
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    if (system(cmd) != 0) printf("note: could not remove %s\n", base);
    if (failed) return 1;
    printf("linux_power_test: ok\n");
    return 0;
}
