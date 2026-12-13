// PhoenixRC d3d9 fix, loaded as dinput8.dll next to Simulator.exe
// (a proxy named d3d9.dll halved the frame rate even without doing anything:
//  two modules called d3d9.dll in the process confuse overlays/driver)
//
// Problem: a desktop switch (UAC prompt, new VMRC window, Ctrl+Alt+Del) makes a
// plain Direct3D 9 device "lost". Phoenix's own recovery after Reset() is
// faulty: parts of the scene disappear (sticks in the transmitter window,
// "ghost" models with only rotors left).
//
// Fix: the main device is created as a Direct3D 9Ex device, which is not lost
// on a desktop switch, so Phoenix never runs into its recovery code.
//   - D3DPOOL_MANAGED does not exist on 9Ex: managed textures/buffers are
//     created in D3DPOOL_DEFAULT with D3DUSAGE_DYNAMIC (stay lockable, DISCARD/
//     NOOVERWRITE stay valid; the app's WRITEONLY flag is kept so the driver
//     can place buffers in video memory - stripping it cost a lot of fps).
//   - d3dx9 refuses D3DPOOL_MANAGED when QueryInterface finds a 9Ex device, so
//     IDirect3DDevice9Ex is hidden for the main device.
//   - Present's "occluded" status is reported as S_OK.
// d3d9 rewrites the device vtable at runtime (state block recording), so the
// implementation functions are hot-patched instead of vtable slots.
// If anything fails, a normal D3D9 device is used (behaviour as without fix).
//
// Disable 9Ex without removing the DLL: create
//   %USERPROFILE%\Documents\PhoenixRC\d3d9proxy_noex.txt
// Log: %USERPROFILE%\Documents\PhoenixRC\d3d9proxy.log (rewritten each start)
#define COBJMACROS
#define CINTERFACE
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <initguid.h>
#include <d3d9.h>
#include <stdlib.h>
#define PSAPI_VERSION 2
#include <psapi.h>
#include <mmsystem.h>

#ifndef S_PRESENT_OCCLUDED
#define S_PRESENT_OCCLUDED      MAKE_HRESULT(0, 0x876, 0x878)
#define S_PRESENT_MODE_CHANGED  MAKE_HRESULT(0, 0x876, 0x877)
#endif

#include "version.h"
/* lets the patcher recognise this DLL and its version */
__attribute__((used)) const char fix_marker[] = "PHOENIXFIX-VERSION=" FIX_VERSION;

static HMODULE real;
static FILE *g_log;
static CRITICAL_SECTION logcs;

static void logmsg(const char *fmt, ...)
{
    if (!g_log) return;
    EnterCriticalSection(&logcs);
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&logcs);
}

static void load_real(void)
{
    if (real) return;
    char p[MAX_PATH];
    GetSystemDirectoryA(p, MAX_PATH);   /* SysWOW64 for a 32-bit process */
    strcat(p, "\\d3d9.dll");
    real = LoadLibraryA(p);
}
static FARPROC rp(const char *n) { load_real(); return real ? GetProcAddress(real, n) : NULL; }

/* ---- code patching ----
   Supported prologues:
     8B FF (mov edi,edi) preceded by 5 bytes 90/CC  -> classic hot patch
     6A xx B8 xx xx xx xx (push imm8; mov eax,imm32) -> 7 bytes moved to a trampoline
   Returns a pointer that calls the original function, or NULL. */
static void *hotpatch(void *f, void *hook, const char *name)
{
    unsigned char *p = (unsigned char *)f;
    DWORD old;
    if (!p) return NULL;
    /* already detoured by someone else (e.g. RivaTuner): chain behind it */
    if (p[0] == 0xE9) {
        unsigned char *t = p + 5 + *(LONG *)(p + 1);
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return NULL;
        *(LONG *)(p + 1) = (LONG)((unsigned char *)hook - (p + 5));
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        logmsg("%s already hooked, chained", name);
        return t;
    }
    if (p[0] == 0xEB && p[1] == 0xF9 && p[-5] == 0xE9) {
        unsigned char *t = p + *(LONG *)(p - 4);
        if (!VirtualProtect(p - 5, 5, PAGE_EXECUTE_READWRITE, &old)) return NULL;
        *(LONG *)(p - 4) = (LONG)((unsigned char *)hook - p);
        VirtualProtect(p - 5, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p - 5, 5);
        logmsg("%s already hotpatched, chained", name);
        return t;
    }
    if (p[0] == 0x6A && p[2] == 0xB8) {
        unsigned char *tr = (unsigned char *)VirtualAlloc(NULL, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!tr) return NULL;
        memcpy(tr, p, 7);
        tr[7] = 0xE9; *(LONG *)(tr + 8) = (LONG)((p + 7) - (tr + 12));
        if (!VirtualProtect(p, 7, PAGE_EXECUTE_READWRITE, &old)) return NULL;
        unsigned char j[7] = { 0xE9, 0, 0, 0, 0, 0x90, 0x90 };
        *(LONG *)(j + 1) = (LONG)((unsigned char *)hook - (p + 5));
        memcpy(p, j, 7);
        VirtualProtect(p, 7, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 7);
        return tr;
    }
    if (!(p[0] == 0x8B && p[1] == 0xFF)) {
        logmsg("cannot patch %s (%02x %02x %02x)", name, p[0], p[1], p[2]);
        return NULL;
    }
    for (int i = 1; i <= 5; i++)
        if (p[-i] != 0x90 && p[-i] != 0xCC) { logmsg("cannot patch %s (no padding)", name); return NULL; }
    if (!VirtualProtect(p - 5, 7, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    p[-5] = 0xE9;
    *(LONG *)(p - 4) = (LONG)((unsigned char *)hook - p);
    *(volatile WORD *)p = 0xF9EB;                   /* jmp short back to the jmp */
    VirtualProtect(p - 5, 7, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p - 5, 7);
    return p + 2;
}

static void patch_slot(void **slot, void *fn, void **orig)
{
    if (*slot == fn) return;
    DWORD old;
    VirtualProtect(slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &old);
    if (orig && !*orig) *orig = *slot;
    *slot = fn;
    VirtualProtect(slot, sizeof(void *), old, &old);
}

/* ---- device hooks (active for the main 9Ex device only) ---- */
static IDirect3DDevice9 *maindev;
/* profiler counters (only used when d3d9proxy_profile.txt exists) */
static int want_prof;
static volatile LONG pf_frames, pf_creates, pf_draws, pf_occluded;
static volatile LONGLONG pf_presentticks, pf_presentmax, pf_frametmax, pf_lastframe;
static int exmode;
static LONG nconv[5], nconvfail;

typedef HRESULT (WINAPI *CTex_t)(IDirect3DDevice9 *, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9 **, HANDLE *);
typedef HRESULT (WINAPI *CVol_t)(IDirect3DDevice9 *, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DVolumeTexture9 **, HANDLE *);
typedef HRESULT (WINAPI *CCube_t)(IDirect3DDevice9 *, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DCubeTexture9 **, HANDLE *);
typedef HRESULT (WINAPI *CVB_t)(IDirect3DDevice9 *, UINT, DWORD, DWORD, D3DPOOL, IDirect3DVertexBuffer9 **, HANDLE *);
typedef HRESULT (WINAPI *CIB_t)(IDirect3DDevice9 *, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9 **, HANDLE *);
typedef HRESULT (WINAPI *DQI_t)(IDirect3DDevice9 *, REFIID, void **);
typedef HRESULT (WINAPI *Present_t)(IDirect3DDevice9 *, const RECT *, const RECT *, HWND, const RGNDATA *);
static CTex_t oCTex; static CVol_t oCVol; static CCube_t oCCube; static CVB_t oCVB; static CIB_t oCIB;
static DQI_t oDQI; static Present_t oPresent;

#define ACTIVE(d) (exmode && (d) == maindev)
#define CONVFAIL(...) do { if (InterlockedIncrement(&nconvfail) <= 20) logmsg(__VA_ARGS__); } while (0)


/* ---- managed-pool emulation ("shadow" copies) ----
   A 9Ex device has no D3DPOOL_MANAGED. Making those resources DYNAMIC works but
   is slow: Phoenix locks some managed buffers several times per frame, and a
   lock on a GPU resource waits for the GPU (stutter, fps down from 300 to 80).
   Like the real managed pool, the app now writes into a system memory copy:
     buffers : shadow = malloc'd memory, real = DEFAULT|DYNAMIC|WRITEONLY,
               uploaded on Unlock with DISCARD (whole) or NOOVERWRITE (range)
     textures: shadow = SYSTEMMEM texture, real = static DEFAULT texture,
               uploaded on Unlock with UpdateSurface (asynchronous)
   The shadow hangs on the real resource as private data (D3DSPD_IUNKNOWN), so
   it is freed together with it. */
DEFINE_GUID(GUID_SHADOW, 0x7b1f6c2e, 0x51d3, 0x4a8e, 0x9c, 0x41, 0x2d, 0x6a, 0x0e, 0x77, 0x13, 0xb5);
DEFINE_GUID(GUID_LOCKINFO, 0x7b1f6c2f, 0x51d3, 0x4a8e, 0x9c, 0x41, 0x2d, 0x6a, 0x0e, 0x77, 0x13, 0xb5);

typedef struct BufShadow {
    const IUnknownVtbl *lpVtbl;
    LONG ref;
    UINT len;
    unsigned char *mem;
    UINT dlo, dhi;          /* dirty range since last upload */
    int dirty, allnoov, lockcnt;
} BufShadow;
static HRESULT WINAPI bs_qi(IUnknown *u, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown)) { *o = u; u->lpVtbl->AddRef(u); return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG WINAPI bs_addref(IUnknown *u) { return (ULONG)InterlockedIncrement(&((BufShadow *)u)->ref); }
static ULONG WINAPI bs_release(IUnknown *u)
{
    BufShadow *b = (BufShadow *)u;
    LONG r = InterlockedDecrement(&b->ref);
    if (!r) { free(b->mem); free(b); }
    return (ULONG)r;
}
static IUnknownVtbl bs_vtbl = { bs_qi, bs_addref, bs_release };

typedef struct { DWORD flags; RECT rc; int hasrc; } LockInfo;

typedef HRESULT (WINAPI *VBLock_t)(IDirect3DVertexBuffer9 *, UINT, UINT, void **, DWORD);
typedef HRESULT (WINAPI *VBUnlock_t)(IDirect3DVertexBuffer9 *);
typedef HRESULT (WINAPI *IBLock_t)(IDirect3DIndexBuffer9 *, UINT, UINT, void **, DWORD);
typedef HRESULT (WINAPI *IBUnlock_t)(IDirect3DIndexBuffer9 *);
typedef HRESULT (WINAPI *SLock_t)(IDirect3DSurface9 *, D3DLOCKED_RECT *, const RECT *, DWORD);
typedef HRESULT (WINAPI *SUnlock_t)(IDirect3DSurface9 *);
typedef HRESULT (WINAPI *TLock_t)(IDirect3DTexture9 *, UINT, D3DLOCKED_RECT *, const RECT *, DWORD);
typedef HRESULT (WINAPI *TUnlock_t)(IDirect3DTexture9 *, UINT);
typedef HRESULT (WINAPI *CLock_t)(IDirect3DCubeTexture9 *, D3DCUBEMAP_FACES, UINT, D3DLOCKED_RECT *, const RECT *, DWORD);
typedef HRESULT (WINAPI *CUnlock_t)(IDirect3DCubeTexture9 *, D3DCUBEMAP_FACES, UINT);
static VBLock_t oVBLock; static VBUnlock_t oVBUnlock; static IBLock_t oIBLock; static IBUnlock_t oIBUnlock;
static SLock_t oSLock; static SUnlock_t oSUnlock; static TLock_t oTLock; static TUnlock_t oTUnlock;
static CLock_t oCLock; static CUnlock_t oCUnlock;
static int shadow_buf, shadow_tex;    /* emulation available */
static LONG nupload, nuploadbytes;

/* resource private data helpers (Resource methods sit at the same vtable slots
   for buffers, surfaces and textures) */
static IUnknown *get_shadow(IDirect3DResource9 *r)
{
    IUnknown *u = NULL; DWORD sz = sizeof u;
    if (FAILED(IDirect3DResource9_GetPrivateData(r, &GUID_SHADOW, &u, &sz))) return NULL;
    return u;   /* AddRef'd */
}

/* -- buffers -- */
static HRESULT buf_lock(BufShadow *b, UINT off, UINT n, void **pp, DWORD fl)
{
    if (off > b->len) return D3DERR_INVALIDCALL;
    if (n == 0 || off + n > b->len) n = b->len - off;
    *pp = b->mem + off;
    if (!(fl & D3DLOCK_READONLY)) {
        if (!b->dirty) { b->dlo = off; b->dhi = off + n; b->allnoov = 1; b->dirty = 1; }
        else { if (off < b->dlo) b->dlo = off; if (off + n > b->dhi) b->dhi = off + n; }
        if (!(fl & D3DLOCK_NOOVERWRITE)) b->allnoov = 0;
    }
    b->lockcnt++;
    return D3D_OK;
}
typedef HRESULT (WINAPI *RawLock_t)(void *, UINT, UINT, void **, DWORD);
typedef HRESULT (WINAPI *RawUnlock_t)(void *);
static HRESULT buf_unlock(BufShadow *b, void *real, RawLock_t lk, RawUnlock_t ul)
{
    if (b->lockcnt > 0) b->lockcnt--;
    if (b->lockcnt || !b->dirty) return D3D_OK;
    void *p = NULL; HRESULT hr;
    if (b->allnoov) {
        UINT n = b->dhi - b->dlo;
        hr = lk(real, b->dlo, n, &p, D3DLOCK_NOOVERWRITE);
        if (SUCCEEDED(hr)) { memcpy(p, b->mem + b->dlo, n); ul(real); InterlockedExchangeAdd(&nuploadbytes, (LONG)n); }
    } else {
        hr = lk(real, 0, 0, &p, D3DLOCK_DISCARD);
        if (SUCCEEDED(hr)) { memcpy(p, b->mem, b->len); ul(real); InterlockedExchangeAdd(&nuploadbytes, (LONG)b->len); }
    }
    InterlockedIncrement(&nupload);
    b->dirty = 0;
    if (FAILED(hr)) CONVFAIL("buffer upload failed %08lx", hr);
    return D3D_OK;
}
static HRESULT WINAPI hVBLock(IDirect3DVertexBuffer9 *v, UINT off, UINT n, void **pp, DWORD fl)
{
    BufShadow *b = (BufShadow *)get_shadow((IDirect3DResource9 *)v);
    if (!b) return oVBLock(v, off, n, pp, fl);
    HRESULT hr = buf_lock(b, off, n, pp, fl);
    bs_release((IUnknown *)b);
    return hr;
}
static HRESULT WINAPI hVBUnlock(IDirect3DVertexBuffer9 *v)
{
    BufShadow *b = (BufShadow *)get_shadow((IDirect3DResource9 *)v);
    if (!b) return oVBUnlock(v);
    HRESULT hr = buf_unlock(b, v, (RawLock_t)oVBLock, (RawUnlock_t)oVBUnlock);
    bs_release((IUnknown *)b);
    return hr;
}
static HRESULT WINAPI hIBLock(IDirect3DIndexBuffer9 *v, UINT off, UINT n, void **pp, DWORD fl)
{
    BufShadow *b = (BufShadow *)get_shadow((IDirect3DResource9 *)v);
    if (!b) return oIBLock(v, off, n, pp, fl);
    HRESULT hr = buf_lock(b, off, n, pp, fl);
    bs_release((IUnknown *)b);
    return hr;
}
static HRESULT WINAPI hIBUnlock(IDirect3DIndexBuffer9 *v)
{
    BufShadow *b = (BufShadow *)get_shadow((IDirect3DResource9 *)v);
    if (!b) return oIBUnlock(v);
    HRESULT hr = buf_unlock(b, v, (RawLock_t)oIBLock, (RawUnlock_t)oIBUnlock);
    bs_release((IUnknown *)b);
    return hr;
}
static BufShadow *new_bufshadow(UINT len)
{
    BufShadow *b = (BufShadow *)calloc(1, sizeof *b);
    if (!b) return NULL;
    b->mem = (unsigned char *)calloc(1, len ? len : 1);
    if (!b->mem) { free(b); return NULL; }
    b->lpVtbl = &bs_vtbl; b->ref = 1; b->len = len;
    return b;
}

/* -- texture surfaces -- */
static HRESULT surf_lock(IDirect3DSurface9 *real, IDirect3DSurface9 *sh, D3DLOCKED_RECT *lr, const RECT *rc, DWORD fl)
{
    HRESULT hr = oSLock(sh, lr, rc, fl & ~(D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE | D3DLOCK_DONOTWAIT));
    if (SUCCEEDED(hr)) {
        LockInfo li; li.flags = fl; li.hasrc = rc != NULL; if (rc) li.rc = *rc; else SetRectEmpty(&li.rc);
        IDirect3DSurface9_SetPrivateData(real, &GUID_LOCKINFO, &li, sizeof li, 0);
    }
    return hr;
}
static HRESULT surf_unlock(IDirect3DSurface9 *real, IDirect3DSurface9 *sh)
{
    HRESULT hr = oSUnlock(sh);
    LockInfo li; DWORD sz = sizeof li;
    if (SUCCEEDED(IDirect3DSurface9_GetPrivateData(real, &GUID_LOCKINFO, &li, &sz)) && !(li.flags & D3DLOCK_READONLY)) {
        HRESULT h2;
        if (li.hasrc) { POINT pt = { li.rc.left, li.rc.top }; h2 = IDirect3DDevice9_UpdateSurface(maindev, sh, &li.rc, real, &pt); }
        else h2 = IDirect3DDevice9_UpdateSurface(maindev, sh, NULL, real, NULL);
        InterlockedIncrement(&nupload);
        if (FAILED(h2)) CONVFAIL("texture upload (UpdateSurface) failed %08lx", h2);
    }
    return hr;
}
static HRESULT WINAPI hSLock(IDirect3DSurface9 *s, D3DLOCKED_RECT *lr, const RECT *rc, DWORD fl)
{
    IDirect3DSurface9 *sh = (IDirect3DSurface9 *)get_shadow((IDirect3DResource9 *)s);
    if (!sh) return oSLock(s, lr, rc, fl);
    HRESULT hr = surf_lock(s, sh, lr, rc, fl);
    IDirect3DSurface9_Release(sh);
    return hr;
}
static HRESULT WINAPI hSUnlock(IDirect3DSurface9 *s)
{
    IDirect3DSurface9 *sh = (IDirect3DSurface9 *)get_shadow((IDirect3DResource9 *)s);
    if (!sh) return oSUnlock(s);
    HRESULT hr = surf_unlock(s, sh);
    IDirect3DSurface9_Release(sh);
    return hr;
}
static HRESULT WINAPI hTLock(IDirect3DTexture9 *t, UINT lv, D3DLOCKED_RECT *lr, const RECT *rc, DWORD fl)
{
    IUnknown *mark = get_shadow((IDirect3DResource9 *)t);
    if (!mark) return oTLock(t, lv, lr, rc, fl);
    IUnknown_Release(mark);
    IDirect3DSurface9 *s = NULL;
    HRESULT hr = IDirect3DTexture9_GetSurfaceLevel(t, lv, &s);
    if (FAILED(hr)) return hr;
    hr = hSLock(s, lr, rc, fl);
    IDirect3DSurface9_Release(s);
    return hr;
}
static HRESULT WINAPI hTUnlock(IDirect3DTexture9 *t, UINT lv)
{
    IUnknown *mark = get_shadow((IDirect3DResource9 *)t);
    if (!mark) return oTUnlock(t, lv);
    IUnknown_Release(mark);
    IDirect3DSurface9 *s = NULL;
    HRESULT hr = IDirect3DTexture9_GetSurfaceLevel(t, lv, &s);
    if (FAILED(hr)) return hr;
    hr = hSUnlock(s);
    IDirect3DSurface9_Release(s);
    return hr;
}
static HRESULT WINAPI hCLock(IDirect3DCubeTexture9 *t, D3DCUBEMAP_FACES f, UINT lv, D3DLOCKED_RECT *lr, const RECT *rc, DWORD fl)
{
    IUnknown *mark = get_shadow((IDirect3DResource9 *)t);
    if (!mark) return oCLock(t, f, lv, lr, rc, fl);
    IUnknown_Release(mark);
    IDirect3DSurface9 *s = NULL;
    HRESULT hr = IDirect3DCubeTexture9_GetCubeMapSurface(t, f, lv, &s);
    if (FAILED(hr)) return hr;
    hr = hSLock(s, lr, rc, fl);
    IDirect3DSurface9_Release(s);
    return hr;
}
static HRESULT WINAPI hCUnlock(IDirect3DCubeTexture9 *t, D3DCUBEMAP_FACES f, UINT lv)
{
    IUnknown *mark = get_shadow((IDirect3DResource9 *)t);
    if (!mark) return oCUnlock(t, f, lv);
    IUnknown_Release(mark);
    IDirect3DSurface9 *s = NULL;
    HRESULT hr = IDirect3DCubeTexture9_GetCubeMapSurface(t, f, lv, &s);
    if (FAILED(hr)) return hr;
    hr = hSUnlock(s);
    IDirect3DSurface9_Release(s);
    return hr;
}

/* attach SYSTEMMEM shadow surfaces to every level (and face) of a real texture */
static int attach_tex_shadow(IDirect3DTexture9 *real, IDirect3DTexture9 *sh)
{
    DWORD n = IDirect3DTexture9_GetLevelCount(real);
    if (n != IDirect3DTexture9_GetLevelCount(sh)) return 0;
    for (DWORD i = 0; i < n; i++) {
        IDirect3DSurface9 *a = NULL, *b = NULL;
        if (FAILED(IDirect3DTexture9_GetSurfaceLevel(real, i, &a))) return 0;
        if (FAILED(IDirect3DTexture9_GetSurfaceLevel(sh, i, &b))) { IDirect3DSurface9_Release(a); return 0; }
        IDirect3DSurface9_SetPrivateData(a, &GUID_SHADOW, b, sizeof b, D3DSPD_IUNKNOWN);
        IDirect3DSurface9_Release(a); IDirect3DSurface9_Release(b);
    }
    IDirect3DTexture9_SetPrivateData(real, &GUID_SHADOW, sh, sizeof sh, D3DSPD_IUNKNOWN);
    return 1;
}
static int attach_cube_shadow(IDirect3DCubeTexture9 *real, IDirect3DCubeTexture9 *sh)
{
    DWORD n = IDirect3DCubeTexture9_GetLevelCount(real);
    if (n != IDirect3DCubeTexture9_GetLevelCount(sh)) return 0;
    for (int f = 0; f < 6; f++)
        for (DWORD i = 0; i < n; i++) {
            IDirect3DSurface9 *a = NULL, *b = NULL;
            if (FAILED(IDirect3DCubeTexture9_GetCubeMapSurface(real, (D3DCUBEMAP_FACES)f, i, &a))) return 0;
            if (FAILED(IDirect3DCubeTexture9_GetCubeMapSurface(sh, (D3DCUBEMAP_FACES)f, i, &b))) { IDirect3DSurface9_Release(a); return 0; }
            IDirect3DSurface9_SetPrivateData(a, &GUID_SHADOW, b, sizeof b, D3DSPD_IUNKNOWN);
            IDirect3DSurface9_Release(a); IDirect3DSurface9_Release(b);
        }
    IDirect3DCubeTexture9_SetPrivateData(real, &GUID_SHADOW, sh, sizeof sh, D3DSPD_IUNKNOWN);
    return 1;
}

static HRESULT WINAPI hCTex(IDirect3DDevice9 *d, UINT w, UINT h, UINT lv, DWORD us, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9 **t, HANDLE *sh)
{
    if (ACTIVE(d)) InterlockedIncrement(&pf_creates);
    if (!ACTIVE(d) || pool != D3DPOOL_MANAGED) return oCTex(d, w, h, lv, us, f, pool, t, sh);
    InterlockedIncrement(&nconv[0]);
    HRESULT hr;
    if (shadow_tex && !(us & (D3DUSAGE_AUTOGENMIPMAP | D3DUSAGE_DYNAMIC))) {
        IDirect3DTexture9 *real = NULL, *shadow = NULL;
        hr = oCTex(d, w, h, lv, us, f, D3DPOOL_DEFAULT, &real, NULL);
        if (SUCCEEDED(hr)) {
            HRESULT h2 = oCTex(d, w, h, lv, 0, f, D3DPOOL_SYSTEMMEM, &shadow, NULL);
            int ok = SUCCEEDED(h2) && attach_tex_shadow(real, shadow);
            if (shadow) IDirect3DTexture9_Release(shadow);
            if (ok) { *t = real; return hr; }
            CONVFAIL("texture shadow %ux%u fmt%08lx failed %08lx, using dynamic", w, h, (DWORD)f, h2);
            IDirect3DTexture9_Release(real);
        }
    }
    hr = oCTex(d, w, h, lv, us | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, t, sh);
    if (FAILED(hr)) hr = oCTex(d, w, h, lv, (us & ~D3DUSAGE_AUTOGENMIPMAP) | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, t, sh);
    if (FAILED(hr)) CONVFAIL("managed texture %ux%u lv%u us%08lx fmt%08lx failed %08lx", w, h, lv, us, (DWORD)f, hr);
    return hr;
}
static HRESULT WINAPI hCVol(IDirect3DDevice9 *d, UINT w, UINT h, UINT dp, UINT lv, DWORD us, D3DFORMAT f, D3DPOOL pool, IDirect3DVolumeTexture9 **t, HANDLE *sh)
{
    if (ACTIVE(d)) InterlockedIncrement(&pf_creates);
    if (!ACTIVE(d) || pool != D3DPOOL_MANAGED) return oCVol(d, w, h, dp, lv, us, f, pool, t, sh);
    InterlockedIncrement(&nconv[1]);
    HRESULT hr = oCVol(d, w, h, dp, lv, us | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, t, sh);
    if (FAILED(hr)) CONVFAIL("managed volume texture failed %08lx", hr);
    return hr;
}
static HRESULT WINAPI hCCube(IDirect3DDevice9 *d, UINT e, UINT lv, DWORD us, D3DFORMAT f, D3DPOOL pool, IDirect3DCubeTexture9 **t, HANDLE *sh)
{
    if (ACTIVE(d)) InterlockedIncrement(&pf_creates);
    if (!ACTIVE(d) || pool != D3DPOOL_MANAGED) return oCCube(d, e, lv, us, f, pool, t, sh);
    InterlockedIncrement(&nconv[2]);
    HRESULT hr;
    if (shadow_tex && !(us & (D3DUSAGE_AUTOGENMIPMAP | D3DUSAGE_DYNAMIC))) {
        IDirect3DCubeTexture9 *real = NULL, *shadow = NULL;
        hr = oCCube(d, e, lv, us, f, D3DPOOL_DEFAULT, &real, NULL);
        if (SUCCEEDED(hr)) {
            HRESULT h2 = oCCube(d, e, lv, 0, f, D3DPOOL_SYSTEMMEM, &shadow, NULL);
            int ok = SUCCEEDED(h2) && attach_cube_shadow(real, shadow);
            if (shadow) IDirect3DCubeTexture9_Release(shadow);
            if (ok) { *t = real; return hr; }
            CONVFAIL("cube shadow %u fmt%08lx failed %08lx, using dynamic", e, (DWORD)f, h2);
            IDirect3DCubeTexture9_Release(real);
        }
    }
    hr = oCCube(d, e, lv, us | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, t, sh);
    if (FAILED(hr)) hr = oCCube(d, e, lv, (us & ~D3DUSAGE_AUTOGENMIPMAP) | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, t, sh);
    if (FAILED(hr)) CONVFAIL("managed cube texture %u lv%u us%08lx fmt%08lx failed %08lx", e, lv, us, (DWORD)f, hr);
    return hr;
}
static HRESULT WINAPI hCVB(IDirect3DDevice9 *d, UINT len, DWORD us, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9 **b, HANDLE *sh)
{
    if (ACTIVE(d)) InterlockedIncrement(&pf_creates);
    if (!ACTIVE(d) || pool != D3DPOOL_MANAGED) return oCVB(d, len, us, fvf, pool, b, sh);
    InterlockedIncrement(&nconv[3]);
    HRESULT hr;
    if (shadow_buf) {
        BufShadow *bs = new_bufshadow(len);
        hr = bs ? oCVB(d, len, us | D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, fvf, D3DPOOL_DEFAULT, b, sh) : E_OUTOFMEMORY;
        if (SUCCEEDED(hr)) {
            IDirect3DVertexBuffer9_SetPrivateData(*b, &GUID_SHADOW, bs, sizeof bs, D3DSPD_IUNKNOWN);
            bs_release((IUnknown *)bs);
            return hr;
        }
        if (bs) bs_release((IUnknown *)bs);
    }
    hr = oCVB(d, len, us | D3DUSAGE_DYNAMIC, fvf, D3DPOOL_DEFAULT, b, sh);
    if (FAILED(hr)) CONVFAIL("managed vertex buffer %u us%08lx failed %08lx", len, us, hr);
    return hr;
}
static HRESULT WINAPI hCIB(IDirect3DDevice9 *d, UINT len, DWORD us, D3DFORMAT f, D3DPOOL pool, IDirect3DIndexBuffer9 **b, HANDLE *sh)
{
    if (ACTIVE(d)) InterlockedIncrement(&pf_creates);
    if (!ACTIVE(d) || pool != D3DPOOL_MANAGED) return oCIB(d, len, us, f, pool, b, sh);
    InterlockedIncrement(&nconv[4]);
    HRESULT hr;
    if (shadow_buf) {
        BufShadow *bs = new_bufshadow(len);
        hr = bs ? oCIB(d, len, us | D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, f, D3DPOOL_DEFAULT, b, sh) : E_OUTOFMEMORY;
        if (SUCCEEDED(hr)) {
            IDirect3DIndexBuffer9_SetPrivateData(*b, &GUID_SHADOW, bs, sizeof bs, D3DSPD_IUNKNOWN);
            bs_release((IUnknown *)bs);
            return hr;
        }
        if (bs) bs_release((IUnknown *)bs);
    }
    hr = oCIB(d, len, us | D3DUSAGE_DYNAMIC, f, D3DPOOL_DEFAULT, b, sh);
    if (FAILED(hr)) CONVFAIL("managed index buffer %u us%08lx failed %08lx", len, us, hr);
    return hr;
}
static HRESULT WINAPI hDQI(IDirect3DDevice9 *d, REFIID r, void **o)
{
    if (ACTIVE(d) && IsEqualGUID(r, &IID_IDirect3DDevice9Ex)) { if (o) *o = NULL; return E_NOINTERFACE; }
    return oDQI(d, r, o);
}
/* ---- text statistics (profiler mode only) ----
   Counts ID3DXFont::DrawTextA/W calls of d3dx9_31 and d3dx9_43 to see which
   text is drawn how often. The font vtable is static in d3dx, so patching it
   once (via a throw-away font) covers all fonts, existing and future. */
typedef INT (WINAPI *DTA_t)(void *, void *, LPCSTR, INT, RECT *, DWORD, D3DCOLOR);
typedef INT (WINAPI *DTW_t)(void *, void *, LPCWSTR, INT, RECT *, DWORD, D3DCOLOR);
typedef HRESULT (WINAPI *D3DXCreateFontW_t)(IDirect3DDevice9 *, INT, UINT, UINT, UINT, BOOL, DWORD, DWORD, DWORD, DWORD, LPCWSTR, void **);
static struct { void **vt; DTA_t a; DTW_t w; } fvt[2];
static int fonts_hooked;
#define TMAX 1024
static struct { DWORD hash; LONG calls, chars; char sample[72]; } ttab[TMAX];
static int nttab;
static LONG t_calls, t_chars, t_calc;
static CRITICAL_SECTION tcs;
static void txt_count(const void *str, INT n, int wide, DWORD fmt)
{
    if (!str) return;
    int len = 0;
    if (wide) { const WCHAR *w = (const WCHAR *)str; while ((n < 0 || len < n) && w[len]) len++; }
    else { const char *c = (const char *)str; while ((n < 0 || len < n) && c[len]) len++; }
    DWORD h = 2166136261u ^ (fmt & 0x400);
    for (int i = 0; i < len; i++) { h ^= wide ? ((const WCHAR *)str)[i] : (unsigned char)((const char *)str)[i]; h *= 16777619u; }
    EnterCriticalSection(&tcs);
    t_calls++; t_chars += len; if (fmt & 0x400) t_calc++;
    int k;
    for (k = 0; k < nttab; k++) if (ttab[k].hash == h) break;
    if (k == nttab && nttab < TMAX) {
        nttab++; ttab[k].hash = h; ttab[k].calls = 0; ttab[k].chars = 0;
        int j = 0;
        if (fmt & 0x400) { memcpy(ttab[k].sample, "[measure] ", 10); j = 10; }
        for (int i = 0; i < len && j < 70; i++) {
            unsigned c = wide ? ((const WCHAR *)str)[i] : (unsigned char)((const char *)str)[i];
            ttab[k].sample[j++] = (c == '\n' || c == '\r') ? '|' : (c < 32 || c > 126) ? '?' : (char)c;
        }
        ttab[k].sample[j] = 0;
    }
    if (k < nttab) { ttab[k].calls++; ttab[k].chars += len; }
    LeaveCriticalSection(&tcs);
}
static int fidx(void *f) { void **vt = *(void ***)f; for (int i = 0; i < 2; i++) if (fvt[i].vt == vt) return i; return -1; }
static INT WINAPI hDTA(void *f, void *spr, LPCSTR s, INT n, RECT *rc, DWORD fmt, D3DCOLOR col)
{ int i = fidx(f); if (i < 0) return 0; txt_count(s, n, 0, fmt); return fvt[i].a(f, spr, s, n, rc, fmt, col); }
static INT WINAPI hDTW(void *f, void *spr, LPCWSTR s, INT n, RECT *rc, DWORD fmt, D3DCOLOR col)
{ int i = fidx(f); if (i < 0) return 0; txt_count(s, n, 1, fmt); return fvt[i].w(f, spr, s, n, rc, fmt, col); }
static void try_hook_fonts(IDirect3DDevice9 *dev)
{
    static const char *mods[2] = { "d3dx9_31.dll", "d3dx9_43.dll" };
    static DWORD lasttry;
    DWORD now = GetTickCount();
    if (now - lasttry < 1000) return;
    lasttry = now;
    int done = 0;
    for (int i = 0; i < 2; i++) {
        if (fvt[i].vt) { done++; continue; }
        HMODULE m = GetModuleHandleA(mods[i]);
        if (!m) continue;
        D3DXCreateFontW_t cf = (D3DXCreateFontW_t)GetProcAddress(m, "D3DXCreateFontW");
        void *font = NULL;
        if (!cf || FAILED(cf(dev, 12, 0, 400, 1, FALSE, DEFAULT_CHARSET, 0, 0, 0, L"Arial", &font)) || !font) continue;
        void **vt = *(void ***)font;
        fvt[i].a = (DTA_t)vt[14]; fvt[i].w = (DTW_t)vt[15]; fvt[i].vt = vt;
        patch_slot(&vt[14], (void *)hDTA, NULL);
        patch_slot(&vt[15], (void *)hDTW, NULL);
        ((ULONG (WINAPI *)(void *))vt[2])(font);
        logmsg("text statistics: %s fonts hooked", mods[i]);
        done++;
    }
    if (done == 2) fonts_hooked = 1;
}
static void txt_report(LONG frames)
{
    EnterCriticalSection(&tcs);
    logmsg("  text: %ld DrawText/frame (%ld measure-only), %ld chars/frame, %d different texts",
           frames ? t_calls / frames : 0L, frames ? t_calc / frames : 0L, frames ? t_chars / frames : 0L, nttab);
    for (int j = 0; j < 12; j++) {
        int b = -1;
        for (int i = 0; i < nttab; i++) if (ttab[i].chars > 0 && (b < 0 || ttab[i].chars > ttab[b].chars)) b = i;
        if (b < 0) break;
        logmsg("   %6.1f calls/frame %7.0f chars/frame  \"%s\"", frames ? (double)ttab[b].calls / frames : 0.0,
               frames ? (double)ttab[b].chars / frames : 0.0, ttab[b].sample);
        ttab[b].chars = -ttab[b].chars;
    }
    nttab = 0; t_calls = t_chars = t_calc = 0;
    LeaveCriticalSection(&tcs);
}

static HRESULT WINAPI hPresent(IDirect3DDevice9 *d, const RECT *a, const RECT *b, HWND w, const RGNDATA *r)
{
    LARGE_INTEGER t0, t1;
    if (want_prof) QueryPerformanceCounter(&t0);
    HRESULT hr = oPresent(d, a, b, w, r);
    if (want_prof && d == maindev) {
        if (!fonts_hooked) try_hook_fonts(d);
        QueryPerformanceCounter(&t1);
        LONGLONG dt = t1.QuadPart - t0.QuadPart;
        pf_presentticks += dt; if (dt > pf_presentmax) pf_presentmax = dt;
        if (pf_lastframe) { LONGLONG ft = t1.QuadPart - pf_lastframe; if (ft > pf_frametmax) pf_frametmax = ft; }
        pf_lastframe = t1.QuadPart;
        InterlockedIncrement(&pf_frames);
        if (hr == S_PRESENT_OCCLUDED || hr == S_PRESENT_MODE_CHANGED) InterlockedIncrement(&pf_occluded);
    }
    if (ACTIVE(d) && (hr == S_PRESENT_OCCLUDED || hr == S_PRESENT_MODE_CHANGED)) hr = D3D_OK;
    return hr;
}

static int hook_device(IDirect3DDevice9 *dev)
{
    IDirect3DDevice9Vtbl *v = (IDirect3DDevice9Vtbl *)dev->lpVtbl;
    if (!oCTex)    oCTex    = (CTex_t)hotpatch((void *)v->CreateTexture, (void *)hCTex, "CreateTexture");
    if (!oCVol)    oCVol    = (CVol_t)hotpatch((void *)v->CreateVolumeTexture, (void *)hCVol, "CreateVolumeTexture");
    if (!oCCube)   oCCube   = (CCube_t)hotpatch((void *)v->CreateCubeTexture, (void *)hCCube, "CreateCubeTexture");
    if (!oCVB)     oCVB     = (CVB_t)hotpatch((void *)v->CreateVertexBuffer, (void *)hCVB, "CreateVertexBuffer");
    if (!oCIB)     oCIB     = (CIB_t)hotpatch((void *)v->CreateIndexBuffer, (void *)hCIB, "CreateIndexBuffer");
    if (!oDQI)     oDQI     = (DQI_t)hotpatch((void *)v->QueryInterface, (void *)hDQI, "QueryInterface");
    if (!oPresent) oPresent = (Present_t)hotpatch((void *)v->Present, (void *)hPresent, "Present");
    return oCTex && oCVol && oCCube && oCVB && oCIB && oDQI && oPresent;
}


/* find the Lock/Unlock implementations via throw-away resources and patch them */
static void hook_resources(IDirect3DDevice9 *d)
{
    IDirect3DVertexBuffer9 *vb = NULL; IDirect3DIndexBuffer9 *ib = NULL;
    IDirect3DTexture9 *tx = NULL; IDirect3DCubeTexture9 *cb = NULL; IDirect3DSurface9 *sf = NULL;
    if (SUCCEEDED(oCVB(d, 64, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &vb, NULL))) {
        IDirect3DVertexBuffer9Vtbl *v = (IDirect3DVertexBuffer9Vtbl *)vb->lpVtbl;
        oVBLock = (VBLock_t)hotpatch((void *)v->Lock, (void *)hVBLock, "VB::Lock");
        oVBUnlock = oVBLock ? (VBUnlock_t)hotpatch((void *)v->Unlock, (void *)hVBUnlock, "VB::Unlock") : NULL;
        IDirect3DVertexBuffer9_Release(vb);
    }
    if (SUCCEEDED(oCIB(d, 64, D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL))) {
        IDirect3DIndexBuffer9Vtbl *v = (IDirect3DIndexBuffer9Vtbl *)ib->lpVtbl;
        oIBLock = (IBLock_t)hotpatch((void *)v->Lock, (void *)hIBLock, "IB::Lock");
        oIBUnlock = oIBLock ? (IBUnlock_t)hotpatch((void *)v->Unlock, (void *)hIBUnlock, "IB::Unlock") : NULL;
        IDirect3DIndexBuffer9_Release(ib);
    }
    if (SUCCEEDED(oCTex(d, 4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tx, NULL))) {
        IDirect3DTexture9Vtbl *v = (IDirect3DTexture9Vtbl *)tx->lpVtbl;
        oTLock = (TLock_t)hotpatch((void *)v->LockRect, (void *)hTLock, "Texture::LockRect");
        oTUnlock = oTLock ? (TUnlock_t)hotpatch((void *)v->UnlockRect, (void *)hTUnlock, "Texture::UnlockRect") : NULL;
        if (SUCCEEDED(IDirect3DTexture9_GetSurfaceLevel(tx, 0, &sf))) {
            IDirect3DSurface9Vtbl *sv = (IDirect3DSurface9Vtbl *)sf->lpVtbl;
            oSLock = (SLock_t)hotpatch((void *)sv->LockRect, (void *)hSLock, "Surface::LockRect");
            oSUnlock = oSLock ? (SUnlock_t)hotpatch((void *)sv->UnlockRect, (void *)hSUnlock, "Surface::UnlockRect") : NULL;
            IDirect3DSurface9_Release(sf);
        }
        IDirect3DTexture9_Release(tx);
    }
    if (SUCCEEDED(oCCube(d, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &cb, NULL))) {
        IDirect3DCubeTexture9Vtbl *v = (IDirect3DCubeTexture9Vtbl *)cb->lpVtbl;
        oCLock = (CLock_t)hotpatch((void *)v->LockRect, (void *)hCLock, "CubeTexture::LockRect");
        oCUnlock = oCLock ? (CUnlock_t)hotpatch((void *)v->UnlockRect, (void *)hCUnlock, "CubeTexture::UnlockRect") : NULL;
        IDirect3DCubeTexture9_Release(cb);
    }
    shadow_buf = oVBLock && oVBUnlock && oIBLock && oIBUnlock;
    shadow_tex = oSLock && oSUnlock && oTLock && oTUnlock && oCLock && oCUnlock;
    logmsg("managed emulation: buffers %s, textures %s", shadow_buf ? "shadow copy" : "dynamic (fallback)",
           shadow_tex ? "shadow copy" : "dynamic (fallback)");
}

/* ---- IDirect3D9::CreateDevice ---- */
typedef HRESULT (WINAPI *CreateDevice_t)(IDirect3D9 *, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *, IDirect3DDevice9 **);
static CreateDevice_t oCreateDevice;
static int want_ex = 1;


#ifdef FIX_PROFILER
/* ---- optional sampling profiler (d3d9proxy_profile.txt), development builds only ----
   Samples the render thread's instruction pointer about 500x/s. While the
   thread is suspended only GetThreadContext and plain memory reads happen;
   all lookups run after ResumeThread. Every 20 s one block goes to the log. */
typedef HRESULT (WINAPI *DIP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT (WINAPI *DP_t)(IDirect3DDevice9 *, D3DPRIMITIVETYPE, UINT, UINT);
static DIP_t oDIP; static DP_t oDP;
static HRESULT WINAPI hDIP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, INT bv, UINT mi, UINT nv, UINT si, UINT pc)
{ if (d == maindev) InterlockedIncrement(&pf_draws); return oDIP(d, t, bv, mi, nv, si, pc); }
static HRESULT WINAPI hDP(IDirect3DDevice9 *d, D3DPRIMITIVETYPE t, UINT sv, UINT pc)
{ if (d == maindev) InterlockedIncrement(&pf_draws); return oDP(d, t, sv, pc); }

#define PMAX 1024
typedef struct { char name[64]; LONG n; } PEntry;
static PEntry pmod[PMAX], pexe[PMAX];
static int npmod, npexe;
static HMODULE selfmod;
static void pcount(PEntry *t, int *nt, const char *name)
{
    for (int i = 0; i < *nt; i++) if (!strcmp(t[i].name, name)) { t[i].n++; return; }
    if (*nt < PMAX) { lstrcpynA(t[*nt].name, name, sizeof t[0].name); t[*nt].n = 1; (*nt)++; }
}
static void ptop(PEntry *t, int nt, LONG total, int k, const char *hdr)
{
    logmsg("  %s", hdr);
    for (int j = 0; j < k; j++) {
        int b = -1;
        for (int i = 0; i < nt; i++) if (t[i].n > 0 && (b < 0 || t[i].n > t[b].n)) b = i;
        if (b < 0) break;
        logmsg("   %5.1f%%  %s", total ? 100.0 * t[b].n / total : 0.0, t[b].name);
        t[b].n = -t[b].n;
    }
}
static HMODULE modof(DWORD a)
{
    HMODULE m = NULL;
    if (a < 0x10000) return NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(ULONG_PTR)a, &m);
    return m;
}
static void mname(HMODULE m, char *out, size_t n)
{
    char p[MAX_PATH];
    if (m == selfmod) { lstrcpynA(out, "FIX", (int)n); return; }
    if (!m || !GetModuleFileNameA(m, p, MAX_PATH)) { lstrcpynA(out, "?", (int)n); return; }
    const char *b = strrchr(p, 92); lstrcpynA(out, b ? b + 1 : p, (int)n);
}
static int sysmod(HMODULE m)
{
    static HMODULE s[6]; static int init;
    if (!init) {
        s[0] = GetModuleHandleA("ntdll.dll"); s[1] = GetModuleHandleA("kernelbase.dll");
        s[2] = GetModuleHandleA("kernel32.dll"); s[3] = GetModuleHandleA("win32u.dll");
        s[4] = GetModuleHandleA("user32.dll"); s[5] = GetModuleHandleA("gdi32.dll"); init = 1;
    }
    if (!m) return 1;
    for (int i = 0; i < 6; i++) if (m == s[i]) return 1;
    return 0;
}
static DWORD WINAPI profiler(LPVOID arg)
{
    DWORD tid = (DWORD)(ULONG_PTR)arg;
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!th) { logmsg("profiler: OpenThread failed"); return 0; }
    HMODULE exe = GetModuleHandleA(NULL);
    LARGE_INTEGER qf; QueryPerformanceFrequency(&qf);
    DWORD start = GetTickCount(), last = start;
    LONG total = 0;
    static DWORD stk[2048];
    timeBeginPeriod(1);
    for (;;) {
        Sleep(2);
        CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
        int nst = 0;
        if (SuspendThread(th) == (DWORD)-1) break;
        BOOL ok = GetThreadContext(th, &c);
        if (ok) {
            MEMORY_BASIC_INFORMATION mi;
            if (VirtualQuery((void *)(ULONG_PTR)c.Esp, &mi, sizeof mi) && mi.State == MEM_COMMIT) {
                DWORD avail = (DWORD)(((char *)mi.BaseAddress + mi.RegionSize) - (char *)(ULONG_PTR)c.Esp) / 4;
                nst = avail < 2048 ? (int)avail : 2048;
                memcpy(stk, (void *)(ULONG_PTR)c.Esp, nst * 4);
            }
        }
        ResumeThread(th);
        if (!ok) continue;
        char m[48], key[100];
        HMODULE hm = modof(c.Eip);
        mname(hm, m, sizeof m);
        /* first caller outside system dlls (= who waits / who called the API) */
        HMODULE cm = NULL; DWORD exeaddr = 0;
        if (hm == exe) exeaddr = c.Eip;
        for (int i = 0; i < nst && (!cm || !exeaddr); i++) {
            HMODULE t = modof(stk[i]);
            if (!t) continue;
            if (!cm && sysmod(hm) && !sysmod(t)) cm = t;
            if (!exeaddr && t == exe) exeaddr = stk[i];
        }
        if (sysmod(hm) && cm) { char c2[48]; mname(cm, c2, sizeof c2); snprintf(key, sizeof key, "%s <- %s", m, c2); }
        else snprintf(key, sizeof key, "%s", m);
        pcount(pmod, &npmod, key);
        if (exeaddr) {
            snprintf(key, sizeof key, "exe+%06lx", (unsigned long)(exeaddr - (DWORD)(ULONG_PTR)exe) & ~0x3FUL);
            pcount(pexe, &npexe, key);
        }
        total++;
        DWORD now = GetTickCount();
        if (now - last >= 20000) {
            double secs = (now - last) / 1000.0;
            LONG f = InterlockedExchange(&pf_frames, 0), dr = InterlockedExchange(&pf_draws, 0);
            LONG cr = InterlockedExchange(&pf_creates, 0), oc = InterlockedExchange(&pf_occluded, 0);
            LONGLONG pt = pf_presentticks, pm = pf_presentmax, fm = pf_frametmax;
            pf_presentticks = 0; pf_presentmax = 0; pf_frametmax = 0;
            PROCESS_MEMORY_COUNTERS_EX pmc; ZeroMemory(&pmc, sizeof pmc); pmc.cb = sizeof pmc;
            K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pmc, sizeof pmc);
            DWORD hc = 0; GetProcessHandleCount(GetCurrentProcess(), &hc);
            logmsg("=== t=%lus  %.0f fps (%.2f ms/frame, worst %.1f ms)  Present %.2f ms avg %.1f max  draws/frame %ld  creates %ld  occluded %ld  mem %lu MB  handles %lu",
                   (now - start) / 1000, f / secs, f ? secs * 1000.0 / f : 0.0, fm * 1000.0 / qf.QuadPart,
                   f ? pt * 1000.0 / qf.QuadPart / f : 0.0, pm * 1000.0 / qf.QuadPart,
                   f ? dr / f : 0L, cr, oc, (unsigned long)(pmc.PrivateUsage >> 20), hc);
            ptop(pmod, npmod, total, 14, "modules:");
            ptop(pexe, npexe, total, 10, "Simulator.exe (innermost exe frame):");
            txt_report(f);
            npmod = npexe = 0; total = 0; last = now;
        }
    }
    return 0;
}
static void start_profiler(IDirect3DDevice9 *dev)
{
    static int started;
    if (!want_prof || started) return;
    started = 1;
    IDirect3DDevice9Vtbl *v = (IDirect3DDevice9Vtbl *)dev->lpVtbl;
    oDIP = (DIP_t)hotpatch((void *)v->DrawIndexedPrimitive, (void *)hDIP, "DrawIndexedPrimitive");
    oDP = (DP_t)hotpatch((void *)v->DrawPrimitive, (void *)hDP, "DrawPrimitive");
    CreateThread(NULL, 0, profiler, (LPVOID)(ULONG_PTR)GetCurrentThreadId(), 0, NULL);
    logmsg("profiler on (render thread %lu), one block every 20 s", GetCurrentThreadId());
}
#else
/* release build: no profiler (suspending/reading another thread looks like spyware to AV heuristics) */
static HMODULE selfmod;
static void start_profiler(IDirect3DDevice9 *dev) { (void)dev; }
#endif

typedef IDirect3D9 *(WINAPI *D3DC9_t)(UINT);
static D3DC9_t oD3DC9;

static HRESULT WINAPI hCreateDevice(IDirect3D9 *d3d, UINT ad, D3DDEVTYPE type, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    HRESULT hr;
    /* Simulator.exe also creates 1x1 probe devices: leave those alone */
    if (want_ex && pp && out && pp->BackBufferWidth > 16) {
        IDirect3D9Ex *ex = NULL;
        if (SUCCEEDED(IDirect3D9_QueryInterface(d3d, &IID_IDirect3D9Ex, (void **)&ex)) && ex) {
            D3DDISPLAYMODEEX fm, *pfm = NULL;
            if (!pp->Windowed) {
                ZeroMemory(&fm, sizeof fm); fm.Size = sizeof fm;
                fm.Width = pp->BackBufferWidth; fm.Height = pp->BackBufferHeight;
                fm.RefreshRate = pp->FullScreen_RefreshRateInHz; fm.Format = pp->BackBufferFormat;
                fm.ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE; pfm = &fm;
            }
            IDirect3DDevice9Ex *dx = NULL;
            hr = IDirect3D9Ex_CreateDeviceEx(ex, ad, type, focus, flags, pp, pfm, &dx);
            IDirect3D9Ex_Release(ex);
            if (SUCCEEDED(hr) && dx) {
                IDirect3DDevice9 *dev = (IDirect3DDevice9 *)dx;
                if (hook_device(dev)) {
                    maindev = dev;
                    exmode = 1;
                    hook_resources(dev);
                    start_profiler(dev);
                    logmsg("D3D9Ex device %ux%u windowed=%d: active, no device loss on desktop switch",
                           pp->BackBufferWidth, pp->BackBufferHeight, pp->Windowed);
                    *out = dev;
                    return hr;
                }
                logmsg("hooks incomplete, using normal D3D9 device");
                IDirect3DDevice9Ex_Release(dx);
            } else {
                logmsg("CreateDeviceEx failed %08lx, using normal D3D9 device", hr);
            }
        }
    }
    if (want_ex && pp && pp->BackBufferWidth > 16 && oD3DC9) {
        /* d3d is a 9Ex object: its devices are 9Ex too (no MANAGED pool).
           Fall back to a device from a plain IDirect3D9 object. */
        static IDirect3D9 *plain;
        if (!plain) plain = oD3DC9(D3D_SDK_VERSION);
        if (plain) {
            CreateDevice_t cd = (CreateDevice_t)((IDirect3D9Vtbl *)plain->lpVtbl)->CreateDevice;
            if ((void *)cd == (void *)hCreateDevice) cd = oCreateDevice;
            hr = cd(plain, ad, type, focus, flags, pp, out);
            logmsg("plain D3D9 device %ux%u -> %08lx", pp->BackBufferWidth, pp->BackBufferHeight, hr);
            return hr;
        }
    }
    hr = oCreateDevice(d3d, ad, type, focus, flags, pp, out);
    if (pp && pp->BackBufferWidth > 16) logmsg("normal D3D9 device %ux%u -> %08lx", pp->BackBufferWidth, pp->BackBufferHeight, hr);
    return hr;
}


/* ---- Direct3DCreate9 replacement (Simulator.exe's import is redirected here) ---- */
typedef HRESULT (WINAPI *D3DC9Ex_t)(UINT, IDirect3D9Ex **);

static IDirect3D9 *WINAPI hDirect3DCreate9(UINT sdk)
{
    IDirect3D9 *d = NULL;
    D3DC9Ex_t cex = (D3DC9Ex_t)rp("Direct3DCreate9Ex");
    IDirect3D9Ex *ex = NULL;
    if (want_ex && cex && SUCCEEDED(cex(sdk, &ex)) && ex) d = (IDirect3D9 *)ex;
    if (!d) d = oD3DC9 ? oD3DC9(sdk) : NULL;
    /* the IDirect3D9 vtable lives in d3d9.dll and is not rewritten at runtime */
    if (d && want_ex) patch_slot((void **)&((IDirect3D9Vtbl *)d->lpVtbl)->CreateDevice, (void *)hCreateDevice, (void **)&oCreateDevice);
    return d;
}

/* redirect one of Simulator.exe's imports */
static int patch_import(const char *dll, const char *func, void *hook, void **orig)
{
    unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress) return 0;
    for (IMAGE_IMPORT_DESCRIPTOR *id = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); id->Name; id++) {
        if (lstrcmpiA((char *)(base + id->Name), dll) != 0) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + id->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const char *fn = (const char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name;
            if (!strcmp(fn, func)) {
                patch_slot((void **)&iat->u1.Function, hook, orig);
                return 1;
            }
        }
    }
    return 0;
}

/* ---- DirectInput: keep game controllers acquired ----
   Phoenix 6 calls Acquire / GetDeviceState / Unacquire for every controller
   in every frame. After a while (e.g. after changing the model) this costs the
   render thread ~20 % because DirectInput starts doing extra work per
   acquire. For game controllers Unacquire becomes a no-op and Acquire maps
   "already acquired" (S_FALSE) to DI_OK, which is all Phoenix checks for. */
typedef HRESULT (WINAPI *DI8Create_t)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
typedef HRESULT (WINAPI *DICreateDev_t)(void *, REFGUID, void **, void *);
typedef HRESULT (WINAPI *DIDevFn_t)(void *);
typedef HRESULT (WINAPI *DIGetCaps_t)(void *, void *);
static DI8Create_t oDI8Create;
static int want_input = 1;
static int want_openal;

/* ---- sound library: switch Phoenix to OpenAL before it reads its settings ----
   Phoenix stores the codec as  options.default_soundLibrary = "XAudio"  in
   Documents\PhoenixRC\Settings\options.sim (read at startup, written at exit).
   XAudio crashes randomly, so with ForceOpenAL=1 the value is reset on every start. */
static void documents_dir(char *out, DWORD n)
{
    HKEY k; char raw[MAX_PATH]; DWORD len = sizeof raw, type = 0;
    out[0] = 0;
    if (!RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders", 0, KEY_READ, &k)) {
        if (!RegQueryValueExA(k, "Personal", NULL, &type, (BYTE *)raw, &len) && (type == REG_SZ || type == REG_EXPAND_SZ)) {
            raw[sizeof raw - 1] = 0;
            if (!ExpandEnvironmentStringsA(raw, out, n) || !out[0]) out[0] = 0;
        }
        RegCloseKey(k);
    }
    if (!out[0]) {
        DWORD m = GetEnvironmentVariableA("USERPROFILE", out, n - 16);
        if (!m || m >= n - 16) { out[0] = 0; return; }
        strcat(out, "\\Documents");
    }
}
static void force_openal(void)
{
    static const char key[] = "options.default_soundLibrary = \"";
    char path[MAX_PATH + 64];
    documents_dir(path, MAX_PATH);
    if (!path[0]) { logmsg("sound: Documents folder not found"); return; }
    strcat(path, "\\PhoenixRC\\Settings\\options.sim");
    FILE *f = fopen(path, "rb");
    if (!f) { logmsg("sound: %s not found (Phoenix default is OpenAL)", path); return; }
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (len > 0 && len < (16 << 20)) ? (char *)malloc(len + 1) : NULL;
    if (!buf || fread(buf, 1, len, f) != (size_t)len) { fclose(f); free(buf); logmsg("sound: cannot read options.sim"); return; }
    fclose(f);
    buf[len] = 0;
    char *v = strstr(buf, key);
    if (!v) { free(buf); logmsg("sound: no sound library entry (Phoenix default is OpenAL)"); return; }
    v += sizeof key - 1;
    char *e = strchr(v, '"');
    if (!e || e - v > 32) { free(buf); return; }
    char old[40]; memcpy(old, v, e - v); old[e - v] = 0;
    /* only XAudio is replaced: "Disable sound" and DirectSound are the user's choice */
    if (_strnicmp(old, "XAudio", 6) != 0) { free(buf); logmsg("sound: \"%s\" set, left unchanged", old); return; }
    f = fopen(path, "wb");
    if (!f) { free(buf); logmsg("sound: cannot write options.sim"); return; }
    fwrite(buf, 1, v - buf, f);
    fputs("OpenAL", f);
    fwrite(e, 1, len - (e - buf), f);
    fclose(f);
    free(buf);
    logmsg("sound: %s -> OpenAL (options.sim)", old);
}
static volatile LONG di_acq, di_unacq, di_ndev;
#define DIVT 4
static struct { void **vt; DICreateDev_t create; DIDevFn_t acq, unacq; } divt[DIVT];
static void **ctlobj[64];   /* game-controller devices (identity only, no reference) */
static int nctl;
static CRITICAL_SECTION dics;

static int vtidx(void *obj)
{
    void **vt = *(void ***)obj;
    for (int i = 0; i < DIVT; i++) if (divt[i].vt == vt) return i;
    return -1;
}
static int is_ctl(void *dev)
{
    int r = 0;
    EnterCriticalSection(&dics);
    for (int i = 0; i < nctl; i++) if (ctlobj[i] == dev) { r = 1; break; }
    LeaveCriticalSection(&dics);
    return r;
}
static HRESULT WINAPI hDIAcquire(void *dev)
{
    int i = vtidx(dev);
    if (i < 0) return E_FAIL;
    HRESULT hr = divt[i].acq(dev);
    if (hr == S_FALSE && want_input && is_ctl(dev)) { InterlockedIncrement(&di_acq); hr = S_OK; }
    return hr;
}
static HRESULT WINAPI hDIUnacquire(void *dev)
{
    int i = vtidx(dev);
    if (i < 0) return E_FAIL;
    if (want_input && is_ctl(dev)) { InterlockedIncrement(&di_unacq); return S_OK; }
    return divt[i].unacq(dev);
}
static HRESULT WINAPI hDICreateDevice(void *di, REFGUID g, void **out, void *outer)
{
    int i = vtidx(di);
    if (i < 0) return E_FAIL;
    HRESULT hr = divt[i].create(di, g, out, outer);
    if (FAILED(hr) || !out || !*out) return hr;
    void *dev = *out;
    void **vt = *(void ***)dev;
    /* DIDEVCAPS: dwSize, dwFlags, dwDevType, ... (44 bytes) */
    DWORD caps[11] = { sizeof caps };
    DWORD type = 0;
    if (SUCCEEDED(((DIGetCaps_t)vt[3])(dev, caps))) type = caps[2] & 0xFF;
    /* DIDEVICEINSTANCEA: dwSize, guidInstance, guidProduct, dwDevType, tszInstanceName[260], ... */
    struct { DWORD size; GUID gi, gp; DWORD type; char inst[MAX_PATH]; char prod[MAX_PATH]; GUID ffd; WORD up, u; } info;
    ZeroMemory(&info, sizeof info); info.size = sizeof info;
    typedef HRESULT (WINAPI *GetInfo_t)(void *, void *);
    if (FAILED(((GetInfo_t)vt[15])(dev, &info))) strcpy(info.inst, "?");
    int ctl = type >= 0x14;   /* DI8DEVTYPE_JOYSTICK and up: game controllers */
    LONG n = InterlockedIncrement(&di_ndev);
    logmsg("DirectInput device #%ld: \"%s\" type %02lx%s", n, info.inst, type, ctl && want_input ? " -> kept acquired" : "");
    EnterCriticalSection(&dics);
    /* a freed controller's address may be reused by this new device */
    for (int k = 0; k < nctl; k++) if (ctlobj[k] == dev) { ctlobj[k] = ctlobj[--nctl]; break; }
    if (!ctl) { LeaveCriticalSection(&dics); return hr; }
    int found = -1;
    for (int k = 0; k < DIVT; k++) if (divt[k].vt == vt) found = k;
    if (found < 0) for (int k = 0; k < DIVT; k++) if (!divt[k].vt) {
        divt[k].vt = vt;
        divt[k].acq = (DIDevFn_t)vt[7]; divt[k].unacq = (DIDevFn_t)vt[8];
        patch_slot(&vt[7], (void *)hDIAcquire, NULL);
        patch_slot(&vt[8], (void *)hDIUnacquire, NULL);
        break;
    }
    if (nctl < 64) ctlobj[nctl++] = dev;
    else { memmove(ctlobj, ctlobj + 1, 63 * sizeof ctlobj[0]); ctlobj[63] = dev; }
    LeaveCriticalSection(&dics);
    return hr;
}
static HRESULT WINAPI hDI8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u)
{
    HRESULT hr = oDI8Create(h, v, r, o, u);
    logmsg("DirectInput8Create -> %08lx", hr);
    if (FAILED(hr) || !o || !*o) return hr;
    void **vt = *(void ***)*o;
    EnterCriticalSection(&dics);
    int have = 0;
    for (int k = 0; k < DIVT; k++) if (divt[k].vt == vt) have = 1;
    if (!have) for (int k = 0; k < DIVT; k++) if (!divt[k].vt) {
        divt[k].vt = vt; divt[k].create = (DICreateDev_t)vt[3];
        patch_slot(&vt[3], (void *)hDICreateDevice, NULL);
        break;
    }
    LeaveCriticalSection(&dics);
    return hr;
}

/* log every new thread with the module its start address belongs to */
typedef LONG (WINAPI *NtQIT_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);
static void log_thread_start(void)
{
    static NtQIT_t q;
    if (!q) q = (NtQIT_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    DWORD start = 0;
    if (!q || q(GetCurrentThread(), 9 /* ThreadQuerySetWin32StartAddress */, &start, sizeof start, NULL) != 0) return;
    HMODULE m = NULL; char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(ULONG_PTR)start, &m) && m)
        GetModuleFileNameA(m, path, MAX_PATH);
    const char *b = strrchr(path, 92);
    logmsg("thread %lu started: %s+%lx", GetCurrentThreadId(), b ? b + 1 : path, (unsigned long)(start - (DWORD)(ULONG_PTR)m));
}

#ifndef PROXY_X3DAUDIO
#define PROXY_NAME "dinput8.dll"
/* ---- dinput8.dll exports, forwarded to the system DirectInput ---- */
static HMODULE realdi;
static FARPROC dip(const char *n)
{
    if (!realdi) {
        char p[MAX_PATH];
        GetSystemDirectoryA(p, MAX_PATH);
        strcat(p, "\\dinput8.dll");
        realdi = LoadLibraryA(p);
    }
    return realdi ? GetProcAddress(realdi, n) : NULL;
}
#define FWD(ret, name, params, args, dflt) \
    __declspec(dllexport) ret WINAPI name params { \
        typedef ret (WINAPI *t) params; static t f; static int done; \
        if (!done) { f = (t)dip(#name); done = 1; } \
        if (f) return f args; return dflt; }

FWD(HRESULT, DirectInput8Create, (HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u), (h, v, r, o, u), E_FAIL)
FWD(HRESULT, DllCanUnloadNow, (void), (), S_FALSE)
FWD(HRESULT, DllGetClassObject, (REFCLSID c, REFIID r, LPVOID *o), (c, r, o), CLASS_E_CLASSNOTAVAILABLE)
FWD(HRESULT, DllRegisterServer, (void), (), E_FAIL)
FWD(HRESULT, DllUnregisterServer, (void), (), E_FAIL)
FWD(const void *, GetdfDIJoystick, (void), (), NULL)

#else
/* ---- X3DAudio1_7.dll exports (for PhoenixRC 5, which has no dinput8 import) ----
   Plain jumps to the system X3DAudio1_7.dll, so the calling convention does
   not matter. */
#define PROXY_NAME "X3DAudio1_7.dll"
void *p_X3DAudioInitialize, *p_X3DAudioCalculate;
__attribute__((naked)) void X3DAudioInitialize(void) { __asm__("jmp *_p_X3DAudioInitialize"); }
__attribute__((naked)) void X3DAudioCalculate(void) { __asm__("jmp *_p_X3DAudioCalculate"); }
static void load_x3daudio(void)
{
    char p[MAX_PATH];
    GetSystemDirectoryA(p, MAX_PATH);
    strcat(p, "\\X3DAudio1_7.dll");
    HMODULE m = LoadLibraryA(p);
    if (m) {
        p_X3DAudioInitialize = (void *)GetProcAddress(m, "X3DAudioInitialize");
        p_X3DAudioCalculate = (void *)GetProcAddress(m, "X3DAudioCalculate");
    }
    if (!p_X3DAudioInitialize || !p_X3DAudioCalculate) logmsg("system X3DAudio1_7.dll not found - 3D audio will crash");
}
#endif

/* ---- Security fix (2.8) ---- */
static int want_sec = 1;
#define GUARD_MAX 32
static char guard_lbl[GUARD_MAX][24];
static volatile LONG guard_cnt[GUARD_MAX];
static void guard_hit(int i)
{
    LONG c = InterlockedIncrement(&guard_cnt[i]);
    if (c <= 5) logmsg("security fix: blocked %s (call %ld)", guard_lbl[i], c);
}
/* stub a*8+k (the number in the name and the index in guard_stub[] must be the same) */
#define GB(a, k) static int __cdecl gb##a##_##k(void *L) { (void)L; guard_hit((a) * 8 + (k)); return 0; }
#define GB8(a) GB(a, 0) GB(a, 1) GB(a, 2) GB(a, 3) GB(a, 4) GB(a, 5) GB(a, 6) GB(a, 7)
GB8(0) GB8(1) GB8(2) GB8(3)
#define GR8(a) gb##a##_0, gb##a##_1, gb##a##_2, gb##a##_3, gb##a##_4, gb##a##_5, gb##a##_6, gb##a##_7
static int (__cdecl *guard_stub[GUARD_MAX])(void *) = { GR8(0), GR8(1), GR8(2), GR8(3) };

static BYTE *g_img; static DWORD g_imgsize, g_textlo, g_texthi;
static const char *guard_name(DWORD v)
{
    if (v < (DWORD)g_img || v >= (DWORD)g_img + g_imgsize - 32) return 0;
    const char *s = (const char *)v; int k = 0;
    for (; k < 32 && s[k]; k++)
        if (!((s[k] >= '0' && s[k] <= '9') || (s[k] >= 'a' && s[k] <= 'z') || (s[k] >= 'A' && s[k] <= 'Z') || s[k] == '_')) return 0;
    return (k > 0 && k < 32) ? s : 0;
}
static int guard_in(const char *nm, const char *const *list) { for (; *list; list++) if (!strcmp(nm, *list)) return 1; return 0; }

static void security_fix(void)
{
    static const char *const base_block[] = { "dofile", "loadfile", "loadstring", "require", "loadlib", 0 };
    static const char *const os_keep[] = { "clock", "date", "time", "difftime", "setlocale", 0 };
    g_img = (BYTE *)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_img + ((IMAGE_DOS_HEADER *)g_img)->e_lfanew);
    g_imgsize = nt->OptionalHeader.SizeOfImage;
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) { g_textlo = (DWORD)g_img + sec[i].VirtualAddress; g_texthi = g_textlo + sec[i].Misc.VirtualSize; break; }
    int tables = 0, n = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) continue;
        DWORD *p = (DWORD *)(g_img + sec[i].VirtualAddress), *end = p + sec[i].Misc.VirtualSize / 4 - 2;
        while (p < end) {
            DWORD *q = p; int rows = 0;
            while (q < end && guard_name(q[0]) && q[1] >= g_textlo && q[1] < g_texthi) { q += 2; rows++; }
            if (rows < 3 || q[0] || q[1]) { p++; continue; }
            const char *first = (const char *)p[0]; int kind = 0;
            if (!strcmp(first, "error")) kind = 1; else if (!strcmp(first, "input")) kind = 2; else if (!strcmp(first, "clock")) kind = 3;
            if (kind) {
                tables++;
                for (DWORD *e = p; e < q; e += 2) {
                    const char *nm = (const char *)e[0];
                    int block = kind == 1 ? guard_in(nm, base_block) : kind == 2 ? 1 : !guard_in(nm, os_keep);
                    if (!block || n >= GUARD_MAX) continue;
                    DWORD old;
                    if (!VirtualProtect(&e[1], 4, PAGE_READWRITE, &old)) { logmsg("security fix: cannot patch %s", nm); continue; }
                    snprintf(guard_lbl[n], sizeof guard_lbl[n], "%s%s", kind == 2 ? "io." : kind == 3 ? "os." : "", nm);
                    e[1] = (DWORD)guard_stub[n];
                    VirtualProtect(&e[1], 4, old, &old);
                    n++;
                }
            }
            p = q + 2;
        }
    }
    if (tables == 3) logmsg("security fix: on (%d)", n);
    else logmsg("security fix: incomplete (%d of 3, %d) - unknown Simulator.exe?", tables, n);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p)
{
    (void)p;
    if (r == DLL_PROCESS_ATTACH) {
        selfmod = h;
        InitializeCriticalSection(&logcs);
        InitializeCriticalSection(&dics);
        InitializeCriticalSection(&tcs);
        char dir[MAX_PATH], path[MAX_PATH];
        DWORD n = GetEnvironmentVariableA("USERPROFILE", dir, MAX_PATH - 64);
        if (n && n < MAX_PATH - 64) {
            strcat(dir, "\\Documents\\PhoenixRC\\");
            strcpy(path, dir); strcat(path, "d3d9proxy_noex.txt");
            want_ex = GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES;
            strcpy(path, dir); strcat(path, "d3d9proxy_profile.txt");
#ifdef FIX_PROFILER
            want_prof = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#endif
            strcpy(path, dir); strcat(path, "d3d9proxy_noinput.txt");
            want_input = GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES;
            strcpy(path, dir); strcat(path, "d3d9proxy.log");
            g_log = fopen(path, "w");
        }
        /* PhoenixFix.ini next to this DLL (written by the patcher) overrides the switch files */
        char ini[MAX_PATH]; int haveini = 0;
        if (GetModuleFileNameA(h, ini, MAX_PATH - 20)) {
            char *b = strrchr(ini, 92);
            if (b) { strcpy(b + 1, "PhoenixFix.ini"); haveini = GetFileAttributesA(ini) != INVALID_FILE_ATTRIBUTES; }
        }
        if (haveini) {
            want_ex = GetPrivateProfileIntA("Fixes", "DeviceLostFix", 1, ini) != 0;
            want_input = GetPrivateProfileIntA("Fixes", "InputFix", 1, ini) != 0;
            want_openal = GetPrivateProfileIntA("Fixes", "ForceOpenAL", 0, ini) != 0;
            want_sec = GetPrivateProfileIntA("Fixes", "SecurityFix", 1, ini) != 0;
        }
        char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
        logmsg("PhoenixRC d3d9 fix %s (%s) in %s", FIX_VERSION, PROXY_NAME, exe);
        logmsg("settings from %s: device-lost fix %s, input fix %s, force OpenAL %s, security fix %s", haveini ? "PhoenixFix.ini" : "defaults/switch files",
               want_ex ? "on" : "off", want_input ? "on" : "off", want_openal ? "on" : "off", want_sec ? "on" : "off");
        if (want_sec) security_fix();
        if (want_openal) force_openal();
#ifdef PROXY_X3DAUDIO
        load_x3daudio();
#endif
        if (want_ex) logmsg(patch_import("d3d9.dll", "Direct3DCreate9", (void *)hDirect3DCreate9, (void **)&oD3DC9) ? "Direct3DCreate9 import redirected" : "Direct3DCreate9 import NOT found - fix inactive");
        if (patch_import("DINPUT8.dll", "DirectInput8Create", (void *)hDI8Create, (void **)&oDI8Create))
            logmsg("DirectInput8Create import redirected");
    } else if (r == DLL_THREAD_ATTACH) {
        log_thread_start();
    } else if (r == DLL_PROCESS_DETACH) {
        if (di_ndev) logmsg("DirectInput: %ld devices created, %ld acquires answered as already acquired, %ld unacquires skipped", di_ndev, di_acq, di_unacq);
        if (exmode)
            logmsg("exit; managed->default: tex %ld vol %ld cube %ld vb %ld ib %ld, failures %ld, uploads %ld (%ld KB buffers)",
                   nconv[0], nconv[1], nconv[2], nconv[3], nconv[4], nconvfail, nupload, nuploadbytes / 1024);
        if (g_log) fclose(g_log);
    }
    return TRUE;
}
