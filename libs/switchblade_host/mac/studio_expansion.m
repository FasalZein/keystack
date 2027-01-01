// Snippet auto-expansion settings and matching (see studio_expansion.h).
#if !__has_feature(objc_arc)
#error "libs/switchblade_host/mac requires -fobjc-arc"
#endif
#import "studio_expansion.h"
#include <string.h>

NSString *const SBStudioExpansionKeyMode = @"SBStudioExpansionMode";
NSString *const SBStudioExpansionKeyWithinWords = @"SBStudioExpansionWithinWords";
NSString *const SBStudioExpansionKeyPlaySound = @"SBStudioExpansionPlaySound";
NSString *const SBStudioExpansionKeyDelayMs = @"SBStudioExpansionDelayMs";
NSString *const SBStudioExpansionKeyDeniedApps = @"SBStudioExpansionDeniedApps";

NSString *const SBStudioExpansionModeImmediate = @"immediate";
NSString *const SBStudioExpansionModeDelimiterKeep = @"delimiterKeep";
NSString *const SBStudioExpansionModeDelimiterDiscard = @"delimiterDiscard";

// Bundle identifiers are limited by CFBundleIdentifier rules; longer strings are malformed.
#define SB_BUNDLE_ID_MAX_UTF16 255u

static SBExpansionOptions sb_stock_options(void) {
    return (SBExpansionOptions){
        .mode = SBExpansionModeImmediate,
        .withinWords = false,
        .playSound = false,
        .delayMs = SBExpansionDelayStockMs,
    };
}

static bool sb_bool_value(id v, bool fallback) {
    if ([v isKindOfClass:[NSNumber class]]) return [(NSNumber *)v boolValue];
    return fallback;
}

BOOL SBStudioBundleIDIsValid(NSString *s) {
    if (![s isKindOfClass:[NSString class]] || s.length == 0u || s.length > SB_BUNDLE_ID_MAX_UTF16) return NO;
    static NSCharacterSet *allowed = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        allowed = [NSCharacterSet characterSetWithCharactersInString:
            @"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_"];
    });
    return [s rangeOfCharacterFromSet:allowed.invertedSet].location == NSNotFound;
}

static NSString *sb_valid_bundle_id(id v) {
    if (![v isKindOfClass:[NSString class]]) return nil;
    NSString *s = [(NSString *)v stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    return SBStudioBundleIDIsValid(s) ? s.lowercaseString : nil;
}

@implementation SBExpansionSettings

- (instancetype)initWithOptions:(SBExpansionOptions)o denied:(NSSet<NSString *> *)denied rejected:(NSUInteger)rejected {
    self = [super init];
    if (self) {
        _options = o;
        _deniedBundleIDs = [denied copy] ?: [NSSet set];
        _rejectedDeniedEntries = rejected;
    }
    return self;
}

+ (instancetype)stockSettings {
    return [[self alloc] initWithOptions:sb_stock_options() denied:[NSSet set] rejected:0u];
}

+ (instancetype)settingsFromDictionary:(NSDictionary<NSString *, id> *)values {
    SBExpansionOptions o = sb_stock_options();
    if (![values isKindOfClass:[NSDictionary class]]) return [self stockSettings];

    id mode = values[SBStudioExpansionKeyMode];
    if ([mode isKindOfClass:[NSString class]]) {
        if ([mode isEqualToString:SBStudioExpansionModeDelimiterKeep]) o.mode = SBExpansionModeDelimiterKeep;
        else if ([mode isEqualToString:SBStudioExpansionModeDelimiterDiscard]) o.mode = SBExpansionModeDelimiterDiscard;
    }
    o.withinWords = sb_bool_value(values[SBStudioExpansionKeyWithinWords], false);
    o.playSound = sb_bool_value(values[SBStudioExpansionKeyPlaySound], false);

    id delay = values[SBStudioExpansionKeyDelayMs];
    if ([delay isKindOfClass:[NSNumber class]]) {
        double d = [(NSNumber *)delay doubleValue];
        if (d == d) { // NaN keeps the stock delay
            if (d <= 0.0) o.delayMs = 0u;
            else if (d >= (double)SBExpansionDelayMaxMs) o.delayMs = SBExpansionDelayMaxMs;
            else o.delayMs = (uint32_t)d;
        }
    }

    NSMutableSet<NSString *> *denied = [NSMutableSet set];
    NSUInteger rejected = 0u;
    id list = values[SBStudioExpansionKeyDeniedApps];
    if ([list isKindOfClass:[NSArray class]]) {
        for (id entry in (NSArray *)list) {
            NSString *bid = sb_valid_bundle_id(entry);
            if (bid) [denied addObject:bid];
            else rejected++;
        }
    } else if (list != nil) {
        rejected = 1u;
    }
    return [[self alloc] initWithOptions:o denied:denied rejected:rejected];
}

+ (instancetype)settingsFromDefaults:(NSUserDefaults *)defaults {
    if (!defaults) return [self stockSettings];
    NSMutableDictionary<NSString *, id> *values = [NSMutableDictionary dictionary];
    for (NSString *key in @[SBStudioExpansionKeyMode, SBStudioExpansionKeyWithinWords, SBStudioExpansionKeyPlaySound,
                            SBStudioExpansionKeyDelayMs, SBStudioExpansionKeyDeniedApps]) {
        id v = [defaults objectForKey:key];
        if (v) values[key] = v;
    }
    return [self settingsFromDictionary:values];
}

- (BOOL)deniesBundleID:(NSString *)bundleID {
    if (_deniedBundleIDs.count == 0u || ![bundleID isKindOfClass:[NSString class]] || bundleID.length == 0u) return NO;
    return [_deniedBundleIDs containsObject:bundleID.lowercaseString];
}

@end

bool SBExpansionIsAsciiAlnum(unichar c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

bool SBExpansionIsDelimiter(unichar c) {
    if (c == ' ') return true;
    return (c >= 0x21u && c <= 0x2Fu) || (c >= 0x3Au && c <= 0x40u) ||
           (c >= 0x5Bu && c <= 0x60u) || (c >= 0x7Bu && c <= 0x7Eu);
}

static inline bool snip_is_word_char(UTF32Char c) {
    if (c < 0x80u) return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    return CFCharacterSetIsLongCharacterMember(CFCharacterSetGetPredefined(kCFCharacterSetAlphaNumeric), c);
}

bool SBExpansionEndsWord(const unichar *buf, uint32_t len) {
    if (len == 0u) return false;
    UTF32Char c = buf[len - 1u];
    if (len >= 2u && CFStringIsSurrogateLowCharacter((UniChar)c) &&
        CFStringIsSurrogateHighCharacter(buf[len - 2u])) {
        c = CFStringGetLongCharacterForSurrogatePair(buf[len - 2u], (UniChar)c);
    }
    return snip_is_word_char(c);
}

bool SBExpansionKeywordNeedsBoundary(const unichar *kw, uint32_t kwLen, bool withinWords) {
    if (withinWords || !kw || kwLen == 0u) return false;
    UTF32Char first = kw[0];
    if (kwLen >= 2 && CFStringIsSurrogateHighCharacter(kw[0]) && CFStringIsSurrogateLowCharacter(kw[1])) {
        first = CFStringGetLongCharacterForSurrogatePair(kw[0], kw[1]);
    }
    return snip_is_word_char(first);
}

bool SBExpansionMatchKeyword(const unichar *buf, uint32_t len, bool boundaryBefore,
                             const unichar *kw, uint32_t kwLen, SBExpansionOptions opts,
                             SBExpansionMatch *out) {
    if (!buf || !kw || kwLen < 2u || len == 0u) return false;
    bool delimited = opts.mode == SBExpansionModeDelimiterKeep || opts.mode == SBExpansionModeDelimiterDiscard;
    uint32_t end = len;
    unichar delim = 0;
    if (delimited) {
        delim = buf[len - 1u];
        if (!SBExpansionIsDelimiter(delim)) return false;
        end = len - 1u;
    }
    if (kwLen > end) return false;
    uint32_t start = end - kwLen;
    if (memcmp(buf + start, kw, (size_t)kwLen * sizeof(unichar)) != 0) return false;
    if (SBExpansionKeywordNeedsBoundary(kw, kwLen, opts.withinWords)) {
        bool at_boundary = (start == 0u) ? boundaryBefore : !SBExpansionEndsWord(buf, start);
        if (!at_boundary) return false;
    }
    if (out) {
        out->kwLen = kwLen;
        out->deleteCount = delimited ? kwLen + 1u : kwLen;
        out->delimiter = delim;
        out->keepDelimiter = opts.mode == SBExpansionModeDelimiterKeep;
    }
    return true;
}

NSString *SBExpansionDeliveredText(NSString *expanded, SBExpansionMatch match, uint64_t cursorBack,
                                   uint64_t *outCursorBack) {
    if (![expanded isKindOfClass:[NSString class]] || expanded.length == 0u) return nil;
    if (!match.keepDelimiter || match.delimiter == 0) {
        if (outCursorBack) *outCursorBack = cursorBack;
        return expanded;
    }
    if (!SBExpansionIsDelimiter(match.delimiter)) return nil;
    // The delimiter stays where the user typed it: after the expansion. A {cursor} caret moves one further back.
    if (outCursorBack) *outCursorBack = cursorBack == 0u ? 0u : cursorBack + SBExpansionDelimiterMaxUTF16;
    unichar d = match.delimiter;
    return [expanded stringByAppendingString:[NSString stringWithCharacters:&d length:1u]];
}
