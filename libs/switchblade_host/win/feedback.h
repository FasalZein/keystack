// The tray thread decides at delivery, including meetings queued before a switch.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <windows.h>

static volatile LONG feedback_muted;
static volatile LONG feedback_timer;

// Bit 0 is all sounds, bits 8 to 15 the sound of a finished timer. Nothing here sounds when a snippet expands.
uint64_t ks_set_feedback(uint64_t word) {
    InterlockedExchange(&feedback_timer, (LONG)((word >> 8) & 0xff));
    InterlockedExchange(&feedback_muted, (word & 1) ? 0 : 1);
    return 1;
}

// Play the chosen sound of a finished timer; false when the balloon is to carry the usual one.
bool ks_feedback_play_timer(void) {
    LONG choice = InterlockedCompareExchange(&feedback_timer, 0, 0);
    if (choice == 0) return false;
    if (choice == 4 || InterlockedCompareExchange(&feedback_muted, 0, 0) != 0) return true;
    (void)MessageBeep(choice == 1 ? MB_OK : choice == 2 ? MB_ICONASTERISK : MB_ICONEXCLAMATION);
    return true;
}

static bool ks_feedback_enabled(void) {
    return InterlockedCompareExchange(&feedback_muted, 0, 0) == 0;
}
