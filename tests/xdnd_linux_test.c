// XDND source (libs/gui2/linux/x11_drag_out.h) against a real XDND target in a second X client, under Xvfb.
// Pointer input is made up (sb_xdnd_motion / release / escape are called directly): no xdotool, no XTest.
// Run by tests/desktop_linux.sh in the Linux VM:
//   clang -Wall -Wextra -Werror -Ilibs/gui2/linux tests/xdnd_linux_test.c $(pkg-config --cflags --libs xcb) -o xdnd-test
#define _GNU_SOURCE
#include "x11_drag_out.h"
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static xcb_atom_t atom(xcb_connection_t *c, const char *n) { return sb_xdnd_intern(c, n); }

static void reply(xcb_connection_t *c, xcb_window_t to, xcb_window_t self, xcb_atom_t type, uint32_t d1, uint32_t d4) {
    xcb_client_message_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = to;
    ev.type = type;
    ev.data.data32[0] = self;
    ev.data.data32[1] = d1;
    ev.data.data32[4] = d4;
    xcb_send_event(c, 0, to, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
    xcb_flush(c);
}

// The drop target: modes a accept, r refuse, s silent (no XdndStatus), f accept but never finish.
// Writes one line to out: "enter <ver> <first type>" then "leave", "drop <bytes>" or "drop-nofinish".
static void target(char mode, int out) {
    alarm(15);
    xcb_connection_t *c = xcb_connect(NULL, NULL);
    xcb_screen_t *scr = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t w = xcb_generate_id(c);
    uint32_t vals[2] = {1u, XCB_EVENT_MASK_PROPERTY_CHANGE};
    xcb_create_window(c, XCB_COPY_FROM_PARENT, w, scr->root, 100, 100, 200, 200, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      scr->root_visual, XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK, vals);
    uint32_t ver = 5u;
    xcb_atom_t aware = atom(c, "XdndAware"), status = atom(c, "XdndStatus"), finished = atom(c, "XdndFinished");
    xcb_atom_t enter = atom(c, "XdndEnter"), position = atom(c, "XdndPosition"), leave = atom(c, "XdndLeave");
    xcb_atom_t drop = atom(c, "XdndDrop"), sel = atom(c, "XdndSelection"), uri = atom(c, "text/uri-list");
    xcb_atom_t copy = atom(c, "XdndActionCopy"), prop = atom(c, "SB_XDND_TEST");
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, w, aware, XCB_ATOM_ATOM, 32, 1, &ver);
    xcb_map_window(c, w);
    free(xcb_get_input_focus_reply(c, xcb_get_input_focus(c), NULL));
    dprintf(out, "ready\n");
    xcb_window_t src = 0;
    xcb_generic_event_t *e;
    while ((e = xcb_wait_for_event(c))) {
        uint8_t t = e->response_type & 0x7f;
        if (t == XCB_CLIENT_MESSAGE) {
            xcb_client_message_event_t *m = (xcb_client_message_event_t *)e;
            src = m->data.data32[0];
            if (m->type == enter) {
                xcb_get_atom_name_reply_t *n = xcb_get_atom_name_reply(c, xcb_get_atom_name(c, m->data.data32[2]), NULL);
                dprintf(out, "enter %u %.*s\n", m->data.data32[1] >> 24, n ? xcb_get_atom_name_name_length(n) : 0,
                        n ? xcb_get_atom_name_name(n) : "");
                free(n);
            } else if (m->type == position && mode != 's') {
                reply(c, src, w, status, mode == 'r' ? 0u : 1u, mode == 'r' ? 0u : copy);
            } else if (m->type == leave) {
                dprintf(out, "leave\n");
                _exit(0);
            } else if (m->type == drop) {
                if (mode == 'f') { dprintf(out, "drop-nofinish\n"); }
                else { xcb_convert_selection(c, w, sel, uri, prop, m->data.data32[2]); xcb_flush(c); }
            }
        } else if (t == XCB_SELECTION_NOTIFY) {
            xcb_selection_notify_event_t *n = (xcb_selection_notify_event_t *)e;
            xcb_get_property_reply_t *r = n->property == XCB_ATOM_NONE ? NULL :
                xcb_get_property_reply(c, xcb_get_property(c, 1, w, prop, XCB_ATOM_ANY, 0, 1u << 20), NULL);
            int len = r ? xcb_get_property_value_length(r) : -1;
            dprintf(out, "drop %d %.*s\n", len, len > 0 ? len : 0, r ? (const char *)xcb_get_property_value(r) : "");
            free(r);
            reply(c, src, w, finished, 1u, copy);
            _exit(0);
        }
        free(e);
    }
    _exit(3);
}

typedef struct { pid_t pid; FILE *in; } Target;

static Target spawn(char mode) {
    int p[2];
    Target t = {0, NULL};
    if (pipe(p) != 0) return t;
    t.pid = fork();
    if (t.pid == 0) { close(p[0]); target(mode, p[1]); }
    close(p[1]);
    t.in = fdopen(p[0], "r");
    char line[64];
    if (!fgets(line, sizeof(line), t.in) || strcmp(line, "ready\n") != 0) fprintf(stderr, "target not ready\n");
    return t;
}

// Reads what the target said after the drag, all lines joined; reaps it.
static void finish_target(Target *t, char *said, size_t cap) {
    said[0] = '\0';
    if (t->pid > 0) { kill(t->pid, SIGTERM); waitpid(t->pid, NULL, 0); }
    char line[512];
    while (t->in && fgets(line, sizeof(line), t->in)) strncat(said, line, cap - strlen(said) - 1u);
    if (t->in) fclose(t->in);
}

// Runs the drag's event steps for up to ms, or until stop says so.
static void pump(xcb_connection_t *c, SbXdnd *d, int ms, bool (*stop)(const SbXdnd *)) {
    uint64_t end = sb_xdnd_now_ms() + (uint64_t)ms;
    while (sb_xdnd_now_ms() < end && !stop(d)) {
        xcb_generic_event_t *e = xcb_poll_for_event(c);
        if (e) { (void)sb_xdnd_event(d, e); free(e); }
        else { struct pollfd p = {.fd = xcb_get_file_descriptor(c), .events = POLLIN}; (void)poll(&p, 1, 20); }
        sb_xdnd_tick(d, sb_xdnd_now_ms());
    }
}
static bool answered(const SbXdnd *d) { return !d->waiting || d->phase == SB_XDND_DONE; }
static bool done(const SbXdnd *d) { return d->phase == SB_XDND_DONE; }

static const char *kFiles = "/tmp/xdnd one file\n/tmp/xdnd-two%";

// One drag over the target in mode; how it ends: release (r) or Escape (e). Returns the result.
static SbXdndResult drag(xcb_connection_t *c, xcb_window_t root, xcb_window_t src, char mode, char how,
                         int16_t x, int16_t y, char *said, size_t cap) {
    Target t = spawn(mode);
    SbXdnd d;
    if (!sb_xdnd_begin(&d, c, root, src, SB_DRAG_FILES, (const uint8_t *)kFiles, strlen(kFiles))) {
        finish_target(&t, said, cap);
        return 0;
    }
    d.status_ms = 400u;  // short limits so the hung cases end fast; the shipped values are SB_XDND_*_MS
    d.finish_ms = 600u;
    sb_xdnd_motion(&d, (int16_t)(x - 20), (int16_t)(y - 20), 1u);
    pump(c, &d, 1000, answered);
    sb_xdnd_motion(&d, x, y, 2u);
    pump(c, &d, 1000, answered);
    if (how == 'e') sb_xdnd_escape(&d);
    else sb_xdnd_release(&d, 3u);
    pump(c, &d, 3000, done);
    SbXdndResult r = d.phase == SB_XDND_DONE ? d.result : 0;
    sb_xdnd_end(&d);
    if (mode != 'f') { struct pollfd p = {.fd = fileno(t.in), .events = POLLIN}; (void)poll(&p, 1, 2000); usleep(100000); }
    finish_target(&t, said, cap);
    return r;
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    FILE *f1 = fopen("/tmp/xdnd one file", "w"), *f2 = fopen("/tmp/xdnd-two%", "w");
    if (f1) fclose(f1);
    if (f2) fclose(f2);
    xcb_connection_t *c = xcb_connect(NULL, NULL);
    if (xcb_connection_has_error(c)) { fprintf(stderr, "xdnd_linux_test: no X display\n"); return 2; }
    xcb_screen_t *scr = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t src = xcb_generate_id(c);
    xcb_create_window(c, XCB_COPY_FROM_PARENT, src, scr->root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY,
                      XCB_COPY_FROM_PARENT, 0, NULL);
    char said[1024];
    SbXdndResult r = drag(c, scr->root, src, 'a', 'r', 150, 150, said, sizeof(said));
    printf("accept: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_OK, "accepted drop finishes OK (got %d)", r);
    CHECK(strstr(said, "enter 5 text/uri-list\n") != NULL, "XdndEnter v5 offers text/uri-list first");
    const char *want = "drop 56 file:///tmp/xdnd%20one%20file\r\nfile:///tmp/xdnd-two%25\r\n";
    CHECK(strstr(said, want) != NULL, "target got the same uri-list as Wayland sends");
    r = drag(c, scr->root, src, 'r', 'r', 150, 150, said, sizeof(said));
    printf("refuse: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_REFUSED && strstr(said, "leave\n"), "refused target gets XdndLeave (got %d)", r);
    r = drag(c, scr->root, src, 'a', 'e', 150, 150, said, sizeof(said));
    printf("escape: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_ESCAPED && strstr(said, "leave\n") && !strstr(said, "drop"), "Escape leaves without a drop (got %d)", r);
    r = drag(c, scr->root, src, 's', 'r', 150, 150, said, sizeof(said));
    printf("silent: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_TIMEOUT && strstr(said, "leave\n"), "a target that never answers times out with XdndLeave (got %d)", r);
    r = drag(c, scr->root, src, 'f', 'r', 150, 150, said, sizeof(said));
    printf("no finish: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_TIMEOUT && strstr(said, "drop-nofinish"), "a drop never finished times out (got %d)", r);
    r = drag(c, scr->root, src, 'a', 'r', 1000, 700, said, sizeof(said));
    printf("nowhere: result %d, target said: %s", r, said);
    CHECK(r == SB_XDND_NO_TARGET && !strstr(said, "enter"), "release over no target ends (got %d)", r);
    // Two drags in a row keep working after a timeout (no state left behind).
    r = drag(c, scr->root, src, 'a', 'r', 150, 150, said, sizeof(said));
    CHECK(r == SB_XDND_OK, "a drag after the timeouts still drops (got %d)", r);
    xcb_disconnect(c);
    if (fails) { fprintf(stderr, "xdnd_linux_test: %d failed\n", fails); return 1; }
    printf("xdnd_linux_test: ok (7 drags)\n");
    return 0;
}
