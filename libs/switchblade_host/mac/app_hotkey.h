#pragma once

// Compare canonical paths, never the display name or bundle id of another installed copy.
static inline bool sb_front_target(NSString *target, NSString *front, pid_t front_pid, pid_t self_pid) {
    return front_pid > 0 && front_pid != self_pid && target.length && [target isEqualToString:front];
}
