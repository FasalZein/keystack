// Switchblade Studio inspector model: see studio_inspector_model.h.
#import "studio_inspector_model.h"

static const NSUInteger kSBNameMax = 64;

NSErrorDomain const SBInspectorNamesErrorDomain = @"SBInspectorNames";

NSString *SBInspectorClean(NSString *s, NSUInteger maxLen) {
    if (![s isKindOfClass:NSString.class]) return @"";
    NSMutableString *out = [NSMutableString stringWithCapacity:s.length];
    [s enumerateSubstringsInRange:NSMakeRange(0, s.length)
                          options:NSStringEnumerationByComposedCharacterSequences
                       usingBlock:^(NSString *ch, NSRange r, NSRange er, BOOL *stop) {
                           (void)r; (void)er;
                           unichar c = [ch characterAtIndex:0];
                           if (ch.length == 1 && (c < 0x20 || c == 0x7f || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069))) {
                               [out appendString:@" "];
                           } else {
                               [out appendString:ch];
                           }
                           if (out.length >= maxLen) *stop = YES;
                       }];
    NSString *t = [out stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    while ([t containsString:@"  "]) t = [t stringByReplacingOccurrencesOfString:@"  " withString:@" "];
    return t;
}

static NSNumber *num(NSDictionary *d, NSString *k) {
    id v = d[k];
    return [v isKindOfClass:NSNumber.class] ? v : nil;
}
static NSString *str(NSDictionary *d, NSString *k) {
    id v = d[k];
    return [v isKindOfClass:NSString.class] && [v length] ? SBInspectorClean(v, 256) : nil;
}

@implementation SBInspectorRow
- (NSString *)processName { return str(self.snapshot, @"name") ?: @""; }
- (NSInteger)pid { return num(self.snapshot, @"pid").integerValue; }
- (NSString *)title {
    if (self.label.length) return self.label;
    if (self.processName.length) return self.processName;
    return [NSString stringWithFormat:@"PID %ld", (long)self.pid];
}
- (SBInspectorActivity)activity {
    NSNumber *c = num(self.snapshot, @"connections");
    if (!c || ![num(self.snapshot, @"complete") boolValue]) return SBInspectorActivityUnknown;
    return c.integerValue > 0 ? SBInspectorActivityConnected : SBInspectorActivityNoCurrent;
}
- (NSString *)activityText {
    switch (self.activity) {
    case SBInspectorActivityConnected: {
        NSInteger n = num(self.snapshot, @"connections").integerValue;
        return n == 1 ? @"1 connection" : [NSString stringWithFormat:@"%@ connections",
            [NSNumberFormatter localizedStringFromNumber:@(n) numberStyle:NSNumberFormatterDecimalStyle]];
    }
    case SBInspectorActivityNoCurrent: return @"No current connections";
    case SBInspectorActivityUnknown: return @"Connections unknown";
    }
    return @"Connections unknown";
}
- (BOOL)canStop { return [num(self.snapshot, @"canStop") boolValue] && self.pid > 0; }
@end

@implementation SBInspectorNames {
    NSMutableDictionary<NSString *, NSString *> *_names;
}
- (instancetype)initWithConfigDir:(NSURL *)configDir demo:(BOOL)demo {
    if ((self = [super init])) {
        _names = [NSMutableDictionary dictionary];
        if (!demo && configDir.isFileURL)
            _fileURL = [[configDir URLByAppendingPathComponent:@"studio" isDirectory:YES]
                URLByAppendingPathComponent:@"port-names.json"];
        if (demo) {
            _names[@"3000"] = @"Storefront";
            _names[@"5173"] = @"Docs preview";
            _names[@"8787"] = @"Worker API";
        }
        [self reload];
    }
    return self;
}
// The names on disk: an empty map when the file does not exist, nil when it exists but cannot
// be read or parsed.
- (NSMutableDictionary<NSString *, NSString *> *)readFile {
    NSError *err = nil;
    NSData *data = [NSData dataWithContentsOfURL:_fileURL options:0 error:&err];
    if (!data) {
        BOOL missing = [err.domain isEqualToString:NSCocoaErrorDomain] && err.code == NSFileReadNoSuchFileError;
        return missing ? [NSMutableDictionary dictionary] : nil;
    }
    id obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    NSDictionary *names = [obj isKindOfClass:NSDictionary.class] ? obj[@"names"] : nil;
    if (![names isKindOfClass:NSDictionary.class]) return nil;
    NSMutableDictionary<NSString *, NSString *> *out = [NSMutableDictionary dictionary];
    for (NSString *k in names) {
        NSInteger p = [k isKindOfClass:NSString.class] ? k.integerValue : 0;
        NSString *v = SBInspectorClean(names[k], kSBNameMax);
        if (p > 0 && p <= 65535 && v.length) out[[NSString stringWithFormat:@"%ld", (long)p]] = v;
    }
    return out;
}
- (void)reload {
    if (!_fileURL) return;
    NSMutableDictionary *disk = [self readFile];
    if (disk) _names = disk;   // unreadable: keep what we had, never overwrite blindly
}
- (NSString *)nameForPort:(NSInteger)port {
    return port > 0 ? _names[[NSString stringWithFormat:@"%ld", (long)port]] : nil;
}
- (BOOL)setName:(NSString *)name forPort:(NSInteger)port error:(NSError **)error {
    if (port <= 0 || port > 65535) return NO;
    NSString *key = [NSString stringWithFormat:@"%ld", (long)port];
    NSString *clean = SBInspectorClean(name ?: @"", kSBNameMax);
    // Start from the file, not from this copy: another page may have saved a name since.
    NSMutableDictionary *next = _fileURL ? [self readFile] : [_names mutableCopy];
    if (!next) {
        if (error) *error = [NSError errorWithDomain:SBInspectorNamesErrorDomain code:SBInspectorNamesErrorUnreadable userInfo:@{
            NSLocalizedDescriptionKey: @"Couldn’t save the name: the saved port names can’t be read. The file was left as it is.",
            NSFilePathErrorKey: _fileURL.path ?: @""}];
        return NO;
    }
    if (clean.length) next[key] = clean; else [next removeObjectForKey:key];
    if (_fileURL) {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSURL *dir = _fileURL.URLByDeletingLastPathComponent;
        if (![fm createDirectoryAtURL:dir withIntermediateDirectories:YES
                           attributes:@{NSFilePosixPermissions: @0700} error:error]) return NO;
        NSData *data = [NSJSONSerialization dataWithJSONObject:@{@"version": @1, @"names": next}
                                                       options:NSJSONWritingSortedKeys | NSJSONWritingPrettyPrinted
                                                         error:error];
        if (!data) return NO;
        NSURL *tmp = [dir URLByAppendingPathComponent:[NSString stringWithFormat:@".port-names.%@.tmp", NSUUID.UUID.UUIDString]];
        if (![fm createFileAtPath:tmp.path contents:data attributes:@{NSFilePosixPermissions: @0600}]) {
            if (error) *error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:nil];
            return NO;
        }
        if (rename(tmp.fileSystemRepresentation, _fileURL.fileSystemRepresentation) != 0) {
            if (error) *error = [NSError errorWithDomain:NSPOSIXErrorDomain code:errno userInfo:nil];
            [fm removeItemAtURL:tmp error:nil];
            return NO;
        }
    }
    _names = next;
    return YES;
}
@end

NSArray<SBInspectorRow *> *SBInspectorRows(NSArray<NSDictionary *> *procs, SBInspectorNames *names, BOOL activity) {
    NSMutableArray<SBInspectorRow *> *rows = [NSMutableArray array];
    for (NSDictionary *p in procs) {
        if (![p isKindOfClass:NSDictionary.class] || num(p, @"pid").integerValue <= 0) continue;
        NSMutableOrderedSet<NSNumber *> *ports = [NSMutableOrderedSet orderedSet];
        id raw = p[@"ports"];
        if ([raw isKindOfClass:NSArray.class])
            for (id n in raw)
                if ([n isKindOfClass:NSNumber.class] && [n integerValue] > 0 && [n integerValue] <= 65535) [ports addObject:n];
        if (activity) {
            SBInspectorRow *r = [SBInspectorRow new];
            r.snapshot = p;
            r.port = ports.count ? ports.firstObject.integerValue : 0;
            r.label = [names nameForPort:r.port];
            [rows addObject:r];
            continue;
        }
        for (NSNumber *n in ports) {
            SBInspectorRow *r = [SBInspectorRow new];
            r.snapshot = p;
            r.port = n.integerValue;
            r.label = [names nameForPort:r.port];
            [rows addObject:r];
        }
    }
    [rows sortUsingComparator:^NSComparisonResult(SBInspectorRow *a, SBInspectorRow *b) {
        if (activity) {
            double ca = num(a.snapshot, @"cpu").doubleValue, cb = num(b.snapshot, @"cpu").doubleValue;
            if (ca != cb) return ca > cb ? NSOrderedAscending : NSOrderedDescending;
            double ma = num(a.snapshot, @"rss").doubleValue, mb = num(b.snapshot, @"rss").doubleValue;
            if (ma != mb) return ma > mb ? NSOrderedAscending : NSOrderedDescending;
        } else if (a.port != b.port) {
            return a.port < b.port ? NSOrderedAscending : NSOrderedDescending;
        }
        return a.pid < b.pid ? NSOrderedAscending : (a.pid > b.pid ? NSOrderedDescending : NSOrderedSame);
    }];
    return rows;
}

NSArray<SBInspectorRow *> *SBInspectorFiltered(NSArray<SBInspectorRow *> *rows, NSString *query, SBInspectorFilter filter) {
    NSString *q = SBInspectorClean(query ?: @"", 128);
    NSStringCompareOptions opt = NSCaseInsensitiveSearch | NSDiacriticInsensitiveSearch | NSWidthInsensitiveSearch;
    NSMutableArray *out = [NSMutableArray array];
    for (SBInspectorRow *r in rows) {
        if (filter == SBInspectorFilterNamed && !r.label.length) continue;
        if (filter == SBInspectorFilterConnected && r.activity != SBInspectorActivityConnected) continue;
        if (q.length) {
            NSArray *hay = @[r.title, r.processName, str(r.snapshot, @"project") ?: @"",
                             r.port ? [NSString stringWithFormat:@"%ld", (long)r.port] : @"",
                             [NSString stringWithFormat:@"%ld", (long)r.pid]];
            BOOL hit = NO;
            for (NSString *h in hay)
                if ([h rangeOfString:q options:opt].location != NSNotFound) { hit = YES; break; }
            if (!hit) continue;
        }
        [out addObject:r];
    }
    return out;
}

NSString *SBInspectorPortsText(NSDictionary *s, BOOL shortForm) {
    id raw = s[@"ports"];
    NSMutableArray<NSNumber *> *ports = [NSMutableArray array];
    if ([raw isKindOfClass:NSArray.class])
        for (id n in raw)
            if ([n isKindOfClass:NSNumber.class] && [n integerValue] > 0 && [n integerValue] <= 65535) [ports addObject:n];
    if (ports.count) {
        NSString *list = [ports componentsJoinedByString:@", "];
        return shortForm ? list : [NSString stringWithFormat:@"%@ %@", ports.count == 1 ? @"Port" : @"Ports", list];
    }
    BOOL known = [raw isKindOfClass:NSArray.class] && [num(s, @"complete") boolValue];
    if (known) return shortForm ? @"None listening" : @"No listening port";
    return shortForm ? @"Unknown" : @"Ports unknown";
}

NSString *SBInspectorDuration(NSNumber *seconds) {
    if (![seconds isKindOfClass:NSNumber.class] || seconds.doubleValue < 0) return nil;
    NSDateComponentsFormatter *f = [NSDateComponentsFormatter new];
    f.unitsStyle = NSDateComponentsFormatterUnitsStyleAbbreviated;
    f.maximumUnitCount = 2;
    f.allowedUnits = NSCalendarUnitDay | NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond;
    return [f stringFromTimeInterval:seconds.doubleValue];
}

NSString *SBInspectorBytes(NSNumber *bytes) {
    if (![bytes isKindOfClass:NSNumber.class] || bytes.longLongValue < 0) return nil;
    NSByteCountFormatter *f = [NSByteCountFormatter new];
    f.countStyle = NSByteCountFormatterCountStyleMemory;
    f.allowsNonnumericFormatting = NO;
    return [f stringFromByteCount:bytes.longLongValue];
}

NSString *SBInspectorPercent(NSNumber *pct) {
    if (![pct isKindOfClass:NSNumber.class] || pct.doubleValue < 0) return nil;
    return [NSString stringWithFormat:@"%.1f%%", pct.doubleValue];
}

NSString *SBInspectorStopExplanation(SBInspectorRow *row) {
    NSMutableArray<NSString *> *parts = [NSMutableArray array];
    [parts addObject:[NSString stringWithFormat:@"Keystack asks %@ (PID %ld) to quit with a graceful stop signal. It can finish its work and exit, or ignore the request; nothing is forced.",
        row.processName.length ? row.processName : row.title, (long)row.pid]];
    switch (row.activity) {
    case SBInspectorActivityConnected:
        [parts addObject:[NSString stringWithFormat:@"It has %@ right now. Those clients lose their connection.", row.activityText.lowercaseString]];
        break;
    case SBInspectorActivityNoCurrent:
        [parts addObject:@"It has no connections at this moment. Something may still depend on it."];
        break;
    case SBInspectorActivityUnknown:
        [parts addObject:@"Its connections could not be read, so it may be in use."];
        break;
    }
    [parts addObject:@"Before sending, Keystack checks again that the same process still owns the same ports."];
    return [parts componentsJoinedByString:@"\n\n"];
}
