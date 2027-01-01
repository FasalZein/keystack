#pragma once

// Keystack additions to HostEvent.kind (src/ui/ui_helpers.blood). Do not tag
// EV_DOWN/UP: older readers must never activate a row on a secondary click.
#define KS_RIGHT_DOWN  0x100u
#define KS_RIGHT_UP    0x101u
#define KS_MIDDLE_DOWN 0x102u
#define KS_MIDDLE_UP   0x103u
#define KS_CONTRAST    0x104u  // a = 1 for increased contrast, 0 otherwise
