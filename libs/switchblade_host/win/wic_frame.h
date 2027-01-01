// Included after the WIC C macros. Both decoders use four bytes per pixel.
#pragma once
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static inline uint16_t sb_wic_read_orientation(IWICBitmapFrameDecode *frame) {
    // EXIF (JPEG app1, then TIFF IFD), then the XMP/photo property for formats without EXIF.
    static const wchar_t *const queries[] = {
        L"/app1/ifd/{ushort=274}",
        L"/ifd/{ushort=274}",
        L"System.Photo.Orientation",
    };
    IWICMetadataQueryReader *reader = NULL;
    uint16_t orient = 1u;
    if (SUCCEEDED(IWICBitmapFrameDecode_GetMetadataQueryReader(frame, &reader)) && reader) {
        for (size_t i = 0u; i < sizeof(queries) / sizeof(queries[0]); i++) {
            PROPVARIANT var;
            PropVariantInit(&var);
            bool found = SUCCEEDED(IWICMetadataQueryReader_GetMetadataByName(reader, queries[i], &var)) &&
                         var.vt == VT_UI2 && var.uiVal >= 1u && var.uiVal <= 8u;
            if (found) orient = var.uiVal;
            PropVariantClear(&var);
            if (found) break;
        }
        IWICMetadataQueryReader_Release(reader);
    }
    return orient;
}

// Caller handles identity and allocates sw * sh pixels for orientations 2..8.
static inline void sb_wic_orient_copy(const uint8_t *src, uint32_t sw, uint32_t sh, uint16_t orient,
                                      uint8_t *dst, uint32_t *ow, uint32_t *oh) {
    bool swap = orient >= 5u;
    uint32_t dw = swap ? sh : sw;
    uint32_t dh = swap ? sw : sh;
    for (uint32_t y = 0u; y < dh; y++) {
        for (uint32_t x = 0u; x < dw; x++) {
            uint32_t sx, sy;
            switch (orient) {
                case 2u: sx = sw - 1u - x; sy = y; break;
                case 3u: sx = sw - 1u - x; sy = sh - 1u - y; break;
                case 4u: sx = x; sy = sh - 1u - y; break;
                case 5u: sx = y; sy = x; break;
                case 6u: sx = y; sy = sh - 1u - x; break;
                case 7u: sx = sw - 1u - y; sy = sh - 1u - x; break;
                default: sx = sw - 1u - y; sy = x; break;
            }
            memcpy(dst + ((size_t)y * dw + x) * 4u, src + ((size_t)sy * sw + sx) * 4u, 4u);
        }
    }
    *ow = dw;
    *oh = dh;
}

static inline UINT sb_wic_pick_frame(IWICBitmapDecoder *dec, uint32_t target_dim) {
    GUID container;
    memset(&container, 0, sizeof(container));
    if (FAILED(IWICBitmapDecoder_GetContainerFormat(dec, &container)) ||
        !IsEqualGUID(&container, &GUID_ContainerFormatIco)) {
        return 0u;
    }
    UINT count = 0u;
    if (FAILED(IWICBitmapDecoder_GetFrameCount(dec, &count)) || count <= 1u) return 0u;
    if (count > 64u) count = 64u;
    UINT best_ge = UINT_MAX, best_ge_dim = UINT_MAX;
    UINT best_lt = 0u, best_lt_dim = 0u;
    uint32_t want = target_dim ? target_dim : 256u;
    for (UINT i = 0u; i < count; i++) {
        IWICBitmapFrameDecode *fr = NULL;
        if (FAILED(IWICBitmapDecoder_GetFrame(dec, i, &fr)) || !fr) continue;
        UINT fw = 0u, fh = 0u;
        if (SUCCEEDED(IWICBitmapFrameDecode_GetSize(fr, &fw, &fh)) && fw > 0u && fh > 0u) {
            UINT dim = fw > fh ? fw : fh;
            if (dim >= want) {
                if (dim < best_ge_dim) { best_ge_dim = dim; best_ge = i; }
            } else if (dim >= best_lt_dim) {
                best_lt_dim = dim;
                best_lt = i;
            }
        }
        IWICBitmapFrameDecode_Release(fr);
    }
    return best_ge != UINT_MAX ? best_ge : best_lt;
}
