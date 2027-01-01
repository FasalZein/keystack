// No NSApplication, windows, real events or drawables. See scripts/test-frame-recorder.sh.
#define KEYSTACK_FRAME_RECORDER 1
#import "../libs/ui/mac/frame_recorder.h"
#include <assert.h>
#include <string.h>
#include <sys/stat.h>

@implementation KSFrameRecorder @end

// A deterministic stand-in for the two MTLDrawable operations used by the recorder.
@interface FakeDrawable : NSObject
@property(nonatomic) CFTimeInterval presentedTime;
@property(nonatomic, copy) MTLDrawablePresentedHandler callback;
@end
@implementation FakeDrawable
- (void)addPresentedHandler:(MTLDrawablePresentedHandler)handler { self.callback = handler; }
@end

static void queue_frame(KSFrameRecorder *r, NSMutableArray *drawables, uint64_t start,
                        uint64_t screen, bool active, unsigned hz) {
    ks_record_update(r, active, hz, start + 200);
    r->submission.drawable_wait = 25;
    FakeDrawable *d = [FakeDrawable new];
    d.presentedTime = (double)screen / 1e6;
    ks_record_present(r, (id<MTLDrawable>)d, active, start + 500);
    assert(d.callback);
    [drawables addObject:d];
}

int main(void) {
    @autoreleasepool {
        KSFrameRecorder *r = ks_record_open();
        assert(r && r->file);
        struct stat meta;
        assert(fstat(r->file.fileDescriptor, &meta) == 0 && (meta.st_mode & 0777) == 0600);
        assert(fcntl(r->file.fileDescriptor, F_GETFD) & FD_CLOEXEC);
        assert(ks_record_rate(nil, 60) == 60);
        HostEvent unused = { .kind = UI_EV_HOTKEY, .a = 5, .t_ns = 50000 };
        ks_record_poll(r, &unused, 1, false, 60);
        assert(!r->batch.input);
        unused.kind = UI_EV_COMMIT;
        ks_record_poll(r, &unused, 1, true, 60);
        assert(r->batch.input == 50 && r->batch.fallback);
        ks_record_poll(r, NULL, 0, true, 1000);
        assert(!r->batch.input);
        NSMutableArray *drawables = [NSMutableArray array];
        // Wide intentional pauses, known uniform 1..100 ms latency. Neither event payload
        // sentinel is a metric. The input clock, not the later dispatch clock, must win.
        for (uint64_t i = 1; i <= 100; ++i) {
            uint64_t start = i * 200000;
            HostEvent key = { .kind = 8, .a = 88776655, .b = 99887766, .t_ns = (start + 20) * 1000 };
            ks_record_origin(r, key.t_ns, (double)start / 1e6);
            ks_record_poll(r, &key, 1, true, start + 100);
            queue_frame(r, drawables, start, start + 1000 * i, false, 100);
        }
        ks_record_hide(r);
        HostEvent hotkey = { .kind = UI_EV_HOTKEY, .a = 1, .t_ns = 40990000000 };
        ks_record_poll(r, &hotkey, 1, false, 40990100);
        queue_frame(r, drawables, 40990000, 41000000, true, 120);
        // Three periods since the animated frame: two missing slots. A zero-time drawable
        // and an absent submission are different from a successfully displayed frame.
        HostEvent arrow = { .kind = 7, .a = NSDownArrowFunctionKey, .t_ns = 41019999000 };
        ks_record_poll(r, &arrow, 1, true, 41020099);
        queue_frame(r, drawables, 41019999, 41024999, false, 120);
        HostEvent wheel[] = { { .kind = 6, .t_ns = 41042000000 }, { .kind = 6, .t_ns = 41042010000 } };
        ks_record_poll(r, wheel, 1, true, 41042100);
        queue_frame(r, drawables, 41042000, 0, false, 120);
        ks_record_poll(r, wheel, 2, true, 41042100);
        queue_frame(r, drawables, 41042000, 41050000, false, 120);
        ks_record_update(r, false, 120, 41056000); // nextDrawable failed; no callback
        queue_frame(r, drawables, 41057000, 41066000, false, 120);
        r = nil;
        for (FakeDrawable *d in drawables.reverseObjectEnumerator) d.callback((id<MTLDrawable>)d);
    }
    return 0;
}
