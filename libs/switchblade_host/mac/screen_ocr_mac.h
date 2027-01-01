// Screen selection OCR, included after vision_ocr_file_isolated in sys_media_mac.m.
#pragma once

// -----------------------------------------------------------------------------
// Screen OCR: interactive screencapture of a region, Vision OCR with line breaks kept, temp file removed
// -----------------------------------------------------------------------------

// The selection's text is cut on a composed-character boundary here, under Blood's 64 KiB read buffer.
#define SCREEN_OCR_TEXT_MAX 60000u

static char g_screen_ocr_buf[65536];
static G2TsvSlot g_screen_ocr_slot = G2_TSV_SLOT_INIT(g_screen_ocr_buf, false);
static atomic_bool g_screen_ocr_busy = false;

// Trims each line's edges and the whole text, drops blank lines, and turns tabs and other controls
// into spaces in one UTF-16 buffer pass, so the record's first tab is its only separator.
static NSString *screen_ocr_clean(NSString *raw) {
    if (!raw || raw.length == 0) return @"";
    NSCharacterSet *ws = [NSCharacterSet whitespaceCharacterSet];
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    for (NSString *line in [raw componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
        NSUInteger n = line.length;
        if (n == 0) continue;
        unichar *buf = (unichar *)malloc(n * sizeof(unichar));
        if (!buf) continue;
        [line getCharacters:buf range:NSMakeRange(0, n)];
        for (NSUInteger i = 0; i < n; i++) {
            unichar c = buf[i];
            if (c < 0x20u || (c >= 0x7Fu && c <= 0x9Fu)) buf[i] = ' ';
        }
        NSString *s = [[NSString alloc] initWithCharacters:buf length:n];
        free(buf);
        NSString *t = [s stringByTrimmingCharactersInSet:ws];
        if (t.length > 0) [lines addObject:t];
    }
    NSString *text = [lines componentsJoinedByString:@"\n"];
    if (text.length > SCREEN_OCR_TEXT_MAX) {
        NSRange last = [text rangeOfComposedCharacterSequenceAtIndex:SCREEN_OCR_TEXT_MAX];
        text = [text substringToIndex:last.location];
    }
    return text;
}
