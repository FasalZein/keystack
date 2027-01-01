// xcrun clang -std=c23 -fobjc-arc -O2 -Wall -Wextra -Werror \
//   -Ilibs/switchblade_host/mac -framework ApplicationServices -framework CoreGraphics \
//   tests/window_reach_mac_test.m -o /tmp/test-window-reach && /tmp/test-window-reach
//
// A window that refuses the asked size is moved, never resized, back into reach, and only from the
// answer of the move: stale reads, a late answer and a refused size. No real window is touched.
#include "window_frame_write.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
    CGRect reads[SB_WIN_REACH_TRIES];
    unsigned n_reads, next;
    int pos_calls, size_calls;
    CGPoint moved_to;
} Script;

static bool s_read(void *ctx, CGPoint *pt, CGSize *sz) {
    Script *s = (Script *)ctx;
    if (s->n_reads == 0u) return false;
    CGRect r = s->reads[s->next < s->n_reads ? s->next : s->n_reads - 1u];
    s->next++;
    *pt = r.origin;
    *sz = r.size;
    return true;
}
static bool s_pos(void *ctx, CGPoint pt) { Script *s = (Script *)ctx; s->pos_calls++; s->moved_to = pt; return true; }
static bool s_size(void *ctx, CGSize sz) { (void)sz; ((Script *)ctx)->size_calls++; return true; }

static Script run(const CGRect *reads, unsigned n, bool *moved) {
    Script s = { .n_reads = n };
    for (unsigned i = 0u; i < n; i++) s.reads[i] = reads[i];
    SbWinFrameIo io = { .ctx = &s, .read_frame = s_read, .set_pos = s_pos, .set_size = s_size };
    CGRect vis = CGRectMake(0, 25, 1440, 805);
    CGRect before = CGRectMake(300, 100, 1000, 600);
    CGRect left_half = CGRectMake(0, 25, 720, 805);
    CGRect last_third = CGRectMake(960, 25, 480, 805);
    bool refused_case = n > 0u && reads[n - 1u].size.width == 900;
    *moved = sb_win_reach_after_write(&io, true, before, refused_case ? last_third : left_half, vis);
    assert(s.size_calls == 0);
    return s;
}

int main(void) {
    bool moved = false;
    const CGRect old = CGRectMake(300, 100, 1000, 600);
    // Stale: every read still shows the frame from before the move. Nothing is written back.
    const CGRect stale[] = { old };
    Script s = run(stale, 1u, &moved);
    assert(!moved && s.pos_calls == 0);
    // Took the asked size: nothing to do.
    const CGRect took[] = { CGRectMake(0, 25, 720, 805) };
    s = run(took, 1u, &moved);
    assert(!moved && s.pos_calls == 0);
    // Late answer: stale twice, half-applied once (new place, old size), then it took the size.
    const CGRect late[] = { old, old, CGRectMake(0, 25, 1000, 600), CGRectMake(0, 25, 720, 805) };
    s = run(late, 4u, &moved);
    assert(!moved && s.pos_calls == 0);
    // Refused size: a 900 pt minimum width at the Last Third origin, read the same twice after a
    // stale read. It is moved left so all of it is on screen, keeping the size it took.
    const CGRect refused[] = { old, CGRectMake(960, 25, 900, 805), CGRectMake(960, 25, 900, 805) };
    s = run(refused, 3u, &moved);
    assert(moved && s.pos_calls == 1 && s.moved_to.x == 540 && s.moved_to.y == 25);
    // Larger than the work area: anchored top-left so the title bar can be reached.
    const CGRect huge[] = { CGRectMake(960, 25, 2000, 1200), CGRectMake(960, 25, 2000, 1200) };
    Script h = { .n_reads = 2u };
    h.reads[0] = huge[0];
    h.reads[1] = huge[1];
    SbWinFrameIo io = { .ctx = &h, .read_frame = s_read, .set_pos = s_pos, .set_size = s_size };
    assert(sb_win_reach_after_write(&io, true, old, CGRectMake(960, 25, 480, 805), CGRectMake(0, 25, 1440, 805)));
    assert(h.moved_to.x == 0 && h.moved_to.y == 25 && h.size_calls == 0);
    // No answer at all: nothing happens.
    s = run(NULL, 0u, &moved);
    assert(!moved && s.pos_calls == 0);
    printf("window_reach_mac_test: ok\n");
    return 0;
}
