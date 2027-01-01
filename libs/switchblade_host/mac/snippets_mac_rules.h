// Snippet rules for the macOS auto-expansion tap: one keyword plus its UTF-8 template, parsed
// from the expander TSV that src/snippets sends. Included once, by snippets_mac.m only, after
// SNIP_KW_MAX_UTF16, SNIP_MAX_RULES and SNIP_MAX_TEMPLATE_UTF8 are defined.
#pragma once

@interface SwitchbladeSnippetRule : NSObject
@property (nonatomic, copy) NSData *templateUtf8;
@property (nonatomic, assign) NSUInteger kwLen;
- (const unichar *)kwChars;
@end

@implementation SwitchbladeSnippetRule {
    unichar _kwBuf[SNIP_KW_MAX_UTF16];
}

- (instancetype)initWithKeyword:(NSString *)kw templateUtf8:(NSData *)tplUtf8 {
    self = [super init];
    if (self) {
        _templateUtf8 = [tplUtf8 copy];
        _kwLen = kw.length;
        [kw getCharacters:_kwBuf range:NSMakeRange(0, _kwLen)];
    }
    return self;
}

- (const unichar *)kwChars {
    return _kwBuf;
}
@end

static NSString *snip_unescape_tsv(NSString *raw) {
    if (!raw || raw.length == 0) return @"";
    if ([raw rangeOfString:@"\\"].location == NSNotFound) return raw;
    NSUInteger n = raw.length;
    unichar *in = (unichar *)malloc(n * sizeof(unichar));
    unichar *out = (unichar *)malloc(n * sizeof(unichar));
    if (!in || !out) {
        free(in);
        free(out);
        return raw;
    }
    [raw getCharacters:in range:NSMakeRange(0, n)];
    NSUInteger o = 0;
    for (NSUInteger i = 0; i < n; i++) {
        if (in[i] == '\\' && i + 1u < n) {
            unichar nx = in[++i];
            if (nx == 't') out[o++] = '\t';
            else if (nx == 'n') out[o++] = '\n';
            else if (nx == 'r') out[o++] = '\r';
            else if (nx == '\\') out[o++] = '\\';
            else {
                out[o++] = '\\';
                out[o++] = nx;
            }
        } else {
            out[o++] = in[i];
        }
    }
    NSString *res = [[NSString alloc] initWithCharacters:out length:o];
    free(in);
    free(out);
    return res ?: @"";
}

static NSArray<SwitchbladeSnippetRule *> *snip_parse_tsv(const uint8_t *tsv, uint64_t tsv_len) {
    if (!tsv || tsv_len == 0) return @[];
    NSString *raw = g2_ns_from_utf8(tsv, tsv_len);
    if (!raw || raw.length == 0) return @[];

    NSMutableArray<SwitchbladeSnippetRule *> *rules = [NSMutableArray array];
    NSCharacterSet *ws = [NSCharacterSet whitespaceAndNewlineCharacterSet];
    for (NSString *rawLine in [raw componentsSeparatedByString:@"\n"]) {
        if (rules.count >= SNIP_MAX_RULES) break;
        NSString *line = [rawLine hasSuffix:@"\r"]
            ? [rawLine substringToIndex:(rawLine.length - 1u)]
            : rawLine;
        NSString *trimmed = [line stringByTrimmingCharactersInSet:ws];
        if (trimmed.length == 0 || [trimmed hasPrefix:@"#"]) continue;
        if ([trimmed isEqualToString:@"SWITCHBLADE_SNIPPETS_V1"] ||
            [trimmed isEqualToString:@"KNIFE_SNIPPETS_V1"]) {
            continue;
        }
        NSArray<NSString *> *cols = [line componentsSeparatedByString:@"\t"];
        if (cols.count < 2) continue;

        NSString *kw = [snip_unescape_tsv(cols[0]) stringByTrimmingCharactersInSet:ws];
        if (kw.length < 2u || kw.length > SNIP_KW_MAX_UTF16) continue;

        NSString *tpl = nil;
        if (cols.count == 2 || cols.count == 3) {
            tpl = snip_unescape_tsv(cols[1]);
        } else {
            NSMutableString *joined = [NSMutableString stringWithString:snip_unescape_tsv(cols[3])];
            for (NSUInteger k = 4; k < cols.count; k++) {
                [joined appendString:@"\t"];
                [joined appendString:snip_unescape_tsv(cols[k])];
            }
            tpl = joined;
        }
        if (!tpl || tpl.length == 0) continue;
        NSData *tplData = [tpl dataUsingEncoding:NSUTF8StringEncoding];
        if (!tplData || tplData.length == 0u || tplData.length > SNIP_MAX_TEMPLATE_UTF8) continue;
        [rules addObject:[[SwitchbladeSnippetRule alloc] initWithKeyword:kw templateUtf8:tplData]];
    }

    [rules sortUsingComparator:^NSComparisonResult(SwitchbladeSnippetRule *a, SwitchbladeSnippetRule *b) {
        if (a.kwLen != b.kwLen) return (b.kwLen > a.kwLen) ? NSOrderedDescending : NSOrderedAscending;
        return NSOrderedSame;
    }];
    return rules;
}
