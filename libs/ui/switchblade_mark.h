#pragma once

// The plain K of assets/app-icon/mark.svg, on a 24 pt grid with y down: four convex pieces.
// Draw with the caller's current fill, so the same outline serves the menu bar template and
// every icon atlas.
#include <stdint.h>

static const float SB_MARK_POINTS[][2] = {
    {1.500f, 4.313f}, {1.737f, 3.180f}, {2.323f, 2.323f}, {3.180f, 1.737f}, {4.193f, 1.502f}, {6.532f, 1.500f},
    {6.846f, 1.605f}, {7.043f, 1.948f}, {7.048f, 21.984f}, {6.940f, 22.298f}, {6.666f, 22.484f}, {4.313f, 22.500f},
    {3.180f, 22.263f}, {2.323f, 21.677f}, {1.737f, 20.820f}, {1.502f, 19.807f},
    {9.813f, 2.016f}, {9.919f, 1.702f}, {10.195f, 1.516f}, {19.688f, 1.500f}, {20.820f, 1.737f}, {21.677f, 2.323f},
    {22.066f, 2.862f}, {22.045f, 3.192f}, {21.825f, 3.443f}, {10.587f, 9.431f}, {10.261f, 9.497f}, {9.963f, 9.349f},
    {9.818f, 9.052f},
    {9.813f, 15.016f}, {9.919f, 14.702f}, {10.261f, 14.503f}, {10.587f, 14.569f}, {21.825f, 20.557f}, {22.045f, 20.808f},
    {22.045f, 21.202f}, {21.448f, 21.881f}, {20.531f, 22.371f}, {19.688f, 22.500f}, {10.329f, 22.500f}, {10.015f, 22.395f},
    {9.830f, 22.118f},
    {12.298f, 11.742f}, {12.485f, 11.552f}, {21.727f, 6.630f}, {22.052f, 6.565f}, {22.350f, 6.710f}, {22.495f, 7.008f},
    {22.500f, 16.924f}, {22.395f, 17.238f}, {22.052f, 17.435f}, {21.727f, 17.370f}, {12.485f, 12.448f}, {12.267f, 12.197f},
};
static const uint16_t SB_MARK_ENDS[4] = { 16, 29, 42, 54 };

#ifdef __APPLE__
static inline void switchblade_mark(CGContextRef ctx, CGFloat w, CGFloat h) {
    const CGFloat s = (w < h ? w : h) / 24.0;
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, (w - 24.0 * s) * 0.5, (h + 24.0 * s) * 0.5);
    CGContextScaleCTM(ctx, s, -s);
    CGContextBeginPath(ctx);
    for (uint32_t piece = 0u, i = 0u; piece < 4u; piece++) {
        CGContextMoveToPoint(ctx, SB_MARK_POINTS[i][0], SB_MARK_POINTS[i][1]);
        for (i++; i < SB_MARK_ENDS[piece]; i++) CGContextAddLineToPoint(ctx, SB_MARK_POINTS[i][0], SB_MARK_POINTS[i][1]);
        CGContextClosePath(ctx);
    }
    CGContextFillPath(ctx);
    CGContextRestoreGState(ctx);
}
#elif defined(_WIN32)
#include <math.h>
#include <stdbool.h>

// Straight RGBA, white over what is there, 4x4 samples per pixel.
static inline void switchblade_mark(uint8_t *dst_rgba, uint32_t w, uint32_t h) {
    if (!dst_rgba || w == 0u || h == 0u) return;
    const double s = 24.0 / (double)(w < h ? w : h);
    const double ox = ((double)w * s - 24.0) * 0.5, oy = ((double)h * s - 24.0) * 0.5;
    for (uint32_t y = 0u; y < h; y++) {
        for (uint32_t x = 0u; x < w; x++) {
            uint32_t hits = 0u;
            for (uint32_t k = 0u; k < 16u; k++) {
                double px = ((double)x + ((double)(k & 3u) + 0.5) * 0.25) * s - ox;
                double py = ((double)y + ((double)(k >> 2u) + 0.5) * 0.25) * s - oy;
                bool inside = false;
                for (uint32_t piece = 0u, start = 0u; piece < 4u && !inside; piece++) {
                    uint32_t end = SB_MARK_ENDS[piece];
                    for (uint32_t i = start, j = end - 1u; i < end; j = i++) {
                        double xi = SB_MARK_POINTS[i][0], yi = SB_MARK_POINTS[i][1];
                        double xj = SB_MARK_POINTS[j][0], yj = SB_MARK_POINTS[j][1];
                        if (((yi > py) != (yj > py)) && (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) inside = !inside;
                    }
                    start = end;
                }
                if (inside) hits++;
            }
            if (hits == 0u) continue;
            double a = (double)hits / 16.0;
            uint8_t *d = dst_rgba + ((size_t)y * w + x) * 4u;
            double da = (double)d[3] / 255.0;
            double oa = a + da * (1.0 - a);
            for (uint32_t c = 0u; c < 3u; c++) {
                double v = (255.0 * a + (double)d[c] * da * (1.0 - a)) / oa;
                d[c] = (uint8_t)(v > 255.0 ? 255.0 : floor(v + 0.5));
            }
            d[3] = (uint8_t)(oa >= 1.0 ? 255.0 : floor(oa * 255.0 + 0.5));
        }
    }
}
#else
static inline void switchblade_mark(cairo_t *ctx) {
    for (uint32_t piece = 0u, i = 0u; piece < 4u; piece++) {
        cairo_move_to(ctx, SB_MARK_POINTS[i][0], SB_MARK_POINTS[i][1]);
        for (i++; i < SB_MARK_ENDS[piece]; i++) cairo_line_to(ctx, SB_MARK_POINTS[i][0], SB_MARK_POINTS[i][1]);
        cairo_close_path(ctx);
    }
    cairo_fill(ctx);
}
#endif
