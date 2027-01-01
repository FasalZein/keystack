// Rich clipboard flavors (libs/switchblade_host/mac/clip_rich_mac.m, #182):
// - Reads the RTF or HTML an app put beside the text the last poll returned, only while the pasteboard
//   is still that change, not concealed and not from a password manager; an oversized flavor is skipped.
//   Several items are joined item by item within the same one-flavor budget.
// - Writes or pastes a clip back with its RTF and HTML on one pasteboard item, so rich editors keep the
//   formatting and plain-text fields still read the string.
#include "desktop_internal.h"
#include <string.h>

static NSPasteboardType clip_rich_type(uint64_t fmt) {
    return fmt == 0uLL ? NSPasteboardTypeRTF : NSPasteboardTypeHTML;
}

// Several pasteboard items (a multi-selection copy): stringForType: joins their strings with "\n" while
// dataForType: gives only the first item's flavor. Join every item's flavor the same way, an item without
// one taking its plain string, so the styles match the text. Every item must carry a string; the items'
// flavors and strings together stay inside `cap` (the one-flavor budget), else nothing (as today).
static NSData *clip_rich_join_items(NSArray<NSPasteboardItem *> *items, NSPasteboardType type, uint64_t cap) {
    if (items.count < 2 || items.count > 64) return nil;
    uint64_t total = 0;
    bool any = false;
    for (NSPasteboardItem *item in items) {
        NSString *s = [item stringForType:NSPasteboardTypeString];
        if (!s) return nil;
        NSData *dt = [item dataForType:type];
        total += (uint64_t)[s lengthOfBytesUsingEncoding:NSUTF8StringEncoding] + (uint64_t)dt.length;
        if (total > cap) return nil;
        if (dt.length) any = true;
    }
    if (!any) return nil;
    bool html = [type isEqualToString:NSPasteboardTypeHTML];
    NSMutableString *h = html ? [NSMutableString string] : nil;
    NSMutableAttributedString *r = html ? nil : [[NSMutableAttributedString alloc] init];
    for (NSUInteger i = 0; i < items.count; ++i) {
        NSPasteboardItem *item = items[i];
        NSString *s = [item stringForType:NSPasteboardTypeString];
        NSData *dt = [item dataForType:type];
        if (html) {
            if (i > 0) [h appendString:@"<br>"];
            if (dt.length) {
                NSString *part = [[NSString alloc] initWithData:dt encoding:NSUTF8StringEncoding];
                if (!part) return nil;
                [h appendString:part];
            } else {
                NSString *esc = [[[[s stringByReplacingOccurrencesOfString:@"&" withString:@"&amp;"]
                    stringByReplacingOccurrencesOfString:@"<" withString:@"&lt;"]
                    stringByReplacingOccurrencesOfString:@">" withString:@"&gt;"]
                    stringByReplacingOccurrencesOfString:@"\n" withString:@"<br>"];
                [h appendString:esc];
            }
        } else {
            if (i > 0) [r appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n"]];
            NSAttributedString *part = dt.length ? [[NSAttributedString alloc] initWithRTF:dt documentAttributes:nil]
                                                 : [[NSAttributedString alloc] initWithString:s];
            if (!part) return nil;
            [r appendAttributedString:part];
        }
    }
    NSData *out = html ? [h dataUsingEncoding:NSUTF8StringEncoding]
                       : [r RTFFromRange:NSMakeRange(0, r.length) documentAttributes:@{NSDocumentTypeDocumentAttribute: NSRTFTextDocumentType}];
    return (out && (uint64_t)out.length <= cap) ? out : nil;
}

uint64_t switchblade_mac_clipboard_read_rich(uint64_t host, uint64_t fmt, uint8_t *out_buf, uint64_t out_cap) {
    SwitchbladeDesktop *d = desktop_for(host);
    if (!d || !out_buf || out_cap == 0 || fmt > 4uLL || d->headless) return 0;
    @autoreleasepool {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        // An immediate Paste Recent must not send an older payload while
        // the newer pasteboard generation is waiting for its privacy check.
        if (fmt == 4) {
            NSInteger cc = pb.changeCount;
            if (cc == d->pb_last_change_count || d->pb_candidate.generation != cc ||
                d->pb_candidate.phase != HistoryHolding) return 0;
            out_buf[0] = '1';
            return 1;
        }
        if (pb.changeCount != d->pb_last_change_count) return 0;
        // Only retract the exact generation handed to history. A new secret
        // must never delete an unrelated earlier copy, even a pinned one.
        if (fmt == 3) {
            if (d->pb_history_change != pb.changeCount || !g2_pasteboard_has_concealed_marker(pb) ||
                d->pb_history_change != pb.changeCount) return 0;
            out_buf[0] = '1';
            return 1;
        }
        NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
        if (g2_pasteboard_has_concealed_marker(pb) || (front && ax_is_password_manager_bundle(front.bundleIdentifier))) return 0;
        if (fmt == 2) {
            if (d->pb_history_change != pb.changeCount || (!d->pb_history_files && !d->pb_history_fallback)) return 0;
            out_buf[0] = d->pb_history_files ? '1' : '2';
            return 1;
        }
        NSPasteboardType type = clip_rich_type(fmt);
        if ([pb availableTypeFromArray:@[type]] == nil) return 0;
        // stringForType: joins plain text across all items, while dataForType: returns only the
        // first item carrying this flavor: several items are joined item by item (clip_rich_join_items),
        // so one item's RTF or HTML is never paired with combined multi-item plain text.
        NSArray<NSPasteboardItem *> *items = pb.pasteboardItems;
        if (!items || items.count == 0) return 0;
        NSData *data = items.count == 1 ? [pb dataForType:type] : clip_rich_join_items(items, type, out_cap);
        if (pb.changeCount != d->pb_last_change_count) return 0;
        if (!data || data.length == 0 || (uint64_t)data.length > out_cap) return 0;
        memcpy(out_buf, data.bytes, data.length);
        return (uint64_t)data.length;
    }
}

static bool clip_rich_write_item(NSPasteboard *pb, NSString *text, const uint8_t *rtf, uint64_t rtf_len, const uint8_t *html, uint64_t html_len) {
    NSPasteboardItem *item = [[NSPasteboardItem alloc] init];
    if (![item setString:text forType:NSPasteboardTypeString]) return false;
    if (rtf && rtf_len > 0) [item setData:[NSData dataWithBytes:rtf length:(NSUInteger)rtf_len] forType:NSPasteboardTypeRTF];
    if (html && html_len > 0) [item setData:[NSData dataWithBytes:html length:(NSUInteger)html_len] forType:NSPasteboardTypeHTML];
    [pb clearContents];
    return [pb writeObjects:@[item]] ? true : false;
}

uint64_t switchblade_mac_write_clipboard_rich(uint64_t host, const uint8_t *text, uint64_t text_len, const uint8_t *rtf, uint64_t rtf_len, const uint8_t *html, uint64_t html_len) {
    SwitchbladeDesktop *d = desktop_for(host);
    if (!d || !text || text_len == 0 || d->headless) return 0;
    @autoreleasepool {
        NSString *str = g2_ns_from_utf8(text, text_len);
        if (!str || str.length == 0) return 0;
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        bool ok = clip_rich_write_item(pb, str, rtf, rtf_len, html, html_len);
        if (ok) switchblade_clip_mark_seen(d, pb.changeCount);
        return ok ? 1uLL : 0uLL;
    }
}

uint64_t switchblade_mac_ax_paste_back_rich(uint64_t host, const uint8_t *text, uint64_t text_len, const uint8_t *rtf, uint64_t rtf_len, const uint8_t *html, uint64_t html_len) {
    SwitchbladeDesktop *d = desktop_for(host);
    if (!d || !text || text_len == 0 || d->headless) return 0;
    @autoreleasepool {
        NSString *str = g2_ns_from_utf8(text, text_len);
        if (!str || str.length == 0) return 0;
        NSData *rtf_data = (rtf && rtf_len > 0) ? [NSData dataWithBytes:rtf length:(NSUInteger)rtf_len] : nil;
        NSData *html_data = (html && html_len > 0) ? [NSData dataWithBytes:html length:(NSUInteger)html_len] : nil;
        return desktop_run_paste_back_tx(host, d, true, 0uLL, ^bool(NSPasteboard *pb) {
            return clip_rich_write_item(pb, str, rtf_data.bytes, (uint64_t)rtf_data.length, html_data.bytes, (uint64_t)html_data.length);
        });
    }
}
