// Outgoing X11 drags: an XDND (version 5) source over XCB. The payload (kinds, MIME types, bytes) is the one the
// Wayland source sends (drag_out_payload.h). SbXdnd is the drag's one state record and the sb_xdnd_* functions
// below are the only places that change it, so tests/xdnd_linux_test.c can drive the same steps with made-up
// pointer input against a real XDND target under Xvfb. shell_linux.c defines SB_SH_XDND_IMPL to compile the
// shell entry, sb_sh_xcb_drag_out, which grabs the pointer and keyboard and runs the drag to its end.
#ifndef SB_X11_DRAG_OUT_H
#define SB_X11_DRAG_OUT_H
#include "drag_out_payload.h"
#include <stdio.h>
#include <time.h>
#include <xcb/xcb.h>

#define SB_XDND_VERSION 5u
// A target answers each XdndPosition within a frame or two. Past 1.5 s without an XdndStatus the target is
// taken as hung: a release then drops nothing (XdndLeave) instead of leaving the pointer stuck in the drag.
#define SB_XDND_STATUS_MS 1500u
// After XdndDrop the target fetches the bytes and sends XdndFinished. A picture of SB_DRAG_PICTURE_MAX on a slow
// app takes a few seconds; 10 s bounds a target that never finishes, after which the drag is over for us.
#define SB_XDND_FINISH_MS 10000u

typedef enum { SB_XDND_DRAGGING = 0, SB_XDND_RELEASED, SB_XDND_DROPPED, SB_XDND_DONE } SbXdndPhase;
typedef enum { SB_XDND_OK = 1, SB_XDND_REFUSED, SB_XDND_NO_TARGET, SB_XDND_ESCAPED, SB_XDND_TIMEOUT } SbXdndResult;

enum {
    SBX_AWARE, SBX_SELECTION, SBX_ENTER, SBX_POSITION, SBX_STATUS, SBX_LEAVE, SBX_DROP, SBX_FINISHED,
    SBX_ACTION_COPY, SBX_TYPE_LIST, SBX_TARGETS, SBX_ATOM_COUNT
};

typedef struct SbXdnd {
    xcb_connection_t *c;
    xcb_window_t      root, src;
    xcb_atom_t        atom[SBX_ATOM_COUNT];
    xcb_atom_t        mime_atom[SB_DRAG_MIME_MAX];
    const char       *mime[SB_DRAG_MIME_MAX];
    size_t            nmime;
    uint64_t          kind;
    char             *what;
    size_t            len;
    SbXdndPhase       phase;
    SbXdndResult      result;
    xcb_window_t      target;     // XdndAware window under the pointer, or XCB_WINDOW_NONE
    uint32_t          target_ver;
    bool              accepted;   // last XdndStatus accepted
    bool              waiting;    // an XdndPosition is out without its XdndStatus
    bool              moved;      // the pointer moved while waiting: send one more XdndPosition on status
    int16_t           x, y;
    uint32_t          time;
    uint64_t          deadline_ms; // waiting for status (released) or finished (dropped)
    uint32_t          status_ms, finish_ms;
    uint32_t          sent_bytes;  // bytes written by SelectionRequest answers, for the log and tests
} SbXdnd;

static inline uint64_t sb_xdnd_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static inline xcb_atom_t sb_xdnd_intern(xcb_connection_t *c, const char *name) {
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, (uint16_t)strlen(name), name), NULL);
    xcb_atom_t a = r ? r->atom : XCB_ATOM_NONE;
    free(r);
    return a;
}

static inline void sb_xdnd_send(SbXdnd *d, xcb_window_t to, int which, uint32_t d1, uint32_t d2, uint32_t d3, uint32_t d4) {
    xcb_client_message_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.response_type = XCB_CLIENT_MESSAGE;
    ev.format = 32;
    ev.window = to;
    ev.type = d->atom[which];
    ev.data.data32[0] = d->src;
    ev.data.data32[1] = d1;
    ev.data.data32[2] = d2;
    ev.data.data32[3] = d3;
    ev.data.data32[4] = d4;
    xcb_send_event(d->c, 0, to, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
}

// Takes a copy of what; false (and nothing to end) when the payload fails its checks or the atoms cannot be had.
static inline bool sb_xdnd_begin(SbXdnd *d, xcb_connection_t *c, xcb_window_t root, xcb_window_t src, uint64_t kind,
                                 const uint8_t *what, size_t len) {
    static const char *names[SBX_ATOM_COUNT] = {
        "XdndAware", "XdndSelection", "XdndEnter", "XdndPosition", "XdndStatus", "XdndLeave", "XdndDrop",
        "XdndFinished", "XdndActionCopy", "XdndTypeList", "TARGETS"};
    memset(d, 0, sizeof(*d));
    if (!c || !what || len == 0u || len > SB_DRAG_WHAT_MAX) return false;
    d->what = (char *)malloc(len + 1u);
    if (!d->what) return false;
    memcpy(d->what, what, len);
    d->what[len] = '\0';
    d->len = len;
    d->kind = kind;
    if (!sb_drag_check(kind, d->what, len) || (d->nmime = sb_drag_mimes(kind, d->mime)) == 0u) {
        free(d->what);
        d->what = NULL;
        return false;
    }
    d->c = c;
    d->root = root;
    d->src = src;
    d->status_ms = SB_XDND_STATUS_MS;
    d->finish_ms = SB_XDND_FINISH_MS;
    d->x = d->y = -1;
    for (int i = 0; i < SBX_ATOM_COUNT; i++) d->atom[i] = sb_xdnd_intern(c, names[i]);
    for (size_t i = 0u; i < d->nmime; i++) d->mime_atom[i] = sb_xdnd_intern(c, d->mime[i]);
    xcb_change_property(c, XCB_PROP_MODE_REPLACE, src, d->atom[SBX_TYPE_LIST], XCB_ATOM_ATOM, 32, (uint32_t)d->nmime,
                        d->mime_atom);
    // The press time is not kept by the shell; CurrentTime ownership lets the target convert with any timestamp.
    xcb_set_selection_owner(c, src, d->atom[SBX_SELECTION], XCB_CURRENT_TIME);
    xcb_flush(c);
    return true;
}

static inline void sb_xdnd_finish(SbXdnd *d, SbXdndResult r) {
    d->phase = SB_XDND_DONE;
    d->result = r;
    d->target = XCB_WINDOW_NONE;
    d->waiting = false;
    xcb_flush(d->c);
}

// XdndAware version of w, 0 when it is not a drop target.
static inline uint32_t sb_xdnd_aware(SbXdnd *d, xcb_window_t w) {
    xcb_get_property_reply_t *r = xcb_get_property_reply(
        d->c, xcb_get_property(d->c, 0, w, d->atom[SBX_AWARE], XCB_ATOM_ATOM, 0, 1), NULL);
    uint32_t v = 0u;
    if (r && r->format == 32 && xcb_get_property_value_length(r) >= 4) v = *(uint32_t *)xcb_get_property_value(r);
    free(r);
    return v;
}

// Deepest XdndAware window at root (x, y), walking down from the root; never the drag's own window.
static inline xcb_window_t sb_xdnd_find(SbXdnd *d, int16_t x, int16_t y, uint32_t *ver) {
    xcb_window_t w = d->root;
    for (int depth = 0; depth < 32; depth++) {
        xcb_translate_coordinates_reply_t *r =
            xcb_translate_coordinates_reply(d->c, xcb_translate_coordinates(d->c, d->root, w, x, y), NULL);
        xcb_window_t child = r ? r->child : XCB_WINDOW_NONE;
        free(r);
        if (child == XCB_WINDOW_NONE || child == d->src) return XCB_WINDOW_NONE;
        uint32_t v = sb_xdnd_aware(d, child);
        if (v >= 3u) { *ver = v; return child; }
        w = child;
    }
    return XCB_WINDOW_NONE;
}

static inline void sb_xdnd_position(SbXdnd *d) {
    sb_xdnd_send(d, d->target, SBX_POSITION, 0u, ((uint32_t)(uint16_t)d->x << 16) | (uint16_t)d->y, d->time,
                 d->atom[SBX_ACTION_COPY]);
    d->waiting = true;
    d->moved = false;
    d->deadline_ms = sb_xdnd_now_ms() + d->status_ms;
}

static inline void sb_xdnd_motion(SbXdnd *d, int16_t x, int16_t y, uint32_t time) {
    if (d->phase != SB_XDND_DRAGGING) return;
    d->x = x;
    d->y = y;
    d->time = time;
    uint32_t ver = 0u;
    xcb_window_t t = sb_xdnd_find(d, x, y, &ver);
    if (t != d->target) {
        if (d->target != XCB_WINDOW_NONE) sb_xdnd_send(d, d->target, SBX_LEAVE, 0u, 0u, 0u, 0u);
        d->target = t;
        d->accepted = false;
        d->waiting = false;
        if (t != XCB_WINDOW_NONE) {
            d->target_ver = ver < SB_XDND_VERSION ? ver : SB_XDND_VERSION;
            uint32_t t1 = d->nmime > 0u ? d->mime_atom[0] : 0u, t2 = d->nmime > 1u ? d->mime_atom[1] : 0u;
            uint32_t t3 = d->nmime > 2u ? d->mime_atom[2] : 0u;
            sb_xdnd_send(d, t, SBX_ENTER, (d->target_ver << 24) | (d->nmime > 3u ? 1u : 0u), t1, t2, t3);
        }
    }
    if (d->target == XCB_WINDOW_NONE) { xcb_flush(d->c); return; }
    // One XdndPosition in flight at a time (XDND spec); a move meanwhile is sent when the status comes.
    if (d->waiting) d->moved = true;
    else sb_xdnd_position(d);
    xcb_flush(d->c);
}

static inline void sb_xdnd_drop_or_leave(SbXdnd *d) {
    if (d->accepted) {
        sb_xdnd_send(d, d->target, SBX_DROP, 0u, d->time, 0u, 0u);
        d->phase = SB_XDND_DROPPED;
        d->deadline_ms = sb_xdnd_now_ms() + d->finish_ms;
        xcb_flush(d->c);
    } else {
        sb_xdnd_send(d, d->target, SBX_LEAVE, 0u, 0u, 0u, 0u);
        sb_xdnd_finish(d, SB_XDND_REFUSED);
    }
}

static inline void sb_xdnd_release(SbXdnd *d, uint32_t time) {
    if (d->phase != SB_XDND_DRAGGING) return;
    if (time) d->time = time;
    if (d->target == XCB_WINDOW_NONE) { sb_xdnd_finish(d, SB_XDND_NO_TARGET); return; }
    // The answer to the last position decides; wait for it, bounded by the status deadline already set.
    if (d->waiting) { d->phase = SB_XDND_RELEASED; return; }
    sb_xdnd_drop_or_leave(d);
}

static inline void sb_xdnd_escape(SbXdnd *d) {
    if (d->phase == SB_XDND_DONE) return;
    if (d->target != XCB_WINDOW_NONE) sb_xdnd_send(d, d->target, SBX_LEAVE, 0u, 0u, 0u, 0u);
    sb_xdnd_finish(d, SB_XDND_ESCAPED);
}

static inline void sb_xdnd_tick(SbXdnd *d, uint64_t now_ms) {
    if (d->phase == SB_XDND_DONE || !d->deadline_ms || now_ms < d->deadline_ms) return;
    if (d->phase == SB_XDND_DROPPED) { sb_xdnd_finish(d, SB_XDND_TIMEOUT); return; }
    if (d->waiting && d->phase == SB_XDND_RELEASED) {
        sb_xdnd_send(d, d->target, SBX_LEAVE, 0u, 0u, 0u, 0u);
        sb_xdnd_finish(d, SB_XDND_TIMEOUT);
    }
}

static inline void sb_xdnd_answer(SbXdnd *d, const xcb_selection_request_event_t *req) {
    xcb_atom_t prop = req->property != XCB_ATOM_NONE ? req->property : req->target;
    bool ok = false;
    if (req->selection == d->atom[SBX_SELECTION] && d->what) {
        if (req->target == d->atom[SBX_TARGETS]) {
            xcb_atom_t list[SB_DRAG_MIME_MAX + 1u];
            list[0] = d->atom[SBX_TARGETS];
            for (size_t i = 0u; i < d->nmime; i++) list[i + 1u] = d->mime_atom[i];
            xcb_change_property(d->c, XCB_PROP_MODE_REPLACE, req->requestor, prop, XCB_ATOM_ATOM, 32,
                                (uint32_t)d->nmime + 1u, list);
            ok = true;
        }
        for (size_t i = 0u; !ok && i < d->nmime; i++) {
            if (req->target != d->mime_atom[i]) continue;
            size_t n = 0u;
            char *bytes = d->kind == SB_DRAG_PICTURE ? sb_drag_read_file(d->what, SB_DRAG_PICTURE_MAX, &n)
                                                      : sb_drag_payload(d->kind, d->what, d->len, d->mime[i], &n);
            // One property write; a picture past the server's request size is refused rather than sent in parts.
            uint64_t max = (uint64_t)xcb_get_maximum_request_length(d->c) * 4u;
            if (bytes && n + 64u < max) {
                xcb_change_property(d->c, XCB_PROP_MODE_REPLACE, req->requestor, prop, req->target, 8, (uint32_t)n, bytes);
                d->sent_bytes += (uint32_t)n;
                ok = true;
            }
            free(bytes);
            break;
        }
    }
    xcb_selection_notify_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.response_type = XCB_SELECTION_NOTIFY;
    ev.time = req->time;
    ev.requestor = req->requestor;
    ev.selection = req->selection;
    ev.target = req->target;
    ev.property = ok ? prop : XCB_ATOM_NONE;
    xcb_send_event(d->c, 0, req->requestor, XCB_EVENT_MASK_NO_EVENT, (const char *)&ev);
    xcb_flush(d->c);
}

// XdndStatus, XdndFinished and SelectionRequest; true when the event was the drag's.
static inline bool sb_xdnd_event(SbXdnd *d, const xcb_generic_event_t *e) {
    uint8_t t = e->response_type & 0x7f;
    if (t == XCB_SELECTION_REQUEST) {
        const xcb_selection_request_event_t *req = (const xcb_selection_request_event_t *)e;
        if (req->owner != d->src) return false;
        sb_xdnd_answer(d, req);
        return true;
    }
    if (t != XCB_CLIENT_MESSAGE) return false;
    const xcb_client_message_event_t *m = (const xcb_client_message_event_t *)e;
    if (m->window != d->src || m->format != 32) return false;
    if (m->type == d->atom[SBX_STATUS]) {
        if (m->data.data32[0] != d->target || d->target == XCB_WINDOW_NONE) return true;
        d->accepted = (m->data.data32[1] & 1u) != 0u;
        d->waiting = false;
        d->deadline_ms = 0u;
        if (d->phase == SB_XDND_RELEASED) sb_xdnd_drop_or_leave(d);
        else if (d->phase == SB_XDND_DRAGGING && d->moved) { sb_xdnd_position(d); xcb_flush(d->c); }
        return true;
    }
    if (m->type == d->atom[SBX_FINISHED]) {
        if (d->phase == SB_XDND_DROPPED) {
            bool took = d->target_ver < 5u || (m->data.data32[1] & 1u) != 0u;
            sb_xdnd_finish(d, took ? SB_XDND_OK : SB_XDND_REFUSED);
        }
        return true;
    }
    return false;
}

// Frees the copy and gives up XdndSelection when it is still ours: after the drag nothing answers for it.
static inline void sb_xdnd_end(SbXdnd *d) {
    if (d->c && d->what) {
        xcb_get_selection_owner_reply_t *o =
            xcb_get_selection_owner_reply(d->c, xcb_get_selection_owner(d->c, d->atom[SBX_SELECTION]), NULL);
        if (o && o->owner == d->src) xcb_set_selection_owner(d->c, XCB_WINDOW_NONE, d->atom[SBX_SELECTION], XCB_CURRENT_TIME);
        free(o);
        xcb_flush(d->c);
    }
    free(d->what);
    d->what = NULL;
}

#if defined(SB_SH_XDND_IMPL)
#include <poll.h>
#include <xkbcommon/xkbcommon.h>

// Starts and runs an XDND drag from the panel window while the button is held; returns 1 when a drag ran
// (whatever its end), 0 when it cannot start. The pointer and keyboard are grabbed for the drag and always
// given back. Other events that arrive meanwhile are dropped; the shell redraws on its next frame.
uint64_t sb_sh_xcb_drag_out(LinuxShell *s, uint64_t kind, const uint8_t *what, uint64_t len);
uint64_t sb_sh_xcb_drag_out(LinuxShell *s, uint64_t kind, const uint8_t *what, uint64_t len) {
    static bool busy = false;
    if (!s || s->headless || !s->visible || s->kind != GUI2_LINUX_SURFACE_XCB || !s->xcb_conn || !s->xcb_win || busy) return 0;
    SbXdnd d;
    if (!sb_xdnd_begin(&d, s->xcb_conn, s->xcb_root, s->xcb_win, kind, what, (size_t)len)) return 0;
    xcb_connection_t *c = s->xcb_conn;
    xcb_grab_pointer_reply_t *gp = xcb_grab_pointer_reply(c,
        xcb_grab_pointer(c, 0, s->xcb_win, XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_BUTTON_RELEASE,
                         XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_WINDOW_NONE, XCB_CURSOR_NONE, XCB_CURRENT_TIME), NULL);
    bool grabbed = gp && gp->status == XCB_GRAB_STATUS_SUCCESS;
    free(gp);
    if (!grabbed) { sb_xdnd_end(&d); return 0; }
    xcb_grab_keyboard_reply_t *gk = xcb_grab_keyboard_reply(c,
        xcb_grab_keyboard(c, 0, s->xcb_win, XCB_CURRENT_TIME, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC), NULL);
    free(gk);
    busy = true;
    xcb_query_pointer_reply_t *qp = xcb_query_pointer_reply(c, xcb_query_pointer(c, s->xcb_root), NULL);
    if (qp) sb_xdnd_motion(&d, qp->root_x, qp->root_y, XCB_CURRENT_TIME);
    free(qp);
    int fd = xcb_get_file_descriptor(c);
    while (d.phase != SB_XDND_DONE && !xcb_connection_has_error(c)) {
        xcb_generic_event_t *e = xcb_poll_for_event(c);
        if (!e) {
            struct pollfd p = {.fd = fd, .events = POLLIN};
            (void)poll(&p, 1, 50);
            sb_xdnd_tick(&d, sb_xdnd_now_ms());
            continue;
        }
        uint8_t t = e->response_type & 0x7f;
        if (t == XCB_MOTION_NOTIFY) {
            const xcb_motion_notify_event_t *m = (const xcb_motion_notify_event_t *)e;
            sb_xdnd_motion(&d, m->root_x, m->root_y, m->time);
        } else if (t == XCB_BUTTON_RELEASE) {
            const xcb_button_release_event_t *b = (const xcb_button_release_event_t *)e;
            if (b->detail == 1) sb_xdnd_release(&d, b->time);
        } else if (t == XCB_KEY_PRESS) {
            const xcb_key_press_event_t *k = (const xcb_key_press_event_t *)e;
            bool esc = s->xkb_st ? xkb_state_key_get_one_sym(s->xkb_st, k->detail) == XKB_KEY_Escape : k->detail == 9;
            if (esc) sb_xdnd_escape(&d);
        } else {
            (void)sb_xdnd_event(&d, e);
        }
        free(e);
        sb_xdnd_tick(&d, sb_xdnd_now_ms());
        if (d.phase != SB_XDND_DRAGGING && d.phase != SB_XDND_DONE) {
            // Released: the pointer is no longer the drag's; give it back while the target answers.
            xcb_ungrab_pointer(c, XCB_CURRENT_TIME);
            xcb_ungrab_keyboard(c, XCB_CURRENT_TIME);
            xcb_flush(c);
        }
    }
    xcb_ungrab_pointer(c, XCB_CURRENT_TIME);
    xcb_ungrab_keyboard(c, XCB_CURRENT_TIME);
    xcb_flush(c);
    // The release went to the drag; the panel still waits for its button up.
    s->move_serial = 0u;
    sb_sh_push_ev(s, (HostEvent){ .kind = GUI2_EV_UP, .a = -16, .b = -16, .t_ns = sb_sh_mono_ns() });
    busy = false;
    sb_xdnd_end(&d);
    return 1;
}
#endif
#endif
