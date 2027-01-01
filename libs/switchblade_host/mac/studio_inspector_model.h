// Switchblade Studio inspector: row model, formatting, filtering and the private port-name sidecar.
// Pure Foundation code; the UI and the menu share it. Internal, not ABI.
#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

// Implemented by studio_process.m (ports role). Blocking: call on a background worker only.
// nil when the process list could not be read: a failure, never an empty list.
NSArray<NSDictionary *> *_Nullable SBStudioProcesses(BOOL demo);
typedef NS_ENUM(NSInteger, SBInspectorFilter) {
    SBInspectorFilterAll = 0,
    SBInspectorFilterNamed = 1,
    SBInspectorFilterConnected = 2,
};

typedef NS_ENUM(NSInteger, SBInspectorActivity) {
    SBInspectorActivityUnknown = 0,     // connection info missing or observation incomplete
    SBInspectorActivityNoCurrent = 1,   // complete observation, zero established connections now
    SBInspectorActivityConnected = 2,
};

// One listening port of one process (a process with no ports gets one row with port 0 in activity mode).
@interface SBInspectorRow : NSObject
@property(nonatomic, copy) NSDictionary *snapshot;   // the process dictionary as observed
@property(nonatomic) NSInteger port;                 // 0 = no listening port
@property(nonatomic, copy, nullable) NSString *label;  // owner-given name from the sidecar
@property(nonatomic, readonly) NSString *processName;
@property(nonatomic, readonly) NSString *title;      // label, else process name, else "PID n"
@property(nonatomic, readonly) NSInteger pid;
@property(nonatomic, readonly) SBInspectorActivity activity;
@property(nonatomic, readonly) NSString *activityText;
@property(nonatomic, readonly) BOOL canStop;
@end

// Port name sidecar: <configDir>/studio/port-names.json, 0600, {"version":1,"names":{"3000":"Web app"}}.
// Each instance (Ports page, Activity page, menu) keeps a copy; every write starts from the file.
FOUNDATION_EXPORT NSErrorDomain const SBInspectorNamesErrorDomain;
typedef NS_ERROR_ENUM(SBInspectorNamesErrorDomain, SBInspectorNamesError) {
    SBInspectorNamesErrorUnreadable = 1,   // the file exists but cannot be read or parsed; it is left as is
};
@interface SBInspectorNames : NSObject
- (instancetype)initWithConfigDir:(nullable NSURL *)configDir demo:(BOOL)demo;
@property(nonatomic, readonly, nullable) NSURL *fileURL;   // nil in demo: names stay in memory
- (nullable NSString *)nameForPort:(NSInteger)port;
// Trims; empty clears. Re-reads the file and changes only this port's name, then replaces the
// file atomically (0600). Returns NO and leaves the file untouched when the write fails or the
// file exists but cannot be read or parsed (SBInspectorNamesErrorUnreadable, user-facing text).
- (BOOL)setName:(nullable NSString *)name forPort:(NSInteger)port error:(NSError **)error;
- (void)reload;
@end

NSString *SBInspectorClean(NSString *s, NSUInteger maxLen);
NSArray<SBInspectorRow *> *SBInspectorRows(NSArray<NSDictionary *> *procs, SBInspectorNames *names, BOOL activity);
NSArray<SBInspectorRow *> *SBInspectorFiltered(NSArray<SBInspectorRow *> *rows, NSString *query, SBInspectorFilter filter);
// Listening ports as text. "No listening port" only for a complete observation with an empty
// port list; missing or incomplete data reads as unknown. short = values only ("3000, 3001").
NSString *SBInspectorPortsText(NSDictionary *snapshot, BOOL shortForm);
NSString *SBInspectorDuration(NSNumber *seconds);
NSString *SBInspectorBytes(NSNumber *bytes);
NSString *SBInspectorPercent(NSNumber *pct);
// Plain explanation shown before the stop confirmation.
NSString *SBInspectorStopExplanation(SBInspectorRow *row);

NS_ASSUME_NONNULL_END
