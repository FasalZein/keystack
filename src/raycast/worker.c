// One foreground session. The untrusted VM only has the existing framed
// broker. The launcher independently checks every operation and the final view.
#include <JavaScriptCore/JavaScriptCore.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include "runtime.h"

extern uint32_t js_sandbox(void);
extern uint32_t js_receive(uint8_t *, uint64_t, uint32_t);
extern uint32_t js_send(uint32_t, const uint8_t *, uint64_t);

static uint8_t input[131072];
static unsigned calls;
static int finished;

static JSObjectRef bytes(JSContextRef ctx, size_t n) {
    JSValueRef error = NULL;
    JSObjectRef array = JSObjectMakeTypedArray(ctx, kJSTypedArrayTypeUint8Array, n, &error);
    if (error || !array) _exit(2);
    void *base = JSObjectGetTypedArrayBytesPtr(ctx, array, &error);
    if (error || !base) _exit(2);
    memcpy(base, input, n);
    return array;
}

// Expose only fresh bytes, not a system API or a file descriptor. Bound each
// allocation independently of JavaScript-side validation.
static JSValueRef entropy(JSContextRef ctx, JSObjectRef fn, JSObjectRef self,
                          size_t count, const JSValueRef args[], JSValueRef *error) {
    (void)fn; (void)self;
    if (count != 1 || !JSValueIsNumber(ctx, args[0])) _exit(3);
    double n = JSValueToNumber(ctx, args[0], error);
    if (!(n >= 1 && n <= 65536) || (unsigned)n != n) _exit(3);
    JSObjectRef array = JSObjectMakeTypedArray(ctx, kJSTypedArrayTypeUint8Array, (size_t)n, error);
    if (!array || *error) _exit(2);
    void *base = JSObjectGetTypedArrayBytesPtr(ctx, array, error);
    if (!base || *error) _exit(2);
    arc4random_buf(base, (size_t)n);
    return array;
}

static JSValueRef exchange(JSContextRef ctx, JSObjectRef fn, JSObjectRef self,
                           size_t count, const JSValueRef args[], JSValueRef *error) {
    (void)fn; (void)self;
    if (finished || count != 2 || !JSValueIsNumber(ctx, args[0])) _exit(3);
    double op = JSValueToNumber(ctx, args[0], error);
    if (!(op >= 0 && op <= 255) || (unsigned)op != op || (op && op != 254 && ++calls > 32)) _exit(3);
    if (JSValueGetTypedArrayType(ctx, args[1], error) != kJSTypedArrayTypeUint8Array) _exit(3);
    JSObjectRef body = JSValueToObject(ctx, args[1], error);
    if (*error || !body) _exit(3);
    size_t n = JSObjectGetTypedArrayByteLength(ctx, body, error);
    size_t offset = JSObjectGetTypedArrayByteOffset(ctx, body, error);
    if (*error || !n || n > 65536) _exit(3);
    const uint8_t *base = JSObjectGetTypedArrayBytesPtr(ctx, body, error);
    if (*error || !base || !js_send((uint32_t)op, base + offset, n)) _exit(3);
    if (!op || op == 254) {
        finished = 1;
        return JSValueMakeUndefined(ctx);
    }
    uint32_t length = js_receive(input, 65536, 0);
    if (!length) _exit(4);
    return bytes(ctx, length);
}

int main(void) {
    alarm(9); // The parent also aborts on cancellation, timeout or protocol failure.
    // macOS initializes JavaScriptCore's system resources outside a deny-default
    // profile. Enter confinement before reading even a byte of the request.
    JSGlobalContextRef ctx = JSGlobalContextCreate(NULL);
    if (!ctx) return 1;
    // ICU opens its system data lazily. Touch only the built-in grapheme
    // iterator here so commands using Intl.Segmenter need no file exception.
    JSStringRef warm = JSStringCreateWithUTF8CString("new Intl.Segmenter('en').segment('a')");
    JSEvaluateScript(ctx, warm, NULL, NULL, 1, NULL);
    JSStringRelease(warm);
    if (!js_sandbox()) return 1;
    uint32_t n = js_receive(input, sizeof input, 1);
    if (!n) return 2;
    JSValueRef error = NULL;
    JSStringRef source = JSStringCreateWithUTF8CString((const char *)runtime_js);
    JSValueRef start = JSEvaluateScript(ctx, source, NULL, NULL, 1, &error);
    JSStringRelease(source);
    if (error || !start || !JSValueIsObject(ctx, start)) return 5;
    JSObjectRef entry = JSValueToObject(ctx, start, &error);
    if (error || !entry || !JSObjectIsFunction(ctx, entry)) return 5;
    JSValueProtect(ctx, entry);
    JSObjectRef bridge = JSObjectMakeFunctionWithCallback(ctx, NULL, exchange);
    JSValueProtect(ctx, bridge);
    JSObjectRef random_bytes = JSObjectMakeFunctionWithCallback(ctx, NULL, entropy);
    JSValueProtect(ctx, random_bytes);
    // The launcher owns monotonic lifetime and idle deadlines. Each dispatch
    // also has its own CPU and wall timer, including the first render.
    struct itimerval cpu = {{0, 0}, {2, 0}};
    for (unsigned turn = 0; turn < 10000; turn++) {
        calls = finished = 0;
        alarm(9);
        if (setitimer(ITIMER_PROF, &cpu, NULL)) return 7;
        JSValueRef args[] = {bytes(ctx, n), bridge, random_bytes};
        JSValueRef finish = JSObjectCallAsFunction(ctx, entry, NULL, 3, args, &error);
        if (error || !finish) _exit(6);
        if (finished) _exit(0);
        if (!JSValueIsObject(ctx, finish)) _exit(6);
        JSObjectRef commit = JSValueToObject(ctx, finish, &error);
        if (error || !commit || !JSObjectIsFunction(ctx, commit)) _exit(6);
        JSValueRef again = JSObjectCallAsFunction(ctx, commit, NULL, 0, NULL, &error);
        if (error || !finished || !again) _exit(6);
        if (!JSValueToBoolean(ctx, again)) _exit(0);
        alarm(121);
        n = js_receive(input, sizeof input, 0);
        if (!n) _exit(feof(stdin) ? 0 : 2);
    }
    _exit(8);
}
