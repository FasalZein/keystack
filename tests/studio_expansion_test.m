// Snippet auto-expansion settings and matching: synthetic buffers and in-memory settings only.
// No event tap, no typing, no system events, no persisted defaults.
// scripts/test-studio-expansion.sh, or:
// xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac \
//   tests/studio_expansion_test.m libs/switchblade_host/mac/studio_expansion.m -framework Cocoa \
//   -o .build/test-studio-expansion && .build/test-studio-expansion
#import <Cocoa/Cocoa.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "studio_expansion.h"

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); abort(); } } while (0)

// The stock suffix oracle, with Unicode word boundaries checked independently by NSCharacterSet.
static bool stock_oracle(const unichar *buf, uint32_t len, bool boundary_before, const unichar *kw, uint32_t klen) {
    if (klen < 2u || klen > len) return false;
    uint32_t start = len - klen;
    if (memcmp(buf + start, kw, (size_t)klen * sizeof(unichar)) != 0) return false;
    NSCharacterSet *words = NSCharacterSet.alphanumericCharacterSet;
    if ([words characterIsMember:kw[0]]) {
        if (start == 0u ? !boundary_before : [words characterIsMember:buf[start - 1u]]) return false;
    }
    return true;
}

static uint64_t g_rng = 0x9E3779B97F4A7C15uLL;
static uint32_t rnd(uint32_t n) {
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng % n);
}
static const unichar kAlphabet[] = {'a', 'b', 's', 'A', '1', ';', '.', ' ', '-', '!', 0x00E9, 0xD83D, 0xDE00, '\t'};
static unichar rnd_char(void) { return kAlphabet[rnd((uint32_t)(sizeof(kAlphabet) / sizeof(kAlphabet[0])))]; }

static SBExpansionOptions opts_mode(SBExpansionMode m, bool within) {
    SBExpansionOptions o = [SBExpansionSettings stockSettings].options;
    o.mode = m;
    o.withinWords = within;
    return o;
}

static bool match_str(NSString *typed, bool boundary_before, NSString *kw, SBExpansionOptions o, SBExpansionMatch *out) {
    unichar b[64], k[32];
    [typed getCharacters:b range:NSMakeRange(0, typed.length)];
    [kw getCharacters:k range:NSMakeRange(0, kw.length)];
    return SBExpansionMatchKeyword(b, (uint32_t)typed.length, boundary_before, k, (uint32_t)kw.length, o, out);
}

static void test_stock_differential(void) {
    SBExpansionOptions stock = [SBExpansionSettings stockSettings].options;
    unsigned hits = 0;
    for (int iter = 0; iter < 200000; iter++) {
        unichar buf[64], kw[32];
        uint32_t len = 1u + rnd(64u);
        for (uint32_t i = 0; i < len; i++) buf[i] = rnd_char();
        uint32_t klen = rnd(34u);
        if (klen > 32u) klen = 32u;
        // Half the time make the keyword a real suffix so matches are frequent.
        if (rnd(2u) == 0u && klen <= len) memcpy(kw, buf + (len - klen), (size_t)klen * sizeof(unichar));
        else for (uint32_t i = 0; i < klen; i++) kw[i] = rnd_char();
        bool bb = rnd(2u) == 0u;
        SBExpansionMatch m;
        memset(&m, 0xAB, sizeof(m));
        bool got = SBExpansionMatchKeyword(buf, len, bb, kw, klen, stock, &m);
        bool want = stock_oracle(buf, len, bb, kw, klen);
        CHECK(got == want);
        if (got) {
            hits++;
            CHECK(m.kwLen == klen && m.deleteCount == klen && m.delimiter == 0 && !m.keepDelimiter);
        }
    }
    CHECK(hits > 10000u);
}

static void test_modes(void) {
    SBExpansionMatch m;
    SBExpansionOptions imm = opts_mode(SBExpansionModeImmediate, false);
    SBExpansionOptions keep = opts_mode(SBExpansionModeDelimiterKeep, false);
    SBExpansionOptions drop = opts_mode(SBExpansionModeDelimiterDiscard, false);

    CHECK(!match_str(@"éabc", true, @"abc", imm, &m));
    CHECK(!match_str(@"xéab ", true, @"éab", keep, &m));
    CHECK(!match_str(@"𐐀sig", true, @"sig", imm, &m));
    CHECK(!match_str(@"x𐐀sig", true, @"𐐀sig", imm, &m));
    CHECK(match_str(@"hi sig", true, @"sig", imm, &m) && m.deleteCount == 3u);
    CHECK(!match_str(@"hi sig", true, @"sig", keep, &m));
    CHECK(!match_str(@"hi sig", true, @"sig", drop, &m));
    CHECK(match_str(@"hi sig ", true, @"sig", keep, &m));
    CHECK(m.kwLen == 3u && m.deleteCount == 4u && m.delimiter == ' ' && m.keepDelimiter);
    CHECK(match_str(@"hi sig.", true, @"sig", drop, &m));
    CHECK(m.deleteCount == 4u && m.delimiter == '.' && !m.keepDelimiter);
    // Letters, non-ASCII and control characters are not delimiters.
    CHECK(!match_str(@"sigx", true, @"sig", keep, &m));
    CHECK(!match_str(@"sig\u00E9", true, @"sig", keep, &m));
    CHECK(!match_str(@"sig\t", true, @"sig", keep, &m));
    CHECK(!match_str(@"sig\n", true, @"sig", keep, &m));
    // Word boundary before an alnum keyword, in every mode, unless within-words.
    CHECK(!match_str(@"xsig", true, @"sig", imm, &m));
    CHECK(!match_str(@"xsig ", true, @"sig", keep, &m));
    CHECK(match_str(@"xsig", true, @"sig", opts_mode(SBExpansionModeImmediate, true), &m));
    CHECK(match_str(@"xsig ", true, @"sig", opts_mode(SBExpansionModeDelimiterKeep, true), &m));
    CHECK(!match_str(@"sig", false, @"sig", imm, &m));
    CHECK(match_str(@"sig", false, @"sig", opts_mode(SBExpansionModeImmediate, true), &m));
    // Punctuation-led keywords expand inside words (stock), also with a delimiter.
    CHECK(match_str(@"x;sig", true, @";sig", imm, &m));
    CHECK(match_str(@"x;sig!", true, @";sig", drop, &m) && m.deleteCount == 5u);
    // A keyword ending in a delimiter char still needs its own trailing delimiter in delimiter modes.
    CHECK(match_str(@"ty; ", true, @"ty;", keep, &m) && m.deleteCount == 4u);
    // Invalid input.
    unichar one = 'a';
    CHECK(!SBExpansionMatchKeyword(NULL, 3u, true, &one, 2u, imm, &m));
    CHECK(!SBExpansionMatchKeyword(&one, 0u, true, &one, 2u, imm, &m));
    CHECK(!SBExpansionMatchKeyword(&one, 1u, true, &one, 1u, imm, &m));
    // Max keyword + delimiter stays within the 64 backspaces the delivery path allows.
    NSString *kw32 = [@"" stringByPaddingToLength:32 withString:@"k" startingAtIndex:0];
    CHECK(match_str([kw32 stringByAppendingString:@" "], true, kw32, keep, &m) && m.deleteCount == 33u);
}

static void test_delimiter_property(void) {
    // Every delimiter mode match deletes exactly keyword + 1 and records the typed last character.
    for (int iter = 0; iter < 100000; iter++) {
        unichar buf[64], kw[32];
        uint32_t len = 1u + rnd(64u);
        for (uint32_t i = 0; i < len; i++) buf[i] = rnd_char();
        uint32_t klen = 2u + rnd(8u);
        if (klen + 1u <= len) memcpy(kw, buf + (len - 1u - klen), (size_t)klen * sizeof(unichar));
        else for (uint32_t i = 0; i < klen; i++) kw[i] = rnd_char();
        SBExpansionMode mode = rnd(2u) ? SBExpansionModeDelimiterKeep : SBExpansionModeDelimiterDiscard;
        bool within = rnd(2u);
        SBExpansionMatch m;
        bool got = SBExpansionMatchKeyword(buf, len, true, kw, klen, opts_mode(mode, within), &m);
        bool want = SBExpansionIsDelimiter(buf[len - 1u]) &&
                    (within ? (klen + 1u <= len && memcmp(buf + len - 1u - klen, kw, klen * sizeof(unichar)) == 0)
                            : stock_oracle(buf, len - 1u, true, kw, klen));
        CHECK(got == want);
        if (got) {
            CHECK(m.deleteCount == klen + 1u && m.delimiter == buf[len - 1u]);
            CHECK(m.keepDelimiter == (mode == SBExpansionModeDelimiterKeep));
        }
    }
}

static void test_delivered_text(void) {
    SBExpansionMatch keep = {.kwLen = 3u, .deleteCount = 4u, .delimiter = ' ', .keepDelimiter = true};
    SBExpansionMatch drop = {.kwLen = 3u, .deleteCount = 4u, .delimiter = ' ', .keepDelimiter = false};
    SBExpansionMatch imm = {.kwLen = 3u, .deleteCount = 3u, .delimiter = 0, .keepDelimiter = false};
    uint64_t back = 99;
    CHECK([SBExpansionDeliveredText(@"Hello", keep, 0, &back) isEqualToString:@"Hello "] && back == 0u);
    CHECK([SBExpansionDeliveredText(@"Hello", keep, 2, &back) isEqualToString:@"Hello "] && back == 3u);
    CHECK([SBExpansionDeliveredText(@"Hello", drop, 2, &back) isEqualToString:@"Hello"] && back == 2u);
    CHECK([SBExpansionDeliveredText(@"Hello", imm, 0, &back) isEqualToString:@"Hello"] && back == 0u);
    CHECK(SBExpansionDeliveredText(@"", keep, 0, &back) == nil);
    SBExpansionMatch bad = {.kwLen = 3u, .deleteCount = 4u, .delimiter = 'x', .keepDelimiter = true};
    CHECK(SBExpansionDeliveredText(@"Hello", bad, 0, &back) == nil);
}

static void test_settings(void) {
    CHECK(SBStudioBundleIDIsValid(@"a") && SBStudioBundleIDIsValid(@"com.Example_app-2"));
    CHECK(!SBStudioBundleIDIsValid(@"") && !SBStudioBundleIDIsValid(@"com/example") && !SBStudioBundleIDIsValid(@" app"));
    NSString *limit = [@"" stringByPaddingToLength:255 withString:@"x" startingAtIndex:0];
    CHECK(SBStudioBundleIDIsValid(limit) && !SBStudioBundleIDIsValid([limit stringByAppendingString:@"y"]));
    SBExpansionSettings *stock = [SBExpansionSettings stockSettings];
    CHECK(stock.options.mode == SBExpansionModeImmediate && !stock.options.withinWords);
    CHECK(!stock.options.playSound && stock.options.delayMs == SBExpansionDelayStockMs && stock.options.delayMs == 10u);
    CHECK(stock.deniedBundleIDs.count == 0u);

    SBExpansionSettings *empty = [SBExpansionSettings settingsFromDictionary:@{}];
    CHECK(memcmp(&(SBExpansionOptions){empty.options.mode, empty.options.withinWords, empty.options.playSound, empty.options.delayMs},
                 &(SBExpansionOptions){stock.options.mode, stock.options.withinWords, stock.options.playSound, stock.options.delayMs},
                 sizeof(SBExpansionOptions)) == 0);

    SBExpansionSettings *s = [SBExpansionSettings settingsFromDictionary:@{
        SBStudioExpansionKeyMode: SBStudioExpansionModeDelimiterKeep,
        SBStudioExpansionKeyWithinWords: @YES,
        SBStudioExpansionKeyPlaySound: @YES,
        SBStudioExpansionKeyDelayMs: @250,
        SBStudioExpansionKeyDeniedApps: @[@"com.example.Editor", @" com.example.term ", @"", @42, @"bad id!", @"com.example.editor"],
    }];
    CHECK(s.options.mode == SBExpansionModeDelimiterKeep && s.options.withinWords && s.options.playSound);
    CHECK(s.options.delayMs == 250u);
    CHECK(s.deniedBundleIDs.count == 2u && s.rejectedDeniedEntries == 3u);
    CHECK([s deniesBundleID:@"COM.EXAMPLE.EDITOR"] && [s deniesBundleID:@"com.example.term"]);
    CHECK(![s deniesBundleID:@"com.example.other"] && ![s deniesBundleID:nil] && ![s deniesBundleID:@""]);

    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyMode: @"delimiterDiscard"}].options.mode == SBExpansionModeDelimiterDiscard);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyMode: @"Immediately"}].options.mode == SBExpansionModeImmediate);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyMode: @7}].options.mode == SBExpansionModeImmediate);
    CHECK(![SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyWithinWords: @"YES"}].options.withinWords);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @-5}].options.delayMs == 0u);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @0}].options.delayMs == 0u);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @1899.9}].options.delayMs == 1899u);
    CHECK(SBExpansionDelayMaxMs == 1900u);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @1901}].options.delayMs == SBExpansionDelayMaxMs);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @(1e300)}].options.delayMs == SBExpansionDelayMaxMs);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @(NAN)}].options.delayMs == 10u);
    CHECK([SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDelayMs: @"500"}].options.delayMs == 10u);
    SBExpansionSettings *notArray = [SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDeniedApps: @"com.example.a"}];
    CHECK(notArray.deniedBundleIDs.count == 0u && notArray.rejectedDeniedEntries == 1u);
    CHECK([SBExpansionSettings settingsFromDictionary:(NSDictionary *)@[]].deniedBundleIDs.count == 0u);

    // No truncation: every valid saved exclusion is kept.
    NSMutableArray *many = [NSMutableArray array];
    for (int i = 0; i < 5000; i++) [many addObject:[NSString stringWithFormat:@"com.example.app%d", i]];
    SBExpansionSettings *big = [SBExpansionSettings settingsFromDictionary:@{SBStudioExpansionKeyDeniedApps: many}];
    CHECK(big.deniedBundleIDs.count == 5000u && big.rejectedDeniedEntries == 0u);
    CHECK([big deniesBundleID:@"com.example.app4999"] && [big deniesBundleID:@"com.example.app0"]);

    // NSUserDefaults path through the in-memory registration domain of a throwaway suite (nothing persisted).
    NSString *suite = [NSString stringWithFormat:@"test.switchblade.studio-expansion.%d", (int)getpid()];
    NSUserDefaults *d = [[NSUserDefaults alloc] initWithSuiteName:suite];
    CHECK(d != nil);
    SBExpansionSettings *fromEmpty = [SBExpansionSettings settingsFromDefaults:d];
    CHECK(fromEmpty.options.mode == SBExpansionModeImmediate && fromEmpty.options.delayMs == 10u &&
          fromEmpty.deniedBundleIDs.count == 0u);
    [d registerDefaults:@{SBStudioExpansionKeyMode: SBStudioExpansionModeDelimiterDiscard,
                          SBStudioExpansionKeyDelayMs: @40,
                          SBStudioExpansionKeyDeniedApps: @[@"com.example.chat"]}];
    SBExpansionSettings *fromD = [SBExpansionSettings settingsFromDefaults:d];
    CHECK(fromD.options.mode == SBExpansionModeDelimiterDiscard && fromD.options.delayMs == 40u);
    CHECK([fromD deniesBundleID:@"com.example.chat"]);
    CHECK([SBExpansionSettings settingsFromDefaults:nil].options.delayMs == 10u);
}

int main(void) {
    @autoreleasepool {
        test_stock_differential();
        test_modes();
        test_delimiter_property();
        test_delivered_text();
        test_settings();
    }
    printf("studio_expansion_test: OK\n");
    return 0;
}
