// Default input mute (read and set by name, never a toggle). Included by os_linux_scripts_tools.c.
#pragma once
#include "os_linux_internal.h"

// Default input mute through wpctl (PipeWire), else pactl (PulseAudio or pipewire-pulse).
// Answers: 2 muted, 1 live, 0 unknown, 3 no tool to set it, 4 a tool still running at its deadline.
#define OS_LIN_MIC_WAIT_MS 400

// "Volume: 0.40 [MUTED]" (wpctl get-volume) or "Mute: yes|no" (pactl get-source-mute); 0 for anything else.
static uint64_t os_lin_mic_parse(const char *out, bool wpctl) {
    if (wpctl) {
        if (strncmp(out, "Volume:", 7) != 0) return 0;
        return strstr(out, "[MUTED]") ? 2u : 1u;
    }
    const char *p = strstr(out, "Mute:");
    if (!p) return 0;
    p += 5;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "yes", 3) == 0) return 2u;
    if (strncmp(p, "no", 2) == 0) return 1u;
    return 0;
}

// Run one tool; false on failure. *late is set when it was killed at the deadline.
static bool os_lin_mic_run(char *const argv[], char *out, size_t cap, bool *late) {
    bool timed_out = false;
    Gui2LinuxChildOpts opts = { .timeout_ms = OS_LIN_MIC_WAIT_MS, .out_timed_out = &timed_out,
                                .merge_stderr = false, .drain_to_eof = false, .force_c_locale = true };
    int code = 127;
    if (out && cap) out[0] = 0;
    (void)gui2_linux_run_child(argv, &opts, out, cap, &code);
    if (timed_out) *late = true;
    return code == 0 && !timed_out;
}

// want < 0 reads; 0 or 1 sets exactly that state (never "toggle") and reads it back on the same source.
static uint64_t os_lin_mic(int want) {
    bool late = false;
    char out[256];
    char sink[64];
    const char *val = want > 0 ? "1" : "0";
    if (os_lin_has_cmd("wpctl")) {
        char *get[] = { (char *)"wpctl", (char *)"get-volume", (char *)"@DEFAULT_AUDIO_SOURCE@", NULL };
        char *set[] = { (char *)"wpctl", (char *)"set-mute", (char *)"@DEFAULT_AUDIO_SOURCE@", (char *)val, NULL };
        if (want >= 0 && !os_lin_mic_run(set, sink, sizeof(sink), &late)) return late ? 4u : 0u;
        if (!os_lin_mic_run(get, out, sizeof(out), &late)) return late ? 4u : 0u;
        return os_lin_mic_parse(out, true);
    }
    if (!os_lin_has_cmd("pactl")) return 3u;
    // Name the source once, so a microphone plugged in meanwhile is not the one changed; a monitor
    // of an output is no microphone.
    char name[200] = "@DEFAULT_SOURCE@";
    char *def[] = { (char *)"pactl", (char *)"get-default-source", NULL };
    if (os_lin_mic_run(def, out, sizeof(out), &late)) {
        size_t n = strcspn(out, "\r\n");
        out[n] = 0;
        if (n >= 8 && strcmp(out + n - 8, ".monitor") == 0) return 0;
        if (n > 0 && n < sizeof(name)) memcpy(name, out, n + 1);
    }
    char *get[] = { (char *)"pactl", (char *)"get-source-mute", name, NULL };
    char *set[] = { (char *)"pactl", (char *)"set-source-mute", name, (char *)val, NULL };
    if (want >= 0 && !os_lin_mic_run(set, sink, sizeof(sink), &late)) return late ? 4u : 0u;
    if (!os_lin_mic_run(get, out, sizeof(out), &late)) return late ? 4u : 0u;
    return os_lin_mic_parse(out, false);
}
