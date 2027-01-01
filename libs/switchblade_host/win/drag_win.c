// Outgoing OLE drags (DoDragDrop) of a file, folder or picture file (shell data object with CF_HDROP)
// and of copied text or a link (CF_UNICODETEXT). Esc in the drag lets go (IDropSource below).
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include "switchblade_abi.h"
#include "../../ui/ui_host_abi.h"

void *ui_win_hwnd_for_host(uint64_t host); // libs/ui/win/ui_win.h

// Kinds as in src/input/clip_drag.blood.
enum { DRAG_TEXT = 1, DRAG_LINK = 2, DRAG_PICTURE = 3, DRAG_FILE = 4, DRAG_FILES = 5 };
#define DRAG_WHAT_MAX (16u * 1024u * 1024u)

// BHID_DataObject, spelled here so the link does not depend on which uuid library ships it.
static const GUID kBhidDataObject = { 0xb8c0bd9f, 0xed24, 0x455c, { 0x83, 0xe6, 0xd5, 0x39, 0x0c, 0x4f, 0xe8, 0xc4 } };

static bool g_dragging = false;

typedef struct DropSource { IDropSource iface; LONG refs; } DropSource;

static HRESULT STDMETHODCALLTYPE ds_query(IDropSource *self, REFIID riid, void **out) {
    if (!out) return E_POINTER;
    if (IsEqualIID(riid, &IID_IUnknown) || IsEqualIID(riid, &IID_IDropSource)) {
        *out = self;
        IDropSource_AddRef(self);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE ds_add(IDropSource *self) { return (ULONG)InterlockedIncrement(&((DropSource *)self)->refs); }
static ULONG STDMETHODCALLTYPE ds_release(IDropSource *self) { return (ULONG)InterlockedDecrement(&((DropSource *)self)->refs); }
static HRESULT STDMETHODCALLTYPE ds_continue(IDropSource *self, BOOL esc, DWORD keys) {
    (void)self;
    if (esc) return DRAGDROP_S_CANCEL;
    if ((keys & MK_LBUTTON) == 0) return DRAGDROP_S_DROP;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ds_feedback(IDropSource *self, DWORD effect) { (void)self; (void)effect; return DRAGDROP_S_USEDEFAULTCURSORS; }

static IDropSourceVtbl kDropSourceVtbl = { ds_query, ds_add, ds_release, ds_continue, ds_feedback };

static WCHAR *drag_wide(const uint8_t *s, uint64_t n) {
    if (!s || n == 0u || n > DRAG_WHAT_MAX) return NULL;
    int wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)n, NULL, 0);
    if (wn <= 0) return NULL;
    WCHAR *w = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, ((size_t)wn + 1u) * sizeof(WCHAR));
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (const char *)s, (int)n, w, wn);
    w[wn] = 0;
    if ((size_t)lstrlenW(w) != (size_t)wn) { HeapFree(GetProcessHeap(), 0, w); return NULL; }
    return w;
}

static IDataObject *drag_file_object(const WCHAR *path) {
    DWORD attrs = GetFileAttributesW(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) return NULL;
    IShellItem *item = NULL;
    if (FAILED(SHCreateItemFromParsingName(path, NULL, &IID_IShellItem, (void **)&item)) || !item) return NULL;
    IDataObject *obj = NULL;
    HRESULT hr = IShellItem_BindToHandler(item, NULL, &kBhidDataObject, &IID_IDataObject, (void **)&obj);
    IShellItem_Release(item);
    return SUCCEEDED(hr) ? obj : NULL;
}

// Several existing files or folders, one path per line, as one CF_HDROP list.
static IDataObject *drag_files_object(WCHAR *lines) {
    size_t n = (size_t)lstrlenW(lines);
    // DROPFILES, then each path NUL-terminated, then one more NUL.
    size_t bytes = sizeof(DROPFILES) + (n + 2u) * sizeof(WCHAR);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    BYTE *base = mem ? (BYTE *)GlobalLock(mem) : NULL;
    if (!base) { if (mem) GlobalFree(mem); return NULL; }
    DROPFILES *df = (DROPFILES *)base;
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    WCHAR *out = (WCHAR *)(base + sizeof(DROPFILES));
    size_t at = 0u, count = 0u;
    bool ok = true;
    for (WCHAR *p = lines; ok && *p; ) {
        WCHAR *nl = wcschr(p, L'\n');
        if (nl) *nl = 0;
        if (*p) {
            ok = GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
            size_t len = (size_t)lstrlenW(p);
            memcpy(out + at, p, (len + 1u) * sizeof(WCHAR));
            at += len + 1u;
            count++;
        }
        if (!nl) break;
        p = nl + 1;
    }
    out[at] = 0;
    GlobalUnlock(mem);
    if (!ok || count == 0u) { GlobalFree(mem); return NULL; }
    IDataObject *obj = NULL;
    if (FAILED(SHCreateDataObject(NULL, 0, NULL, NULL, &IID_IDataObject, (void **)&obj)) || !obj) { GlobalFree(mem); return NULL; }
    FORMATETC fmt = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med = { 0 };
    med.tymed = TYMED_HGLOBAL;
    med.hGlobal = mem;
    if (FAILED(IDataObject_SetData(obj, &fmt, &med, TRUE))) { GlobalFree(mem); IDataObject_Release(obj); return NULL; }
    return obj;
}

static IDataObject *drag_text_object(const WCHAR *text) {
    IDataObject *obj = NULL;
    if (FAILED(SHCreateDataObject(NULL, 0, NULL, NULL, &IID_IDataObject, (void **)&obj)) || !obj) return NULL;
    size_t bytes = ((size_t)lstrlenW(text) + 1u) * sizeof(WCHAR);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    void *dst = mem ? GlobalLock(mem) : NULL;
    if (!dst) { if (mem) GlobalFree(mem); IDataObject_Release(obj); return NULL; }
    memcpy(dst, text, bytes);
    GlobalUnlock(mem);
    FORMATETC fmt = { CF_UNICODETEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med = { 0 };
    med.tymed = TYMED_HGLOBAL;
    med.hGlobal = mem;
    if (FAILED(IDataObject_SetData(obj, &fmt, &med, TRUE))) { GlobalFree(mem); IDataObject_Release(obj); return NULL; }
    return obj;
}

static uint64_t drag_start(uint64_t host, uint64_t kind, const uint8_t *what, uint64_t len) {
    if (host == 0u || g_dragging || kind < DRAG_TEXT || kind > DRAG_FILES) return 0u;
    HWND hwnd = (HWND)ui_win_hwnd_for_host(host);
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return 0u;
    if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0) return 0u;
    HRESULT ole = OleInitialize(NULL);
    if (FAILED(ole)) return 0u;
    WCHAR *w = drag_wide(what, len);
    IDataObject *obj = NULL;
    if (w) {
        if (kind == DRAG_TEXT || kind == DRAG_LINK) obj = drag_text_object(w);
        else if (kind == DRAG_FILES) obj = drag_files_object(w);
        else obj = drag_file_object(w);
    }
    if (w) HeapFree(GetProcessHeap(), 0, w);
    uint64_t ok = 0u;
    if (obj) {
        DropSource src = { { &kDropSourceVtbl }, 1 };
        DWORD effect = DROPEFFECT_NONE;
        if (GetCapture() == hwnd) ReleaseCapture();
        g_dragging = true;
        // Modal until the button is let go or Esc cancels.
        HRESULT hr = DoDragDrop(obj, &src.iface, DROPEFFECT_COPY | DROPEFFECT_LINK, &effect);
        g_dragging = false;
        IDataObject_Release(obj);
        ok = (hr == DRAGDROP_S_DROP || hr == DRAGDROP_S_CANCEL || hr == S_OK) ? 1u : 0u;
    }
    OleUninitialize();
    return ok;
}

uint64_t switchblade_mac_start_file_drag(uint64_t host, const uint8_t *path, uint64_t path_len) {
    return drag_start(host, DRAG_FILE, path, path_len);
}

uint64_t switchblade_mac_start_clip_drag(uint64_t host, uint64_t kind, const uint8_t *what, uint64_t what_len) {
    return drag_start(host, kind, what, what_len);
}
