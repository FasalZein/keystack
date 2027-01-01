// Portable WIC stand-ins: exercise the same selection and permutation code without COM.
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef unsigned UINT;
typedef int GUID;
typedef struct { unsigned vt; uint16_t uiVal; } PROPVARIANT;
typedef struct { PROPVARIANT tags[3]; unsigned queries; } IWICMetadataQueryReader;
typedef struct { UINT w, h; IWICMetadataQueryReader meta; } IWICBitmapFrameDecode;
typedef struct { GUID format; UINT count; IWICBitmapFrameDecode frames[65]; } IWICBitmapDecoder;
#define GUID_ContainerFormatIco 1
#define IsEqualGUID(a, b) (*(a) == GUID_ContainerFormatIco)
#define VT_UI2 18
#define SUCCEEDED(hr) ((hr) == 0)
#define FAILED(hr) ((hr) != 0)
#define PropVariantInit(v) memset(v, 0, sizeof *(v))
#define PropVariantClear(v) ((void)0)
#define IWICBitmapFrameDecode_GetMetadataQueryReader(f, r) (*(r) = &(f)->meta, 0)
#define IWICMetadataQueryReader_Release(r) ((void)0)
#define IWICBitmapDecoder_GetContainerFormat(d, g) (*(g) = (d)->format, 0)
#define IWICBitmapDecoder_GetFrameCount(d, n) (*(n) = (d)->count, 0)
#define IWICBitmapDecoder_GetFrame(d, i, f) (*(f) = &(d)->frames[i], 0)
#define IWICBitmapFrameDecode_GetSize(f, x, y) (*(x) = (f)->w, *(y) = (f)->h, 0)
#define IWICBitmapFrameDecode_Release(f) ((void)0)

static int IWICMetadataQueryReader_GetMetadataByName(IWICMetadataQueryReader *r,
                                                    const wchar_t *path, PROPVARIANT *v) {
    static const wchar_t *const want[] = { L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}", L"System.Photo.Orientation" };
    assert(r->queries < 3);
    assert(!wcscmp(path, want[r->queries]));
    *v = r->tags[r->queries++];
    return 0;
}

#include "../libs/switchblade_host/win/wic_frame.h"

int main(void) {
    const char *order[] = { NULL, "012345", "210543", "543210", "345012",
                            "031425", "304152", "524130", "251403" };
    uint8_t src[24];
    for (unsigned i = 0; i < sizeof src; ++i) src[i] = (uint8_t)i;
    for (uint16_t tag = 0; tag <= 9; ++tag) {
        IWICBitmapFrameDecode frame = { .meta.tags = {{VT_UI2, tag}, {VT_UI2, 1}} };
        uint16_t orient = sb_wic_read_orientation(&frame);
        assert(orient == (tag >= 1 && tag <= 8 ? tag : 1));
        assert(frame.meta.queries == (tag >= 1 && tag <= 8 ? 1 : 2));
        uint32_t w = 3, h = 2;
        uint8_t dst[24];
        if (orient != 1) sb_wic_orient_copy(src, w, h, orient, dst, &w, &h);
        else memcpy(dst, src, sizeof dst);
        assert(w == (orient >= 5 ? 2 : 3) && h == (orient >= 5 ? 3 : 2));
        for (unsigned i = 0; i < 6; ++i)
            assert(!memcmp(dst + 4 * i, src + 4 * (order[orient][i] - '0'), 4));
    }
    IWICBitmapFrameDecode fallback = { .meta.tags = {{0, 8}, {VT_UI2, 6}} };
    assert(sb_wic_read_orientation(&fallback) == 6);
    IWICBitmapFrameDecode xmp_only = { .meta.tags = {{0, 0}, {VT_UI2, 9}, {VT_UI2, 3}} };
    assert(sb_wic_read_orientation(&xmp_only) == 3 && xmp_only.meta.queries == 3);

    IWICBitmapDecoder ico = { .format = GUID_ContainerFormatIco, .count = 65 };
    ico.frames[1].h = ico.frames[1].w = 64;
    ico.frames[2].h = 32;
    ico.frames[2].w = 64;
    ico.frames[64].h = ico.frames[64].w = 128;
    assert(sb_wic_pick_frame(&ico, 64) == 1);
    assert(sb_wic_pick_frame(&ico, 128) == 2);
    ico.frames[63].h = ico.frames[63].w = 256;
    assert(sb_wic_pick_frame(&ico, 0) == 63);
    assert(sb_wic_pick_frame(&ico, 32) == 1);
    ico.format = 0;
    assert(sb_wic_pick_frame(&ico, 64) == 0);
    return 0;
}
