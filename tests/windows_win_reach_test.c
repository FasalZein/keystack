// clang -std=c23 -Wall -Wextra -Werror tests/windows_win_reach_test.c -o .build/windows_win_reach_test.exe
// A window that refuses the asked size is moved, never resized, back into reach on Windows, only
// from the answer of the asynchronous move: stale reads, a late answer, a refused size, a window
// larger than the screen and no answer. Physical pixels (150% scale). No Win32, no real window.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "../libs/switchblade_host/win/windows_win_reach.h"

static WmWorkRect R(int32_t x, int32_t y, int32_t w, int32_t h) {
    WmWorkRect r = { x, y, x + w, y + h };
    return r;
}

typedef struct {
    int moves;
    int32_t x, y;
    unsigned reads;
} Run;

// Drives the decision the way the worker in windows_win.c does: read, wait, read again.
static Run drive(WmWorkRect dst, WmWorkRect work, int has_before, WmWorkRect before, const WmWorkRect *reads,
                 const int *ok, unsigned n) {
    WmReach r = wm_reach_begin(dst, work, has_before, before);
    Run out = { 0 };
    for (unsigned i = 0u; i < 64u; i++) {
        WmWorkRect now = n ? reads[i < n ? i : n - 1u] : R(0, 0, 0, 0);
        int got = n && (!ok || ok[i < n ? i : n - 1u]);
        int32_t x = -1, y = -1;
        out.reads++;
        WmReachVerdict v = wm_reach_feed(&r, got, now, &x, &y);
        if (v == WM_REACH_MOVE) { out.moves++; out.x = x; out.y = y; }
        if (v != WM_REACH_WAIT) break;
    }
    assert(out.reads <= WM_REACH_TRIES);
    return out;
}

int main(void) {
    const WmWorkRect work = R(0, 0, 2160, 1392);       // 1440x928 pt work area at 150%
    const WmWorkRect before = R(450, 150, 1500, 900);
    const WmWorkRect left_half = R(0, 0, 1080, 1392);
    const WmWorkRect last_third = R(1440, 0, 720, 1392);

    // Stale: every read still shows the frame from before the move. Nothing is written.
    Run s = drive(left_half, work, 1, before, &before, NULL, 1u);
    assert(s.moves == 0 && s.reads == WM_REACH_TRIES);
    // Took the asked size: done at the first read.
    WmWorkRect took = left_half;
    s = drive(left_half, work, 1, before, &took, NULL, 1u);
    assert(s.moves == 0 && s.reads == 1u);
    // Late answer: stale twice, half applied once (new place, old size), then it took the size.
    const WmWorkRect late[] = { before, before, R(0, 0, 1500, 900), left_half };
    s = drive(left_half, work, 1, before, late, NULL, 4u);
    assert(s.moves == 0);
    // Refused size: a 1350 px minimum width at the Last Third origin, read the same twice after a
    // stale read. Moved left so all of it is in the work area, at the size it kept.
    const WmWorkRect refused[] = { before, R(1440, 0, 1350, 1392), R(1440, 0, 1350, 1392) };
    s = drive(last_third, work, 1, before, refused, NULL, 3u);
    assert(s.moves == 1 && s.x == 810 && s.y == 0);
    // One read only of the refused frame is not enough: a frame must read the same twice.
    const WmWorkRect once[] = { R(1440, 0, 1350, 1392), R(1400, 0, 1350, 1392), before };
    s = drive(last_third, work, 1, before, once, NULL, 3u);
    assert(s.moves == 0);
    // Larger than the work area: anchored top-left so the title bar can be reached.
    const WmWorkRect huge = R(1440, 0, 3000, 1800);
    s = drive(last_third, work, 1, before, &huge, NULL, 1u);
    assert(s.moves == 1 && s.x == 0 && s.y == 0);
    // A second screen right of the first (negative and offset origins work the same).
    const WmWorkRect work2 = R(2160, -200, 1920, 1040);
    const WmWorkRect dst2 = R(3120, -200, 960, 1040);
    const WmWorkRect wide2 = R(3120, -200, 1200, 1040);
    s = drive(dst2, work2, 1, before, &wide2, NULL, 1u);
    assert(s.moves == 1 && s.x == 2880 && s.y == -200);
    // Refused, but all of it already in reach: left where it is.
    const WmWorkRect fits = R(1440, 0, 600, 1000);
    s = drive(last_third, work, 1, before, &fits, NULL, 1u);
    assert(s.moves == 0 && s.reads == 2u);
    // No answer at all, or a failed read between two equal reads: nothing happens.
    s = drive(last_third, work, 1, before, NULL, NULL, 0u);
    assert(s.moves == 0);
    const WmWorkRect wide = R(1440, 0, 1350, 1392);
    const WmWorkRect gap[] = { wide, wide, wide, wide };
    const int gap_ok[] = { 1, 0, 1, 0 };
    s = drive(last_third, work, 1, before, gap, gap_ok, 4u);
    assert(s.moves == 0);
    // No work area or no asked frame: done at once, never a move.
    s = drive(last_third, R(0, 0, 0, 0), 1, before, &huge, NULL, 1u);
    assert(s.moves == 0 && s.reads == 1u);

    // Invariants over many frames: a move keeps the size, lands inside the work area when the
    // window fits (top-left edge in it when not), and never happens from stale reads alone.
    uint64_t seed = 0x9e3779b97f4a7c15u;
    for (int i = 0; i < 20000; i++) {
        seed = seed * 6364136223846793005u + 1442695040888963407u;
        int32_t w = (int32_t)(seed >> 33) % 3200 + 1;
        int32_t h = (int32_t)(seed >> 45) % 2000 + 1;
        int32_t x = (int32_t)(seed >> 20) % 2600 - 200;
        WmWorkRect now = R(x, 0, w, h);
        Run m = drive(last_third, work, 1, now, &now, NULL, 1u);
        assert(m.moves == 0); // equal to the frame before: always stale
        m = drive(last_third, work, 1, before, &now, NULL, 1u);
        if (wm_reach_same_size(now, last_third)) { assert(m.moves == 0); continue; }
        if (m.moves == 0) continue;
        if (w <= work.right - work.left) assert(m.x >= work.left && m.x + w <= work.right);
        else assert(m.x == work.left);
        if (h <= work.bottom - work.top) assert(m.y >= work.top && m.y + h <= work.bottom);
        else assert(m.y == work.top);
    }
    printf("windows_win_reach_test: ok\n");
    return 0;
}
