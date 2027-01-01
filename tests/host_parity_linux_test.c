// Standalone, no system bus or real applications. See scripts/test-native.sh.
#include "../libs/gui2/linux/gui2_linux.h"
#include <assert.h>
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static uint64_t os_lin_mono_ns(void) { return 1; }

bool gui2_linux_shell_is_headless(uint64_t host) { (void)host; return true; }
void gui2_linux_shell_post_menu(uint64_t host, int32_t event, int32_t value) {
    (void)host; (void)event; (void)value;
    assert(false);
}
#include "../libs/gui2/linux/os_linux_menus.h"
#include "../libs/gui2/linux/os_linux_bluetooth.h"

static char *roles[] = { "application", "frame", "menu bar", "menu", "menu item" };
static char *names[] = { "Demo", "Demo window", "", "File", "New" };
static int presses;
static int children(void *p, void **err) { (void)err; return p != &roles[4]; }
static void *child(void *p, int ix, void **err) { (void)err; assert(ix == 0); return (char **)p + 1; }
static char *role(void *p, void **err) { (void)err; return *(char **)p; }
static char *name(void *p, void **err) { (void)err; return names[(char **)p - roles]; }
static void noop(void *p) { (void)p; }
static void *identity(void *p) { return p; }
static int enabled(void *p, int bit) { (void)p; return bit == 8 || bit == 24; }
static int actions(void *p, void **err) { (void)p; (void)err; return 1; }
static char *verb(void *p, int i, void **err) { (void)p; (void)i; (void)err; return "click"; }
static int invoke(void *p, int i, void **err) { (void)err; assert(p == &roles[4] && i == 0); presses++; return 1; }

int main(void) {
    mi = (LinuxMenuApi){ .accessible_get_child_count = children, .accessible_get_child_at_index = child,
        .accessible_get_role_name = role, .accessible_get_name = name, .unref = noop, .release = noop,
        .accessible_get_state_set = identity, .state_set_contains = enabled, .accessible_get_action_iface = identity,
        .action_get_n_actions = actions, .action_get_action_name = verb, .action_do_action = invoke };
    LinuxMenu menu = { .deadline = UINT64_MAX };
    linux_menu_walk(&menu, roles, 0, -1, "", "");
    assert(!strcmp(menu.bytes, "P\t0\t0\tFile\nI\t1\t0\t1\t0\t\tNew\n"));
    menu.press = "0.0\tFile\tNew";
    names[4] = "Close";
    linux_menu_walk(&menu, roles, 0, -1, "", "");
    assert(!menu.pressed && !presses);
    names[4] = "New";
    linux_menu_walk(&menu, roles, 0, -1, "", "");
    assert(menu.pressed && presses == 1);

    BluezJob job = {0};
    BluezDevice demo = { .alias = "Demo", .icon = "input-keyboard", .battery = 68, .connected = 1 };
    uint64_t addr = bluez_address("02:11:22:33:44:Ab");
    assert(addr == 0x0211223344ab && !bluez_address("02:11:22:33:44:GG"));
    bluez_status(&job, "ready");
    bluez_row(&job, &demo, addr);
    demo.alias = "bad\nSTATUS\tdenied";
    bluez_row(&job, &demo, addr);
    assert(!strcmp(job.bytes, "BT_V1\nSTATUS\tready\nBT\t0211223344AB\tDemo\tkeyboard\t1\t68\t-\t-\t-\t0\n"));
    puts("menu selection and BlueZ rows passed");
}
