// Live test: the launcher panel and a Standard (full) window open at once in one process.
// Runs under Xvfb + openbox (--x11) or headless sway (--wayland); see tests/shared_window_linux.sh.
// It resizes the full window, types into each window, moves focus, closes the full window
// through the window manager while the panel stays, reopens it, hides and shows the panel
// through ctl commands on the daemon socket while the full window stays, toggles full
// screen, measures CPU at rest with both windows open, and checks that the daemon socket
// file is the same one from start to end.
//
//   tests/shared_window_linux.sh <out-dir>   (inside scripts/linux-container.sh --exec)
#define _GNU_SOURCE
#include "shell_linux_internal.h"
#include <spawn.h>
#include <stdarg.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct Win {
    uint64_t h;
    const char *label;
    char text[128];
    uint32_t w_pt, h_pt;
    int n_text, n_resize, n_focus, n_quit, n_hotkey, n_blur;
    int watched_key, presses, repeats;
    bool visible, dirty;
    float r, g, b;
} Win;

static Win P = { .label = "panel", .w_pt = 750, .h_pt = 460, .r = 0.16f, .g = 0.20f, .b = 0.42f };
static Win F = { .label = "full", .w_pt = 900, .h_pt = 600, .r = 0.12f, .g = 0.36f, .b = 0.22f };
static bool wayland;
static const char *out_dir = "/out";
static int failures;
static char sock_path[256];
static struct stat sock_st0;

#define FULL_TITLE "Keystack Studio"
#define FULL_MATCH "'^Keystack Studio$'"
#define SWAY_MATCH "\"^Keystack Studio$\""

static void check(bool ok, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("%s: ", ok ? "PASS" : "FAIL");
    vprintf(fmt, ap);
    printf("\n");
    fflush(stdout);
    va_end(ap);
    if (!ok) failures++;
}

static int sh(const char *fmt, ...) {
    char cmd[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof(cmd), fmt, ap);
    va_end(ap);
    int rc = system(cmd);
    printf("  $ %s -> %d\n", cmd, rc);
    fflush(stdout);
    return rc;
}

static void draw(Win *w) {
    if (!w->h || !w->visible) return;
    QuadInst q[2];
    memset(q, 0, sizeof(q));
    q[0].rect = (blood_f32x4){ 0.0f, 0.0f, (float)w->w_pt, (float)w->h_pt };
    q[0].fill = (blood_f16x4){ (_Float16)w->r, (_Float16)w->g, (_Float16)w->b, (_Float16)1.0f };
    q[1].rect = (blood_f32x4){ 24.0f, 24.0f, (float)w->w_pt - 48.0f, 64.0f };
    q[1].radii = (blood_f16x4){ 12, 12, 12, 12 };
    q[1].fill = (blood_f16x4){ (_Float16)0.95f, (_Float16)0.95f, (_Float16)0.95f, (_Float16)0.25f };
    char line[256];
    int len = snprintf(line, sizeof(line), "%s %ux%u: %s", w->label, w->w_pt, w->h_pt, w->text);
    if (len < 0) len = 0;
    if (len >= (int)sizeof(line)) len = (int)sizeof(line) - 1;
    TextRun run;
    memset(&run, 0, sizeof(run));
    run.rect = (blood_f32x4){ 40.0f, 40.0f, (float)w->w_pt - 80.0f, 36.0f };
    run.byte_len = (uint32_t)len;
    run.size_milli = 24u * 16u;
    run.rgba[0] = run.rgba[1] = run.rgba[2] = 20u;
    run.rgba[3] = 255u;
    blood_ui_present_frame(w->h, q, 2, NULL, 0, NULL, 0, &run, 1, (const uint8_t *)line, (uint64_t)len,
                           NULL, 0, NULL, 0, NULL, 0, 0, 0);
    w->dirty = false;
}

static void handle(Win *w, const HostEvent *ev) {
    switch (ev->kind) {
    case GUI2_EV_TEXT: {
        size_t n = strlen(w->text);
        if (ev->b > 0 && ev->b < 128 && n + 1u < sizeof(w->text)) { w->text[n] = (char)ev->b; w->text[n + 1u] = '\0'; }
        w->n_text++;
        w->dirty = true;
        break;
    }
    case GUI2_EV_KEY:
        if (ev->a == w->watched_key) {
            if (ev->mods & UI_MOD_REPEAT) w->repeats++;
            else w->presses++;
        }
        break;
    case GUI2_EV_RESIZE:
        w->w_pt = (uint32_t)(ev->a / 16);
        w->h_pt = (uint32_t)(ev->b / 16);
        w->n_resize++;
        w->dirty = true;
        break;
    case GUI2_EV_FOCUS: w->n_focus++; break;
    case GUI2_EV_QUIT: w->n_quit++; break;
    case GUI2_EV_TICK: w->dirty = true; break;
    case GUI2_EV_HOTKEY: // ctl toggle/show: what the app does on its summon hotkey
        w->n_hotkey++;
        if (w == &P) { w->visible = !w->visible; blood_ui_set_visible(P.h, w->visible); w->dirty = true; }
        break;
    case GUI2_EV_BLUR: // ctl hide: the app hides the panel
        w->n_blur++;
        if (w == &P && w->visible) { w->visible = false; blood_ui_set_visible(P.h, 0); }
        break;
    default: break;
    }
}

// One loop turn: block on the panel (long wait), then take the full window's events.
// Input for the full window must end the panel's wait (cross-window wake).
static void turn(int panel_wait_ms) {
    HostEvent evs[64];
    uint64_t n = blood_ui_poll(P.h, (uint64_t)panel_wait_ms, evs, 64);
    for (uint64_t i = 0; i < n; i++) handle(&P, &evs[i]);
    if (F.h) {
        n = blood_ui_poll(F.h, 0, evs, 64);
        for (uint64_t i = 0; i < n; i++) handle(&F, &evs[i]);
    }
    if (P.dirty) draw(&P);
    if (F.h && F.dirty) draw(&F);
}

static void pump_ms(int ms) {
    uint64_t end = sb_sh_mono_ns() + (uint64_t)ms * 1000000uLL;
    while (sb_sh_mono_ns() < end) turn(50);
}

// Pumps with a 2 s panel wait until *counter >= want; returns the latency in ms or -1.
static int wait_for(const int *counter, int want, int max_ms) {
    uint64_t t0 = sb_sh_mono_ns();
    uint64_t end = t0 + (uint64_t)max_ms * 1000000uLL;
    while (*counter < want && sb_sh_mono_ns() < end) turn(2000);
    for (int i = 0; i < 5; i++) turn(20);
    return *counter >= want ? (int)((sb_sh_mono_ns() - t0) / 1000000uLL) : -1;
}

static void shot(const char *name) {
    pump_ms(300);
    if (wayland) sh("grim %s/wayland-%s.png", out_dir, name);
    else sh("import -window root %s/x11-%s.png", out_dir, name);
}

static void ctl(const char *cmd) {
    sh("python3 -c 'import socket,sys;s=socket.socket(socket.AF_UNIX);s.connect(sys.argv[1]);"
       "s.sendall(sys.argv[2].encode()+b\"\\n\");print(s.recv(16).decode().strip())' %s %s > /tmp/ctl.out 2>&1 &",
       sock_path, cmd);
}

static bool ctl_ok(void) {
    for (int i = 0; i < 40; i++) {
        pump_ms(50);
        FILE *f = fopen("/tmp/ctl.out", "r");
        char buf[32] = { 0 };
        if (f) { size_t n = fread(buf, 1, sizeof(buf) - 1u, f); (void)n; fclose(f); }
        if (strncmp(buf, "ok", 2) == 0) { unlink("/tmp/ctl.out"); return true; }
    }
    return false;
}

static void same_socket(const char *when) {
    struct stat st;
    bool ok = stat(sock_path, &st) == 0 && S_ISSOCK(st.st_mode) && st.st_ino == sock_st0.st_ino && st.st_dev == sock_st0.st_dev;
    check(ok, "daemon socket %s is the same file %s", sock_path, when);
}

static void focus_full(void) {
    if (wayland) sh("swaymsg '[title=%s] focus' >/dev/null", SWAY_MATCH);
    else sh("xdotool search --name %s windowactivate --sync %%1", FULL_MATCH);
}

static void type(const char *text) {
    if (wayland) sh("wtype -d 30 '%s'", text);
    else sh("xdotool type --delay 30 '%s'", text);
}

// Keep pumping during the hold: on Wayland repeat is a client-side timer.
static void hold(Win *w, const char *name, int key) {
    w->watched_key = key;
    w->presses = w->repeats = 0;
    if (wayland) sh("wtype -P %s -s 1200 -p %s &", name, name);
    else sh("xdotool keydown %s sleep 1.2 keyup %s &", name, name);
    int lat = wait_for(&w->repeats, 2, 1800);
    if (lat >= 0 && lat < 1400) pump_ms(1400 - lat);
    check(w->presses == 1 && w->repeats >= 2, "%s held %s: %d fresh, %d repeats",
          w->label, name, w->presses, w->repeats);
}

static void count_full(int want) {
    int rc = wayland ? sh("swaymsg -t get_tree -r | python3 -c 'import json,sys; "
                          "nodes=[json.load(sys.stdin)]; "
                          "[nodes.extend(n[\"nodes\"]+n[\"floating_nodes\"]) for n in nodes]; "
                          "assert sum(n.get(\"name\")==\"%s\" for n in nodes)==%d'", FULL_TITLE, want)
                     : sh("test $(wmctrl -l | grep -c '%s$') -eq %d", FULL_TITLE, want);
    check(rc == 0, "WM lists exactly %d full window(s)", want);
}

static void open_full(void) {
    const char *title = FULL_TITLE;
    F.h = blood_ui_open(900, 600, (const uint8_t *)title, strlen(title), UI_WINDOW_STANDARD);
    F.visible = F.h != 0;
    F.text[0] = '\0';
    F.n_text = F.n_quit = 0;
    if (F.h) blood_ui_set_min_size(F.h, 480.0f, 320.0f);
    draw(&F);
}

// A separate client owns focus before the panel summons an already visible window.
static int other_client(void) {
    Win w = { .label = "other", .w_pt = 400, .h_pt = 300, .visible = true, .r = 0.6f };
    w.h = blood_ui_open(400, 300, (const uint8_t *)"Other", 5, UI_WINDOW_STANDARD);
    if (!w.h) return 1;
    draw(&w);
    uint64_t end = sb_sh_mono_ns() + 15000000000ull;
    while (sb_sh_mono_ns() < end && !w.n_quit) {
        HostEvent ev[32];
        uint64_t n = blood_ui_poll(w.h, 100, ev, 32);
        for (uint64_t i = 0; i < n; i++) handle(&w, &ev[i]);
        if (w.dirty) draw(&w);
        if (w.n_focus && access("/tmp/other-ready", F_OK)) {
            FILE *f = fopen("/tmp/other-ready", "w");
            if (f) fclose(f);
        }
    }
    blood_ui_close(w.h);
    return w.n_focus ? 0 : 1;
}

static void raise_over_other(void) {
    int blurs = P.n_blur;
    if (!wayland) {
        // X11 lets the full window take focus without first hiding the floating panel.
        ctl("show");
        check(ctl_ok() && P.visible, "summon before focus handoff");
        pump_ms(350);
        int focused = F.n_focus;
        focus_full();
        check(wait_for(&F.n_focus, focused + 1, 2000) >= 0, "full window took focus from panel");
        pump_ms(350);
        check(P.visible && P.n_blur == blurs, "internal handoff keeps the panel open");
        shot("07-peer");
    }
    unlink("/tmp/other-ready");
    pid_t peer;
    char *args[] = { "shared_window_linux_test", "--other", "--demo", NULL };
    int rc = posix_spawn(&peer, "/proc/self/exe", NULL, NULL, args, environ);
    check(!rc, "launched independent foreground client");
    if (rc) return;
    uint64_t deadline = sb_sh_mono_ns() + 5000000000ull;
    while (sb_sh_mono_ns() < deadline && access("/tmp/other-ready", F_OK)) turn(50);
    check(!access("/tmp/other-ready", F_OK), "other client took keyboard focus");
    if (wayland) sh("swaymsg '[title=\"^Other$\"] focus' >/dev/null");
    else sh("wmctrl -a Other");
    pump_ms(250);
    if (!wayland) {
        check(!P.visible && P.n_blur == blurs + 1, "one blur when the full window loses focus to Other");
        if (P.visible) { ctl("hide"); ctl_ok(); }
    }
    shot("07-other");
    ctl("show");
    check(ctl_ok() && P.visible, "panel summoned over other client");
    pump_ms(300);
    int before = P.n_text;
    type("k");
    check(wait_for(&P.n_text, before + 1, 2000) >= 0, "activation key reaches panel");
    int focus = F.n_focus;
    int text = F.n_text;
    blood_ui_set_visible(F.h, 1);
    P.visible = false;
    blood_ui_set_visible(P.h, 0);
    if (wayland && getenv("KS_SWAY_DEFAULT")) {
        pump_ms(600);
        check(sh("swaymsg -t get_tree -r | python3 -c 'import json,sys; nodes=[json.load(sys.stdin)]; "
                 "[nodes.extend(n[\"nodes\"]+n[\"floating_nodes\"]) for n in nodes]; "
                 "assert any(n.get(\"name\")==\"%s\" and n[\"urgent\"] for n in nodes)'", FULL_TITLE) == 0,
              "default sway marks the full window urgent");
    } else {
        int lat = wait_for(&F.n_focus, focus + 1, 2200);
        type("z");
        pump_ms(300);
        check(lat >= 0 && F.n_text == text + 1 && F.text[text] == 'z', "raise over other client gets keys (%d ms)", lat);
    }
    count_full(1);
    shot(wayland && getenv("KS_SWAY_DEFAULT") ? "08-urgent" : "08-raised");
    if (wayland) sh("swaymsg '[title=\"^Other$\"] kill' >/dev/null");
    else sh("wmctrl -c Other");
    int status;
    check(waitpid(peer, &status, 0) == peer && WIFEXITED(status) && !WEXITSTATUS(status), "other client exited");
}

int main(int argc, char **argv) {
    // A successful --toggle exits in the real daemon client constructor. Never start
    // another fixture if the test panel is missing or did not acknowledge the command.
    if (argc == 2 && !strcmp(argv[1], "--toggle")) return 1;
    if (argc >= 2 && !strcmp(argv[1], "--other")) return other_client();
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--wayland") == 0) wayland = true;
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_dir = argv[++i];
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("shared_window_linux_test: %s\n", wayland ? "Wayland (sway)" : "X11 (Xvfb + openbox)");

    P.h = blood_ui_open(750, 460, (const uint8_t *)"Keystack", 8, UI_WINDOW_FLOATING_PANEL | UI_WINDOW_SCALE_1X);
    check(P.h != 0, "panel opens");
    if (!P.h) return 1;
    P.visible = true;
    draw(&P);
    check(sb_sh_resolve_daemon_sock_path(sock_path, sizeof(sock_path), false) && stat(sock_path, &sock_st0) == 0,
          "panel owns the daemon socket at start");
    if (!wayland) check(blood_ui_register_hotkey(P.h, 7, 40, UI_MOD_CMD), "registered Ctrl+K on panel");
    open_full();
    check(F.h != 0, "full window opens next to the panel");
    if (!F.h) return 1;
    same_socket("after the full window opened");
    pump_ms(800);
    shot("01-both-open");

    if (getenv("KS_RAISE_ONLY")) {
        ctl("hide");
        check(ctl_ok() && !P.visible, "panel hidden before other client launches");
        raise_over_other();
        blood_ui_close(F.h);
        blood_ui_close(P.h);
        return failures ? 1 : 0;
    }

    // Resize the full window through the window manager.
    uint32_t w0 = F.w_pt;
    int r0 = F.n_resize;
    if (wayland) sh("swaymsg '[title=%s] floating enable, resize set 1100 700' >/dev/null", SWAY_MATCH);
    else sh("xdotool search --name %s windowsize %%1 1100 700", FULL_MATCH);
    int lat = wait_for(&F.n_resize, r0 + 1, 3000);
    check(lat >= 0 && F.w_pt != w0, "full window resized by the WM: %ux%u (was %u wide), panel still %ux%u",
          F.w_pt, F.h_pt, w0, P.w_pt, P.h_pt);

    // ctl hide while the full window stays.
    count_full(1);
    ctl("hide");
    check(ctl_ok() && !P.visible && P.n_blur == 1, "ctl hide hides the panel (blur=%d)", P.n_blur);
    check(F.h && F.visible, "full window stays while the panel hides");

    // Focus and type into the full window; the loop sits in the panel's 2 s wait.
    blood_ui_set_visible(F.h, 1);
    type("full");
    lat = wait_for(&F.n_text, 4, 4000);
    check(lat >= 0 && strcmp(F.text, "full") == 0 && P.n_text == 0,
          "typing reaches the full window only: full='%s' panel='%s' (%d ms)", F.text, P.text, lat);
    check(lat >= 0 && lat < 1500, "full-window input ends the panel's 2 s wait (%d ms)", lat);
    hold(&F, "Return", 13);
    hold(&F, "Down", 0xF701);
    shot("02-panel-hidden-full-typed");

    // ctl toggle shows the panel again; it takes focus and typing goes to it.
    ctl("toggle");
    check(ctl_ok() && P.visible, "ctl toggle shows the panel");
    pump_ms(500);
    type("pan");
    lat = wait_for(&P.n_text, 3, 4000);
    check(lat >= 0 && strcmp(P.text, "pan") == 0 && strcmp(F.text, "full") == 0,
          "typing reaches the panel after it shows: panel='%s' full='%s'", P.text, F.text);
    hold(&P, "BackSpace", 127);
    hold(&P, "Down", 0xF701);
    hold(&P, "Return", 13);
    shot("03-panel-shown-typed");

    if (!wayland) {
        // X11: move focus back to the full window while the panel stays visible.
        int f1 = F.n_focus;
        focus_full();
        type("2");
        lat = wait_for(&F.n_text, 5, 4000);
        check(lat >= 0 && strcmp(F.text, "full2") == 0 && strcmp(P.text, "pan") == 0,
              "focus moves back to the full window: full='%s' panel='%s'", F.text, P.text);
        check(F.n_focus > f1, "the full window gets its own focus event (%d)", F.n_focus - f1);
        pump_ms(800);
        check(P.visible && P.n_blur == 1, "focusing the full window does not hide the panel (blur=%d)", P.n_blur);
    }

    for (int cycle = 1; cycle <= 3; cycle++) {
        if (wayland) sh("swaymsg '[title=%s] kill' >/dev/null", SWAY_MATCH);
        else sh("wmctrl -c '%s'", FULL_TITLE);
        lat = wait_for(&F.n_quit, 1, 3000);
        check(lat >= 0 && F.n_quit == 1 && P.n_quit == 0, "WM close %d reaches only the full window", cycle);
        blood_ui_close(F.h);
        F.h = 0;
        F.visible = false;
        pump_ms(300);
        count_full(0);
        ctl("ping");
        check(ctl_ok() && P.visible && !P.n_quit, "panel stays visible and answers ctl ping");
        same_socket("after WM close");
        if (cycle == 1) shot("04-full-closed-panel-stays");

        // Hide, then summon with the original X grab or sway binding. No re-registration.
        ctl("hide");
        check(ctl_ok() && !P.visible, "panel hidden before hotkey");
        int before = P.n_hotkey;
        sh(wayland ? "wtype -k F8" : "xdotool key ctrl+k");
        lat = wait_for(&P.n_hotkey, before + 1, 3000);
        check(lat >= 0 && P.visible && P.n_hotkey == before + 1, "summon hotkey survives close %d", cycle);
        ctl("hide");
        check(ctl_ok() && !P.visible, "hide panel before opening");
        open_full();
        check(F.h != 0, "reopen %d", cycle);
        if (!F.h) return 1;
        pump_ms(500);
        type("again");
        lat = wait_for(&F.n_text, 5, 4000);
        check(lat >= 0 && !strcmp(F.text, "again"), "new window gets keys without external focus: '%s'", F.text);
        ctl("show");
        check(ctl_ok() && P.visible, "panel takes keyboard over open window");
        pump_ms(300);
        int focus = F.n_focus;
        ctl("hide");
        check(ctl_ok() && !P.visible, "panel yields keyboard");
        blood_ui_set_visible(F.h, 1);
        type("raised");
        lat = wait_for(&F.n_text, 11, 3000);
        check(lat >= 0 && F.n_focus > focus && !strcmp(F.text, "againraised") && !strcmp(P.text, "pan"),
              "raise %d refocuses same window: full='%s', panel='%s'", cycle, F.text, P.text);
        count_full(1);
        ctl("show");
        check(ctl_ok() && P.visible, "panel shows beside reopened window");
        pump_ms(300);
    }
    shot("05-reopened-both");

    // Clipboard: written through the full window, read back through both windows.
    {
        const char *clip = "keystack-two-windows";
        bool wrote = blood_ui_clipboard_write(F.h, (const uint8_t *)clip, strlen(clip)) == 1;
        pump_ms(300);
        uint8_t got_p[64] = { 0 }, got_f[64] = { 0 };
        uint64_t np = blood_ui_clipboard_read(P.h, got_p, sizeof(got_p) - 1u);
        uint64_t nf = blood_ui_clipboard_read(F.h, got_f, sizeof(got_f) - 1u);
        check(wrote && np == strlen(clip) && nf == np && memcmp(got_p, clip, np) == 0 && memcmp(got_f, clip, nf) == 0,
              "clipboard written via the full window reads back via both: panel='%s' full='%s'", got_p, got_f);
    }

    // Full screen.
    r0 = F.n_resize;
    uint32_t fw = F.w_pt;
    check(blood_ui_toggle_fullscreen(F.h) == 1, "toggle_fullscreen accepted");
    wait_for(&F.n_resize, r0 + 1, 3000);
    check(F.w_pt > fw, "full screen grows the full window: %ux%u (was %u wide)", F.w_pt, F.h_pt, fw);
    shot("06-fullscreen");
    r0 = F.n_resize;
    blood_ui_toggle_fullscreen(F.h);
    wait_for(&F.n_resize, r0 + 1, 3000);
    check(F.w_pt < 2000u, "leaving full screen restores the size: %ux%u", F.w_pt, F.h_pt);

    // CPU at rest with both windows open: the loop blocks in 2 s waits.
    pump_ms(1000);
    struct rusage ru0, ru1;
    getrusage(RUSAGE_SELF, &ru0);
    uint64_t t0 = sb_sh_mono_ns();
    int turns = 0;
    while (sb_sh_mono_ns() - t0 < 6000000000uLL) { turn(2000); turns++; }
    getrusage(RUSAGE_SELF, &ru1);
    double cpu_s = (double)(ru1.ru_utime.tv_sec - ru0.ru_utime.tv_sec) + (double)(ru1.ru_utime.tv_usec - ru0.ru_utime.tv_usec) / 1e6 +
                   (double)(ru1.ru_stime.tv_sec - ru0.ru_stime.tv_sec) + (double)(ru1.ru_stime.tv_usec - ru0.ru_stime.tv_usec) / 1e6;
    double wall_s = (double)(sb_sh_mono_ns() - t0) / 1e9;
    printf("CPU at rest, both windows open: %.4f s CPU over %.2f s wall (%.2f%%), %d loop turns\n",
           cpu_s, wall_s, 100.0 * cpu_s / wall_s, turns);
    check(cpu_s / wall_s < 0.02 && turns < 40, "no busy waiting at rest (%.2f%% CPU, %d turns in %.1f s)", 100.0 * cpu_s / wall_s, turns, wall_s);

    ctl("hide");
    check(ctl_ok() && !P.visible, "panel hidden before other client launches");
    raise_over_other();
    same_socket("at the end");
    blood_ui_close(F.h);
    blood_ui_close(P.h);
    printf("shared_window_linux_test: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
