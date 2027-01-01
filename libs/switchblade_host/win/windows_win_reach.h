// Pure decision for bringing a window that refused its size back into reach (windows_win.c).
// The same rule as sb_win_reach_after_write on macOS (mac/window_frame_write.h), in the physical
// pixels of the visible (DWM) frame. No Win32 headers, so tests/windows_win_reach_test.c runs on
// any host.
//
// SetWindowPos with SWP_ASYNCWINDOWPOS returns before the target applies the frame, so the frame
// is read later, from a worker. A read equal to the frame from before the move is stale; a read
// acts only when the same frame reads twice in a row; the window is moved, never resized, and
// only into the work area of the screen it was sent to. Anything less sure leaves it where it is.
#pragma once

#include <stdint.h>

#include "windows_win_core.h"

#define WM_REACH_TRIES   8u
#define WM_REACH_TOL_PX  2
#define WM_REACH_WAIT_MS 40u

typedef enum {
    WM_REACH_WAIT = 0, // read again after WM_REACH_WAIT_MS
    WM_REACH_DONE = 1, // leave the window where it is
    WM_REACH_MOVE = 2, // move it to (to_x, to_y), keeping its size
} WmReachVerdict;

typedef struct {
    WmWorkRect dst;    // the visible frame that was asked
    WmWorkRect work;   // work area of the screen the frame was sent to
    WmWorkRect before; // visible frame read before the write
    int        has_before;
    WmWorkRect last;
    int        has_last;
    unsigned   reads;
} WmReach;

static inline int wm_reach_close(int32_t a, int32_t b) {
    return wm_abs_diff_i32(a, b) <= (uint64_t)WM_REACH_TOL_PX;
}

static inline int wm_reach_same_size(WmWorkRect a, WmWorkRect b) {
    return wm_reach_close(a.right - a.left, b.right - b.left) && wm_reach_close(a.bottom - a.top, b.bottom - b.top);
}

static inline int wm_reach_same(WmWorkRect a, WmWorkRect b) {
    return wm_reach_close(a.left, b.left) && wm_reach_close(a.top, b.top) && wm_reach_same_size(a, b);
}

static inline int wm_reach_rect_ok(WmWorkRect r) {
    return r.right > r.left && r.bottom > r.top;
}

static inline WmReach wm_reach_begin(WmWorkRect dst, WmWorkRect work, int has_before, WmWorkRect before) {
    WmReach r = { .dst = dst, .work = work, .before = before, .has_before = has_before ? 1 : 0 };
    return r;
}

// Where a window of the size of `now`, asked at the origin of `dst`, sits with all of it in
// `work`; anchored top-left when it is larger, so its title bar stays reachable.
static inline void wm_reach_origin(WmWorkRect dst, WmWorkRect now, WmWorkRect work, int32_t *x, int32_t *y) {
    *x = wm_clamp_fixed_axis(dst.left, now.right - now.left, work.left, work.right);
    *y = wm_clamp_fixed_axis(dst.top, now.bottom - now.top, work.top, work.bottom);
}

// Feed one read of the visible frame (`ok` = 0 when the read failed). Returns what to do next.
static inline WmReachVerdict wm_reach_feed(WmReach *r, int ok, WmWorkRect now, int32_t *to_x, int32_t *to_y) {
    if (!r || !to_x || !to_y || !wm_reach_rect_ok(r->work) || !wm_reach_rect_ok(r->dst)) return WM_REACH_DONE;
    if (r->reads >= WM_REACH_TRIES) return WM_REACH_DONE;
    r->reads++;
    WmReachVerdict out_of_reads = r->reads >= WM_REACH_TRIES ? WM_REACH_DONE : WM_REACH_WAIT;
    if (!ok || !wm_reach_rect_ok(now)) { r->has_last = 0; return out_of_reads; }
    if (wm_reach_same_size(now, r->dst)) return WM_REACH_DONE;
    if (r->has_before && wm_reach_same(now, r->before)) { r->has_last = 0; return out_of_reads; }
    if (r->has_last && wm_reach_same(now, r->last)) {
        int32_t x = 0, y = 0;
        wm_reach_origin(r->dst, now, r->work, &x, &y);
        if (wm_reach_close(x, now.left) && wm_reach_close(y, now.top)) return WM_REACH_DONE;
        *to_x = x;
        *to_y = y;
        r->reads = WM_REACH_TRIES;
        return WM_REACH_MOVE;
    }
    r->last = now;
    r->has_last = 1;
    return out_of_reads;
}
