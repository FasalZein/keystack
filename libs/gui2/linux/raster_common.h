#pragma once
#include "gui2_linux.h"
#include <fontconfig/fontconfig.h>
#include <math.h>
#include <stdio.h>

static inline bool fc_find_indexed(const char *pat_str, char *out, size_t out_sz, int *index) {
    FcPattern *pat = FcNameParse((const FcChar8 *)pat_str);
    if (!pat) return false;
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    bool ok = false;
    if (m) {
        FcChar8 *file = NULL;
        if (FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch && file) {
            snprintf(out, out_sz, "%s", (const char *)file);
            int idx = 0;
            *index = FcPatternGetInteger(m, FC_INDEX, 0, &idx) == FcResultMatch && idx > 0 ? idx : 0;
            ok = true;
        }
        FcPatternDestroy(m);
    }
    FcPatternDestroy(pat);
    return ok;
}

static inline float srgb_to_linear(uint8_t c) {
    float x = (float)c / 255.0f;
    return (x <= 0.04045f) ? (x / 12.92f) : powf((x + 0.055f) / 1.055f, 2.4f);
}

static inline blood_f16x4 rgba8_to_p3_premul(const uint8_t rgba[4]) {
    float sr = srgb_to_linear(rgba[0]);
    float sg = srgb_to_linear(rgba[1]);
    float sb = srgb_to_linear(rgba[2]);
    float a  = (float)rgba[3] / 255.0f;
    // sRGB to Display P3 (D65), premultiplied before narrowing to half precision.
    float pr = 0.8224620f * sr + 0.1775380f * sg;
    float pg = 0.0331942f * sr + 0.9668058f * sg;
    float pb = 0.0170826f * sr + 0.0723974f * sg + 0.9105199f * sb;
    return (blood_f16x4){ (_Float16)(pr * a), (_Float16)(pg * a), (_Float16)(pb * a), (_Float16)a };
}
