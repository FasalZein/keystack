// Private diagnostic for the launcher panel, compiled out of ordinary builds. No UI ABI changes.
#pragma once
#if !TARGET_OS_IPHONE && (defined(KEYSTACK_FRAME_RECORDER) || __has_include("../../../.build/record-frames.enabled"))
#define KS_FRAMES(...) __VA_ARGS__
#import <AppKit/NSEvent.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "ui_abi.h"

// All times are microseconds on the same boot-relative (mach_absolute_time) clock.
// The source cache is bounded, stores no event data, and is used on the main thread only.
// Match by HostEvent.t_ns so a delayed event stays with the batch that actually consumed it.
typedef struct { uint64_t dispatched_ns, source_us; } KSFrameOrigin;
typedef struct {
    uint64_t sequence, epoch, input, poll, update, drawable_wait;
    const char *kind;
    unsigned rate, count;
    bool active, fallback;
} KSFrame;

enum { KS_ORIGINS = 256 };
@interface KSFrameRecorder : NSObject {
@public
    NSFileHandle *file;
    KSFrameOrigin origin[KS_ORIGINS];
    unsigned cursor;
    uint64_t sequence, epoch;
    KSFrame batch;
    KSFrame submission;
}
@end

// Both shell and renderer release their references at teardown. The presented handler holds
// only its immutable measurements and the output file, never a drawable, renderer or shell.
void ks_record_metal(UiMetal *metal, KSFrameRecorder *recorder);

static inline uint64_t ks_micros(double seconds) {
    return isfinite(seconds) && seconds > 0 ? (uint64_t)llround(seconds * 1e6) : 0;
}

static inline void ks_write_row(NSFileHandle *file, const char *bytes, size_t size) {
    @synchronized (file) {
        while (size) {
            ssize_t n = write(file.fileDescriptor, bytes, size);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { perror("frame recorder write"); return; }
            bytes += n;
            size -= (size_t)n;
        }
    }
}

static inline KSFrameRecorder *ks_record_open(void) {
    const char *path = getenv("KEYSTACK_FRAME_LOG");
    if (!path || !*path) return nil;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) { perror("frame recorder: create a new file"); return nil; }
    KSFrameRecorder *r = [KSFrameRecorder new];
    r->file = [[NSFileHandle alloc] initWithFileDescriptor:fd closeOnDealloc:YES];
    const char header[] = "seq,epoch,kind,input_us,poll_us,update_us,drawable_wait_us,present_us,screen_us,hz,active,sync,inputs,host_stamp\n";
    ks_write_row(r->file, header, sizeof(header) - 1);
    return r;
}

static inline void ks_record_origin(KSFrameRecorder *r, uint64_t dispatched, double source) {
    if (!r) return;
    uint64_t us = ks_micros(source);
    if (us && us <= dispatched / 1000 + 1)
        r->origin[r->cursor++ % KS_ORIGINS] = (KSFrameOrigin){ dispatched, us };
}

// Inputs within one poll can produce just one visible result. Retain the oldest input and
// count all of them. Expire unpainted input at the next poll instead of charging an idle gap.
static inline void ks_record_poll(KSFrameRecorder *r, const HostEvent *events, uint64_t n,
                                  bool visible, uint64_t now) {
    if (!r) return;
    KSFrame frame = { .kind = "other", .poll = now };
    for (uint64_t i = 0; i < n; ++i) {
        HostEvent ev = events[i];
        const char *kind = NULL;
        // The launcher's toggle is ID 1; other registered chords can run unrelated actions.
        if (ev.kind == UI_EV_HOTKEY && ev.a == 1 && !visible) kind = "summon";
        else if (ev.kind == 6u) kind = "scroll";
        else if (ev.kind == 7u)
            kind = ev.a >= NSUpArrowFunctionKey && ev.a <= NSRightArrowFunctionKey ? "arrow" : "key";
        else if (ev.kind == 8u || ev.kind == UI_EV_COMMIT) kind = "key";
        if (!kind || !ev.t_ns) continue;
        ++frame.count;
        uint64_t input = ev.t_ns / 1000;
        bool fallback = true;
        for (unsigned j = 0; j < KS_ORIGINS; ++j) {
            if (r->origin[j].dispatched_ns != ev.t_ns) continue;
            input = r->origin[j].source_us;
            fallback = false;
            break;
        }
        if (!frame.input || input < frame.input) {
            frame.kind = kind;
            frame.input = input;
            frame.fallback = fallback;
        }
    }
    r->batch = frame;
}

static inline void ks_record_hide(KSFrameRecorder *r) {
    if (r) { ++r->epoch; r->batch = (KSFrame){0}; }
}

// Sample the link period only while running. A stopped display link carries stale timestamps;
// for an isolated keystroke the panel screen's maximum rate is a nominal budget, not measured Hz.
static inline unsigned ks_record_rate(id link, NSInteger maximum) {
    if (@available(macOS 14.0, *)) {
        CADisplayLink *dl = link;
        if (dl && !dl.paused) {
            double period = dl.targetTimestamp - dl.timestamp;
            if (period >= 1.0 / 500 && period <= 1.0) return (unsigned)lround(1.0 / period);
        }
    }
    return maximum > 0 ? (unsigned)maximum : 0;
}

static inline void ks_record_update(KSFrameRecorder *r, bool active, unsigned hz, uint64_t now) {
    if (!r) return;
    KSFrame frame = r->batch;
    r->batch = (KSFrame){0};
    frame.sequence = ++r->sequence;
    frame.epoch = r->epoch;
    if (!frame.kind) frame.kind = "other";
    frame.update = now;
    frame.rate = hz;
    frame.active = active;
    r->submission = frame;
}

static inline void ks_record_present(KSFrameRecorder *r, id<MTLDrawable> drawable, bool sync, uint64_t present) {
    if (!r || !r->submission.sequence) return;
    NSFileHandle *file = r->file;
    KSFrame frame = r->submission;
    r->submission = (KSFrame){0};
    // Called immediately before present / presentDrawable. The callback's invocation time is NOT
    // presentation time; a zero presentedTime means the drawable was not displayed.
    [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
        uint64_t screen = ks_micros(shown.presentedTime);
        char row[320];
        int n = snprintf(row, sizeof(row), "%llu,%llu,%s,%llu,%llu,%llu,%llu,%llu,%llu,%u,%u,%u,%u,%u\n",
            frame.sequence, frame.epoch, frame.kind, frame.input, frame.poll, frame.update,
            frame.drawable_wait, present, screen, frame.rate, frame.active, sync, frame.count, frame.fallback);
        if (n > 0 && n < (int)sizeof(row)) ks_write_row(file, row, (size_t)n);
    }];
}
#else
#define KS_FRAMES(...)
#endif
