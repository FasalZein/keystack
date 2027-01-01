// Private bridge to the same preferences that the macOS expansion tap reads.
// Not called by demo, simulations or offscreen rendering.
#import <Foundation/Foundation.h>
#import "../../libs/switchblade_host/mac/studio_expansion.h"

extern BOOL SBStudioBundleIDIsValid(NSString *bundleID);

uint64_t ks_expansion_read(uint8_t *out, uint64_t cap) {
    @autoreleasepool {
        NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
        SBExpansionSettings *prefs = [SBExpansionSettings settingsFromDefaults:defaults];
        SBExpansionOptions o = prefs.options;
        NSArray *ids = [defaults arrayForKey:SBStudioExpansionKeyDeniedApps] ?: @[];
        BOOL valid = prefs.rejectedDeniedEntries == 0;
        // Never split a malformed value into new, valid exclusions. Keep one
        // repairable row per entry, without serializing arbitrary defaults.
        NSMutableArray *shown = [NSMutableArray array];
        for (id bid in ids) {
            BOOL string = [bid isKindOfClass:NSString.class];
            if (!string || !SBStudioBundleIDIsValid(bid)) valid = NO;
            BOOL safe = string && [bid length] && [bid length] <= 255 && ![bid containsString:@","] &&
                [bid rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location == NSNotFound;
            [shown addObject:safe ? bid : @"(not valid)"];
        }
        if (!valid && !shown.count) [shown addObject:@"(not valid)"];
        NSDictionary *values = @{
            @"mode": @(o.mode), @"delay": @(o.delayMs), @"sound": @(o.playSound),
            @"words": @(o.withinWords), @"valid": @(valid),
            @"apps": [shown componentsJoinedByString:@", "]
        };
        NSData *data = [NSJSONSerialization dataWithJSONObject:values options:0 error:NULL];
        if (!data.length || data.length > cap) return 0;
        memcpy(out, data.bytes, data.length);
        return data.length;
    }
}

uint64_t ks_expansion_write(const uint8_t *name, uint64_t n, const uint8_t *value, uint64_t len) {
    @autoreleasepool {
        NSString *field = [[NSString alloc] initWithBytes:name length:n encoding:NSUTF8StringEncoding];
        NSString *raw = [[NSString alloc] initWithBytes:value length:len encoding:NSUTF8StringEncoding];
#if !__has_feature(objc_arc)
        [field autorelease];
        [raw autorelease];
#endif
        if (!field || !raw) return 0;
        NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
        NSString *key;
        id next;
        if ([field isEqualToString:@"mode"]) {
            key = SBStudioExpansionKeyMode;
            NSArray *modes = @[SBStudioExpansionModeImmediate, SBStudioExpansionModeDelimiterKeep, SBStudioExpansionModeDelimiterDiscard];
            if (raw.integerValue < 0 || raw.integerValue >= (NSInteger)modes.count) return 0;
            next = modes[raw.integerValue];
        } else if ([field isEqualToString:@"delay"]) {
            key = SBStudioExpansionKeyDelayMs;
            if (raw.integerValue < 0 || raw.integerValue > SBExpansionDelayMaxMs) return 0;
            next = @(raw.integerValue);
        } else if ([field isEqualToString:@"words"] || [field isEqualToString:@"sound"]) {
            key = [field isEqualToString:@"words"] ? SBStudioExpansionKeyWithinWords : SBStudioExpansionKeyPlaySound;
            next = @(raw.boolValue);
        } else if ([field isEqualToString:@"apps"]) {
            key = SBStudioExpansionKeyDeniedApps;
            NSMutableArray *ids = [NSMutableArray array];
            for (NSString *part in [raw componentsSeparatedByString:@","]) {
                NSString *bid = [part stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
                if (!bid.length) continue;
                if (!SBStudioBundleIDIsValid(bid)) return 0;
                [ids addObject:bid];
            }
            next = ids;
        } else return 0;
        if ([defaults objectIsForcedForKey:key]) return 0;
        id previous = [defaults objectForKey:key];
        [defaults setObject:next forKey:key];
        if ([[defaults objectForKey:key] isEqual:next]) return 1;
        if (previous) [defaults setObject:previous forKey:key];
        else [defaults removeObjectForKey:key];
        return 0;
    }
}
