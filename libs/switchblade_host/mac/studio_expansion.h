// Snippet auto-expansion settings for Switchblade Studio (libs/switchblade_host/mac/studio_expansion.h).
// New internal interface, not ABI. Pure matching and settings parsing; no event taps, no OS input access,
// so it can be tested with synthetic buffers. snippets_mac.m owns the event tap and delivery.
#pragma once
#import <Cocoa/Cocoa.h>
#include <stdbool.h>
#include <stdint.h>

// Strict validation for the shared settings editor. Loading defaults also trims whitespace.
BOOL SBStudioBundleIDIsValid(NSString *bundleID);

// Private NSUserDefaults keys (Studio bundle domain). An absent key gives stock behaviour.
extern NSString *const SBStudioExpansionKeyMode;        // NSString: immediate | delimiterKeep | delimiterDiscard
extern NSString *const SBStudioExpansionKeyWithinWords; // BOOL, default NO
extern NSString *const SBStudioExpansionKeyPlaySound;   // BOOL, default NO
extern NSString *const SBStudioExpansionKeyDelayMs;     // integer, default 10, clamped to 0...SBExpansionDelayMaxMs
extern NSString *const SBStudioExpansionKeyDeniedApps;  // NSArray<NSString *> bundle IDs, default empty

extern NSString *const SBStudioExpansionModeImmediate;
extern NSString *const SBStudioExpansionModeDelimiterKeep;
extern NSString *const SBStudioExpansionModeDelimiterDiscard;

// Stock delay between the matching keystroke and queueing the candidate.
#define SBExpansionDelayStockMs 10u
// Ceiling derived from the host's pending-candidate freshness window (SNIP_PENDING_TTL_NS, 2000 ms in
// snippets_mac.m): a candidate whose matching keystroke is older than that window is stale by the host's own
// rule and is dropped, so a delay at or above it could never deliver. 100 ms is kept for main-queue latency;
// snippets_mac.m static_asserts that this stays below the TTL.
#define SBExpansionDelayDispatchSlackMs 100u
#define SBExpansionDelayMaxMs (2000u - SBExpansionDelayDispatchSlackMs)
// Longest delimiter appended in delimiterKeep mode (one UTF-16 unit).
#define SBExpansionDelimiterMaxUTF16 1u

typedef enum : uint8_t {
    SBExpansionModeImmediate = 0,
    SBExpansionModeDelimiterKeep = 1,
    SBExpansionModeDelimiterDiscard = 2,
} SBExpansionMode;

typedef struct {
    SBExpansionMode mode;
    bool withinWords;
    bool playSound;
    uint32_t delayMs;
} SBExpansionOptions;

// Immutable snapshot; safe to share across threads.
@interface SBExpansionSettings : NSObject
@property (nonatomic, readonly) SBExpansionOptions options;
@property (nonatomic, readonly, copy) NSSet<NSString *> *deniedBundleIDs; // lowercased
@property (nonatomic, readonly) NSUInteger rejectedDeniedEntries;         // malformed entries skipped
+ (instancetype)stockSettings;
+ (instancetype)settingsFromDictionary:(NSDictionary<NSString *, id> *)values;
+ (instancetype)settingsFromDefaults:(NSUserDefaults *)defaults;
// YES when the user's deny list names bundleID (case-insensitive). Additive to the host's protected apps.
- (BOOL)deniesBundleID:(NSString *)bundleID;
@end

typedef struct {
    uint32_t kwLen;       // keyword length in UTF-16 units
    uint32_t deleteCount; // UTF-16 units to remove before inserting (keyword, plus delimiter in delimiter modes)
    unichar delimiter;    // 0 in immediate mode
    bool keepDelimiter;   // re-insert delimiter after the expansion
} SBExpansionMatch;

bool SBExpansionIsAsciiAlnum(unichar c);
// Space or ASCII punctuation/symbol. Return, Tab and control keys are not delimiters.
bool SBExpansionIsDelimiter(unichar c);
// Stock rule: a keyword starting with a Unicode letter or digit needs a word boundary before it.
bool SBExpansionEndsWord(const unichar *buf, uint32_t len);
bool SBExpansionKeywordNeedsBoundary(const unichar *kw, uint32_t kwLen, bool withinWords);
// Tests whether buf (most recent typed text, boundaryBefore = what preceded buf[0]) ends with this
// keyword under the given mode. Fills out on success.
bool SBExpansionMatchKeyword(const unichar *buf, uint32_t len, bool boundaryBefore,
                             const unichar *kw, uint32_t kwLen, SBExpansionOptions opts,
                             SBExpansionMatch *out);
// Text to insert and caret step-back for a match. Returns nil on invalid input.
NSString *SBExpansionDeliveredText(NSString *expanded, SBExpansionMatch match, uint64_t cursorBack,
                                   uint64_t *outCursorBack);
