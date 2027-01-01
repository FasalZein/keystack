// Power source for the timer hold: alarms hold the computer awake only on mains power.
#pragma once
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// First line of <root>/<name>/<field> into buf; false when it cannot be read.
static inline bool os_lin_power_field(const char *root, const char *name, const char *field, char *buf, size_t cap) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s/%s", root, name, field);
    FILE *f = fopen(path, "re");
    if (!f) return false;
    bool ok = fgets(buf, (int)cap, f) != NULL;
    fclose(f);
    return ok;
}

// 1 mains, 2 battery, 0 unknown, from the supplies under `root`. Only the computer's own supplies
// count: a supply whose scope is Device (a mouse, keyboard or phone battery) is skipped. Any online
// Mains or USB supply wins; a discharging battery without one is battery.
static inline uint64_t os_lin_power_source_at(const char *root) {
    DIR *dir = opendir(root);
    if (!dir) return 0;
    bool mains = false, battery = false;
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (e->d_name[0] == '.') continue;
        char type[32], scope[32], buf[32];
        if (!os_lin_power_field(root, e->d_name, "type", type, sizeof type)) continue;
        if (os_lin_power_field(root, e->d_name, "scope", scope, sizeof scope) && strncmp(scope, "Device", 6) == 0) continue;
        bool is_mains = strncmp(type, "Mains", 5) == 0 || strncmp(type, "USB", 3) == 0;
        bool is_battery = strncmp(type, "Battery", 7) == 0;
        if (is_mains && os_lin_power_field(root, e->d_name, "online", buf, sizeof buf) && buf[0] == '1') mains = true;
        if (is_battery && os_lin_power_field(root, e->d_name, "status", buf, sizeof buf) &&
            strncmp(buf, "Discharging", 11) == 0) battery = true;
    }
    closedir(dir);
    return mains ? 1 : battery ? 2 : 0;
}

// 2 when the firmware's low-power profile is chosen (`root`/acpi/platform_profile), else 1.
static inline uint64_t os_lin_battery_saver_at(const char *root) {
    char buf[32];
    return os_lin_power_field(root, "acpi", "platform_profile", buf, sizeof buf) && strncmp(buf, "low-power", 9) == 0 ? 2 : 1;
}
static inline uint64_t os_lin_battery_saver(void) { return os_lin_battery_saver_at("/sys/firmware"); }

static inline uint64_t os_lin_power_source(void) { return os_lin_power_source_at("/sys/class/power_supply"); }
