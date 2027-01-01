// Switchblade Studio: local process and TCP listener observation plus a confirmed graceful stop.
// New internal interface (not ABI). Native macOS only (libproc); no network probing, no shell.
//
// SBStudioProcesses returns one dictionary per process. Keys, all optional unless noted; unknown
// values are omitted, never reported as zero:
//   NSNumber  @"pid" (always), @"uid", @"startUS" (epoch microseconds), @"uptime" (seconds),
//             @"rss" (bytes), @"cpu" (percent, from the second call on), @"connections"
//             (established TCP sockets, only when complete), @"canStop" (BOOL, always),
//             @"complete" (BOOL, always: ports and connections are trustworthy)
//   NSString  @"name", @"owner", @"project", @"path" (executable), @"reason" (why it can or
//             cannot be stopped, user-facing)
//   NSArray<NSNumber *> @"ports" (sorted listening TCP ports; present only when complete, so an
//             empty array means "no listener" and a missing key means "unknown")
// No argv, environment or secrets are read.
#pragma once
#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT NSErrorDomain const SBStudioProcessErrorDomain;

typedef NS_ERROR_ENUM(SBStudioProcessErrorDomain, SBStudioProcessError) {
    SBStudioProcessErrorInvalidSnapshot = 1,  // not a dictionary from SBStudioProcesses
    SBStudioProcessErrorNotStoppable = 2,     // protected, system, foreign or unconfirmable
    SBStudioProcessErrorGone = 3,             // the process has already exited
    SBStudioProcessErrorIdentityChanged = 4,  // PID now names a different process
    SBStudioProcessErrorListenersChanged = 5, // its listening ports changed since the snapshot
    SBStudioProcessErrorIncomplete = 6,       // could not observe it fully right now
    SBStudioProcessErrorSignalFailed = 7,     // the system refused the quit request
    SBStudioProcessErrorConnectionsChanged = 8, // its established connection count changed since review
};

// Blocking; call on a background worker. demo=YES returns synthetic data only. Returns nil when
// the process list cannot be read: a failure, never an empty list.
NSArray<NSDictionary<NSString *, id> *> *_Nullable SBStudioProcesses(BOOL demo);

// Call only after a separate user confirmation. Re-observes the process and sends one graceful
// SIGTERM when its identity (pid, uid, start time, executable), listening ports and established
// connection count still match the snapshot and it is still stoppable. Never escalates to a forced kill. demo=YES sends
// nothing. Returns YES when the quit request was delivered (the process may take time to exit).
BOOL SBStudioStop(NSDictionary<NSString *, id> *snapshot, BOOL demo, NSError *_Nullable *_Nullable error);

NS_ASSUME_NONNULL_END
