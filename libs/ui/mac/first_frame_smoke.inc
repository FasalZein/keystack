// Budget the work before a full frame reaches the GPU. Once clipped or offscreen,
// an icon must need no atlas upload; a partly visible icon must still draw.
extern size_t ui_metal_test_stage_bytes(UiMetal *);
extern size_t ui_metal_test_icon_bytes(UiMetal *);

static bool icon_frame(UiMetal *m, IconRun *icons, uint32_t count, uint8_t *pixels, size_t bytes) {
    const uint8_t mark[] = "switchblade.mark";
    return ui_metal_render_frame(m, NULL, 0, NULL, 0, icons, count, NULL, 0,
                                 mark, sizeof(mark) - 1, NULL, 0, NULL, 0, NULL, 0,
                                 false, 0, true) > 0 && ui_metal_read_pixels(m, pixels, bytes) == bytes;
}

static IconRun mark_at(float x, float size) {
    IconRun icon = { .rect = { x, 0, size, size }, .byte_len = sizeof("switchblade.mark") - 1,
                     .kind = UI_ICON_SYMBOL, .rgba = {255, 255, 255, 255} };
    return icon;
}

static bool verify_visible_icons(void) {
    UiMetal *m = ui_metal_create(NULL, 128, 64, 1, true);
    if (!m) return false;
    uint8_t alone[128 * 64 * 4], mixed[sizeof(alone)];
    IconRun icons[] = { mark_at(-16, 48), mark_at(140, 64), mark_at(42, 40) };
    icons[2].clip = (blood_f32x4){ 0, 0, 30, 64 };
    bool ok = icon_frame(m, icons, 3, mixed, sizeof(mixed));
    size_t bytes = ui_metal_test_icon_bytes(m);
    printf("visible_icon_upload=%zu\n", bytes);
    ok = ok && bytes == 48 * 48 * 4 && icon_frame(m, icons, 1, alone, sizeof(alone)) &&
         !memcmp(mixed, alone, sizeof(mixed)) && ui_metal_test_icon_bytes(m) == 0;
    ui_metal_destroy(m);
    return ok;
}

// The last two marks straddle an atlas reset. No later frame is guaranteed:
// the first readback must already match the clean, repacked frame.
static bool verify_icon_exhaustion(void) {
    UiMetal *m = ui_metal_create(NULL, 256, 128, 1, true);
    if (!m) return false;
    uint8_t first[256 * 128 * 4], ref[sizeof(first)];
    IconRun icons[30];
    bool ok = true;
    for (unsigned i = 0; ok && i < 227;) {
        unsigned count = i < 210 ? 30 : i == 210 ? 15 : 2;
        for (unsigned j = 0; j < count; j++, i++) {
            icons[j] = mark_at(i == 0 ? 300 : i == 226 ? 128 : 0, 128);
            if (i >= 210 && i < 225) icons[j].rect[3] = 8;
            icons[j].size_milli = (uint16_t)(160 + i);
        }
        ok = icon_frame(m, icons, count, first, sizeof(first));
    }
    const char *proof = getenv("KS_ICON_EXHAUSTION_PNG");
    if (ok && proof && *proof) ok = ui_metal_save_png(m, proof);
    size_t uploaded = ui_metal_test_icon_bytes(m);
    ok = ok && icon_frame(m, icons, 2, ref, sizeof(ref)) && !memcmp(first, ref, sizeof(first));
    printf("icon_exhaustion=%s final_upload=%zu\n", ok ? "ok" : "failed", uploaded);
    ui_metal_destroy(m);
    return ok;
}

extern size_t ui_metal_test_icon_capacity(UiMetal *);

// Force growth in the middle of a frame. Sample both a previous-frame icon and
// the new icons; compare against the next frame, which has no uploads.
static bool verify_icon_growth(void) {
    UiMetal *m = ui_metal_create(NULL, 128, 64, 1, true);
    if (!m) return false;
    uint8_t before[128 * 64 * 4], grown[sizeof(before)], after[sizeof(before)];
    IconRun icons[31];
    icons[0] = mark_at(0, 48);
    for (unsigned i = 1; i < 31; ++i) {
        icons[i] = mark_at(64, 128);
        icons[i].size_milli = (uint16_t)(160 + i);
    }
    bool ok = icon_frame(m, icons, 1, before, sizeof(before));
    size_t cold = ui_metal_test_icon_capacity(m);
    ok = ok && icon_frame(m, icons, 31, grown, sizeof(grown));
    size_t bytes = ui_metal_test_icon_bytes(m);
    printf("icon_capacity=%zu grown=%zu uploaded=%zu\n", cold, ui_metal_test_icon_capacity(m), bytes);
    // Hiding can release all upload scratch without discarding resident icons.
    printf("stages_before_hide=%zu ", ui_metal_test_stage_bytes(m));
    ui_metal_trim_staging(m);
    printf("hidden=%zu\n", ui_metal_test_stage_bytes(m));
    ok = ok && cold <= 3 * 1024 * 1024 && bytes == 30 * 128 * 128 * 4 &&
         icon_frame(m, icons, 31, after, sizeof(after)) && !memcmp(grown, after, sizeof(grown)) &&
         ui_metal_test_icon_bytes(m) == 0 && ui_metal_test_stage_bytes(m) == 0;
    for (unsigned y = 0; ok && y < 64; ++y)
        ok = !memcmp(before + y * 512, grown + y * 512, 64 * 4);
    ui_metal_destroy(m);
    return ok;
}

// A width measurement and the first draw use one shaped line. Overwrite the
// caller's buffer between the two; compare to a fresh draw without measuring.
static bool verify_measured_label(void) {
    UiMetal *m = ui_metal_create(NULL, 240, 48, 1, true);
    if (!m) return false;
    const uint8_t original[] = "WWWiii Café 🙂";
    uint8_t buffer[sizeof(original)], first[240 * 48 * 4], ref[sizeof(first)];
    memcpy(buffer, original, sizeof(buffer));
    TextRun t = run(8, 4, 84, 40, 0, sizeof(buffer) - 1, 22, 0);
    bool ok = ui_metal_measure_text(m, buffer, t.byte_len, 22, 0, NULL, 0) > 84;
    memset(buffer, 'i', sizeof(buffer));
    ok = ok && label_pixels(m, &t, original, first, sizeof(first));
    uint64_t builds = ui_metal_test_label_builds(m);
    printf("remeasured_labels=%llu\n", (unsigned long long)builds);
    ui_metal_trim_staging(m);
    ok = ok && label_pixels(m, &t, original, ref, sizeof(ref)) &&
         memcmp(first, ref, sizeof(ref)) == 0 && ui_metal_test_stage_bytes(m) == 0;
    ui_metal_destroy(m);
    m = ui_metal_create(NULL, 240, 48, 1, true);
    if (!m) return false;
    ok = ok && label_pixels(m, &t, original, ref, sizeof(ref)) &&
         memcmp(first, ref, sizeof(ref)) == 0 && builds == 0;
    ui_metal_destroy(m);
    return ok;
}
