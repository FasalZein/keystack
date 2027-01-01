// Switchblade Studio process observation internals: injectable OS operations for tests.
#pragma once
#import <Cocoa/Cocoa.h>
#include <libproc.h>
#include <os/lock.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/types.h>
#include "studio_process.h"

NS_ASSUME_NONNULL_BEGIN

#define SB_STUDIO_MAX_PORTS 128
#define SB_STUDIO_CPU_CAP 4096

// Every OS access goes through these, so tests run on synthetic processes and a mock stop.
typedef struct SBStudioProcOps {
    void *_Nullable ctx;
    uid_t self_uid;
    pid_t self_pid;
    // Fills up to cap pids; returns the count or -1. buf NULL: returns a size estimate.
    int (*list_pids)(void *_Nullable ctx, pid_t *_Nullable buf, int cap);
    bool (*task_info)(void *_Nullable ctx, pid_t pid, struct proc_taskallinfo *out);
    bool (*short_info)(void *_Nullable ctx, pid_t pid, struct proc_bsdshortinfo *out);
    bool (*exe_path)(void *_Nullable ctx, pid_t pid, char *buf, size_t cap);
    bool (*cwd_path)(void *_Nullable ctx, pid_t pid, char *buf, size_t cap);
    // Fills up to cap descriptors; returns the count or -1. count == cap may mean truncated.
    int (*list_fds)(void *_Nullable ctx, pid_t pid, struct proc_fdinfo *buf, int cap);
    // 1: filled; 0: descriptor closed meanwhile; -1: failure.
    int (*socket_info)(void *_Nullable ctx, pid_t pid, int fd, struct socket_fdinfo *out);
    bool (*user_name)(void *_Nullable ctx, uid_t uid, char *buf, size_t cap);
    bool (*home_dir)(void *_Nullable ctx, char *buf, size_t cap);
    bool (*file_exists)(void *_Nullable ctx, const char *path);
    int64_t (*wall_us)(void *_Nullable ctx);
    uint64_t (*mono_ns)(void *_Nullable ctx);
    uint64_t (*cpu_ticks_to_ns)(void *_Nullable ctx, uint64_t ticks);
    // Returns 0 or an errno value. The only signal path; called with SIGTERM only.
    int (*send_signal)(void *_Nullable ctx, pid_t pid, int sig);
} SBStudioProcOps;

typedef struct SBStudioObservation {
    pid_t pid;
    uid_t uid;
    bool full;          // task info read (else only short BSD info)
    bool zombie;
    bool system_flag;
    int64_t start_us;   // valid when full
    uint64_t rss;       // valid when full
    uint64_t cpu_ns;    // valid when full
    char name[2 * MAXCOMLEN + 1];
    bool have_path;
    char path[PROC_PIDPATHINFO_MAXSIZE];
    bool complete;      // ports and connections trustworthy
    int port_count;
    uint16_t ports[SB_STUDIO_MAX_PORTS]; // sorted, unique
    int connections;
} SBStudioObservation;

typedef struct SBStudioCpuSample {
    pid_t pid;
    int64_t start_us;
    uint64_t cpu_ns;
    uint64_t mono_ns;
} SBStudioCpuSample;

typedef struct SBStudioCpuHistory {
    os_unfair_lock lock;
    int count;
    SBStudioCpuSample samples[SB_STUDIO_CPU_CAP];
} SBStudioCpuHistory;

SBStudioProcOps SBStudioLiveOps(void);

// false when the process does not exist or reveals nothing.
bool SBStudioObserve(const SBStudioProcOps *ops, pid_t pid, SBStudioObservation *out);

// nil when the observation may be stopped; otherwise the user-facing reason.
NSString *_Nullable SBStudioStopRefusal(const SBStudioProcOps *ops, const SBStudioObservation *obs);

NSArray<NSDictionary<NSString *, id> *> *_Nullable SBStudioProcessesWith(const SBStudioProcOps *ops, SBStudioCpuHistory *history);
BOOL SBStudioStopWith(const SBStudioProcOps *ops, NSDictionary<NSString *, id> *snapshot, NSError *_Nullable *_Nullable error);

NSArray<NSDictionary<NSString *, id> *> *SBStudioDemoProcesses(void);
BOOL SBStudioStopDemo(NSDictionary<NSString *, id> *snapshot, NSError *_Nullable *_Nullable error);

NS_ASSUME_NONNULL_END
