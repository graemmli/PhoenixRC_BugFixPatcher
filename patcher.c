// Phoenix RC Bugfix Patcher
// Finds all Phoenix installations (uninstall entries + folder scan), installs /
// removes the fix DLL (X3DAudio1_7.dll) per installation and
// switches the single fixes on and off via PhoenixFix.ini next to the DLL.
// Simulator.exe and all other Phoenix files are never modified.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shlobj.h>
#include <wchar.h>
#include <stdio.h>
#include "version.h"

/* the fix DLL ships as a separate file next to the patcher (loaded at start) */
static unsigned char *dllblob;
static DWORD dllsize;
#define dllblob_end (dllblob + dllsize)

#define DLLNAME L"X3DAudio1_7.dll"
#define ININAME L"PhoenixFix.ini"
#define BAKNAME L"X3DAudio1_7.dll.orig"
#define WFIX(x) L"" x

enum { ST_NOTFOUND, ST_NONE, ST_CURRENT, ST_OLD, ST_FOREIGN };

typedef struct {
    wchar_t title[32];
    wchar_t dir[MAX_PATH];
    int found, v6, state;
    char instver[16];
    HWND hStatus, hFix1, hFix2, hFix3;
} Ver;

#define MAXVER 8
static Ver vers[MAXVER];
static int nvers;
static HFONT font, boldfont;
static HWND mainwnd;
static HINSTANCE hinst;

enum { ID_ADD = 100, ID_FIX1 = 110, ID_FIX2 = 130, ID_FIX3 = 150, ID_APPLY = 200, ID_CLOSE };

static void join(wchar_t *out, const wchar_t *dir, const wchar_t *name)
{
    swprintf(out, MAX_PATH, L"%ls\\%ls", dir, name);
}

static unsigned char *readfile(const wchar_t *path, DWORD *len)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    unsigned char *b = (n != INVALID_FILE_SIZE && n < 64u << 20) ? (unsigned char *)HeapAlloc(GetProcessHeap(), 0, n + 1) : NULL;
    if (b && (!ReadFile(f, b, n, &got, NULL) || got != n)) { HeapFree(GetProcessHeap(), 0, b); b = NULL; }
    CloseHandle(f);
    if (b) { b[n] = 0; *len = n; }
    return b;
}

static const unsigned char *findbytes(const unsigned char *h, DWORD hl, const char *needle, int nocase)
{
    size_t nl = strlen(needle);
    for (DWORD i = 0; i + nl <= hl; i++) {
        size_t k = 0;
        for (; k < nl; k++) {
            unsigned char a = h[i + k], b = (unsigned char)needle[k];
            if (nocase) { if (a >= 'a' && a <= 'z') a -= 32; if (b >= 'a' && b <= 'z') b -= 32; }
            if (a != b) break;
        }
        if (k == nl) return h + i;
    }
    return NULL;
}

/* PhoenixEmu (dongle emulator) active: the simulator was renamed to PhoenixRC.exe, the original launcher to updates.exe */
static int emu_active(const wchar_t *dir)
{
    wchar_t p[MAX_PATH];
    join(p, dir, L"Simulator.exe"); if (GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES) return 0;
    join(p, dir, L"updates.exe"); if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) return 0;
    join(p, dir, L"phnxdll.dll"); return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static void detect(Ver *v)
{
    wchar_t p[MAX_PATH];
    DWORD len;
    unsigned char *b;
    v->found = v->v6 = 0; v->state = ST_NOTFOUND; v->instver[0] = 0;
    join(p, v->dir, emu_active(v->dir) ? L"PhoenixRC.exe" : L"Simulator.exe");
    if (!(b = readfile(p, &len))) return;
    v->found = 1;
    v->v6 = findbytes(b, len, "DINPUT8.dll", 1) != NULL;   /* PhoenixRC 5 does not use DirectInput */
    HeapFree(GetProcessHeap(), 0, b);
    join(p, v->dir, DLLNAME);
    if (!(b = readfile(p, &len))) { v->state = ST_NONE; return; }
    if (len == (DWORD)(dllblob_end - dllblob) && !memcmp(b, dllblob, len)) v->state = ST_CURRENT;
    else if (findbytes(b, len, "PhoenixRC d3d9 fix", 0)) {
        const unsigned char *m = findbytes(b, len, "PHOENIXFIX-VERSION=", 0);
        if (m) lstrcpynA(v->instver, (const char *)m + 19, sizeof v->instver);
        /* same version number = same fix (builds are not bit-identical) */
        v->state = strcmp(v->instver, FIX_VERSION) ? ST_OLD : ST_CURRENT;
    } else v->state = ST_FOREIGN;
    HeapFree(GetProcessHeap(), 0, b);
}

static int ini_get(Ver *v, const wchar_t *key, int dflt)
{
    wchar_t p[MAX_PATH];
    join(p, v->dir, ININAME);
    return GetPrivateProfileIntW(L"Fixes", key, dflt, p) != 0;
}

/* ---- sound library (shared by all Phoenix versions: Documents\PhoenixRC\Settings\options.sim) ---- */
static HWND hSoundStatus, hSoundBtn, hSoundNote;
enum { ID_SOUND = 300 };
static const char sndkey[] = "options.default_soundLibrary = \"";

static int options_path(wchar_t *out)
{
    wchar_t docs[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, docs))) return 0;
    swprintf(out, MAX_PATH, L"%ls\\PhoenixRC\\Settings\\options.sim", docs);
    return 1;
}

/* current value into lib; 1 = found */
static int read_soundlib(char *lib, size_t n)
{
    wchar_t p[MAX_PATH]; DWORD len; unsigned char *b;
    lib[0] = 0;
    if (!options_path(p) || !(b = readfile(p, &len))) return 0;
    const unsigned char *v = findbytes(b, len, sndkey, 0);
    int ok = 0;
    if (v) {
        v += sizeof sndkey - 1;
        size_t k = 0;
        while (v + k < b + len && v[k] != '"' && k + 1 < n) { lib[k] = (char)v[k]; k++; }
        lib[k] = 0; ok = 1;
    }
    HeapFree(GetProcessHeap(), 0, b);
    return ok;
}

static int write_soundlib_openal(void)
{
    wchar_t p[MAX_PATH]; DWORD len; unsigned char *b;
    if (!options_path(p) || !(b = readfile(p, &len))) return 0;
    const unsigned char *v = findbytes(b, len, sndkey, 0);
    int ok = 0;
    if (v) {
        v += sizeof sndkey - 1;
        const unsigned char *e = v;
        while (e < b + len && *e != '"') e++;
        if (e < b + len) {
            HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (f != INVALID_HANDLE_VALUE) {
                DWORD w;
                ok = WriteFile(f, b, (DWORD)(v - b), &w, NULL) && WriteFile(f, "OpenAL", 6, &w, NULL)
                  && WriteFile(f, e, (DWORD)(b + len - e), &w, NULL);
                CloseHandle(f);
            }
        }
    } else ok = 1;   /* no entry: Phoenix uses its default, OpenAL */
    HeapFree(GetProcessHeap(), 0, b);
    return ok;
}

static int installed(Ver *v) { return v->state == ST_CURRENT || v->state == ST_OLD; }

static int any_forced(void)
{
    for (int i = 0; i < nvers; i++) if (installed(&vers[i]) && ini_get(&vers[i], L"ForceOpenAL", 0)) return 1;
    return 0;
}

static void refresh_sound(void)
{
    char lib[40]; wchar_t s[300];
    int forced = any_forced();
    if (!read_soundlib(lib, sizeof lib)) strcpy(lib, "OpenAL (default)");
    int xa = !_strnicmp(lib, "XAudio", 6);
    swprintf(s, 300, L"Current sound library: %hs%ls", lib,
             xa ? L"  \x2013 XAudio can crash Phoenix randomly" : L"");
    SetWindowTextW(hSoundStatus, s);
    SetWindowTextW(hSoundBtn, forced ? L"Allow XAudio again" : L"Use OpenAL sound");
    SetWindowTextW(hSoundNote, forced
        ? L"Active: XAudio is switched back to OpenAL at every Phoenix start."
        : L"Switches to OpenAL now and keeps it: if XAudio is selected again, it is switched back at the next Phoenix start (needs the fixes installed).");
}

static void sound_button(void)
{
    int forced = any_forced(), n = 0;
    for (int i = 0; i < nvers; i++) {
        wchar_t ini[MAX_PATH];
        if (!installed(&vers[i])) continue;
        join(ini, vers[i].dir, ININAME);
        if (WritePrivateProfileStringW(L"Fixes", L"ForceOpenAL", forced ? L"0" : L"1", ini)) n++;
        WritePrivateProfileStringW(NULL, NULL, NULL, ini);
    }
    if (!forced && !write_soundlib_openal())
        MessageBoxW(mainwnd, L"Could not change the sound setting (options.sim). Is Phoenix still running?",
                    WFIX(PATCHER_TITLE), MB_ICONWARNING);
    else if (!forced && !n)
        MessageBoxW(mainwnd, L"Switched to OpenAL. Install the fixes for a Phoenix version to keep it that way automatically.",
                    WFIX(PATCHER_TITLE), MB_ICONINFORMATION);
    refresh_sound();
}

static void refresh(Ver *v)
{
    wchar_t s[200];
    detect(v);
    int inst = v->state == ST_CURRENT || v->state == ST_OLD;
    switch (v->state) {
    case ST_NOTFOUND: wcscpy(s, L"Simulator.exe not found"); break;
    case ST_NONE:     wcscpy(s, L"No fixes installed"); break;
    case ST_CURRENT:  swprintf(s, 200, L"Fixes installed (version %ls)", WFIX(FIX_VERSION)); break;
    case ST_OLD:      swprintf(s, 200, L"Older version installed (%hs) \x2013 \x201c" L"Apply\x201d updates it to %ls",
                               v->instver[0] ? v->instver : "2.3 or older", WFIX(FIX_VERSION)); break;
    default:          wcscpy(s, L"Foreign X3DAudio1_7.dll in folder \x2013 it will be backed up when installing"); break;
    }
    SetWindowTextW(v->hStatus, s);
    EnableWindow(v->hFix1, v->found);
    EnableWindow(v->hFix2, v->found && v->v6);
    EnableWindow(v->hFix3, v->found);
    SendMessageW(v->hFix1, BM_SETCHECK, inst && ini_get(v, L"DeviceLostFix", 1) ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(v->hFix2, BM_SETCHECK, inst && v->v6 && ini_get(v, L"InputFix", 1) ? BST_CHECKED : BST_UNCHECKED, 0);
    /* new in 2.8: an older installation (no key in its ini) gets it ticked, "Apply" switches it on */
    SendMessageW(v->hFix3, BM_SETCHECK, inst && ini_get(v, L"SecurityFix", 1) ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(v->hFix2, v->found && !v->v6
        ? L"FPS drop in online mode \x2013 no fix for PhoenixRC 5 yet (different cause, not investigated)"
        : L"Fix FPS drop in online mode (controller polling)");
}

static int writefile(const wchar_t *path, const void *data, DWORD len)
{
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD w = 0;
    BOOL ok = WriteFile(f, data, len, &w, NULL) && w == len;
    CloseHandle(f);
    return ok;
}

/* returns NULL on success, else an error text */
static const wchar_t *apply(Ver *v)
{
    wchar_t dll[MAX_PATH], ini[MAX_PATH], bak[MAX_PATH];
    if (!v->found) return NULL;
    detect(v);
    join(dll, v->dir, DLLNAME); join(ini, v->dir, ININAME); join(bak, v->dir, BAKNAME);
    int f1 = SendMessageW(v->hFix1, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int f2 = v->v6 && SendMessageW(v->hFix2, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int f3 = SendMessageW(v->hFix3, BM_GETCHECK, 0, 0) == BST_CHECKED;
    int ours = v->state == ST_CURRENT || v->state == ST_OLD;
    int forced = any_forced();   /* sound setting is shared: a new install inherits it */

    if (!f1 && !f2 && !f3) {                       /* uninstall */
        if (ours) {
            if (!DeleteFileW(dll)) return L"Could not delete the fix DLL.";
            if (GetFileAttributesW(bak) != INVALID_FILE_ATTRIBUTES) MoveFileW(bak, dll);
        }
        DeleteFileW(ini);
        return NULL;
    }
    if (v->state == ST_FOREIGN && GetFileAttributesW(bak) == INVALID_FILE_ATTRIBUTES)
        if (!MoveFileW(dll, bak)) return L"Could not back up the existing X3DAudio1_7.dll.";
    if (v->state != ST_CURRENT && !writefile(dll, dllblob, (DWORD)(dllblob_end - dllblob)))
        return L"Could not write the fix DLL.";
    if (!WritePrivateProfileStringW(L"Fixes", L"DeviceLostFix", f1 ? L"1" : L"0", ini) ||
        !WritePrivateProfileStringW(L"Fixes", L"InputFix", f2 ? L"1" : L"0", ini) ||
        !WritePrivateProfileStringW(L"Fixes", L"SecurityFix", f3 ? L"1" : L"0", ini) ||
        !WritePrivateProfileStringW(L"Fixes", L"ForceOpenAL", forced ? L"1" : L"0", ini))
        return L"Could not write PhoenixFix.ini.";
    WritePrivateProfileStringW(NULL, NULL, NULL, ini);   /* flush */
    return NULL;
}

/* ---- finding Phoenix installations ---- */
static int is_phoenix_dir(const wchar_t *dir)
{
    wchar_t p[MAX_PATH];
    join(p, dir, L"Simulator.exe");
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES && !emu_active(dir)) return 0;
    join(p, dir, L"PhoenixRC.exe");
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static void add_install(const wchar_t *dir)
{
    wchar_t full[MAX_PATH];
    if (nvers >= MAXVER || !GetFullPathNameW(dir, MAX_PATH, full, NULL)) return;
    size_t n = wcslen(full);
    while (n > 3 && (full[n - 1] == L'\\' || full[n - 1] == L'/')) full[--n] = 0;
    for (int i = 0; i < nvers; i++) if (!_wcsicmp(vers[i].dir, full)) return;
    if (!is_phoenix_dir(full)) return;
    Ver *v = &vers[nvers++];
    ZeroMemory(v, sizeof *v);
    wcscpy(v->dir, full);
    detect(v);
    wcscpy(v->title, v->v6 ? L"PhoenixRC 6" : L"PhoenixRC 5");
}

static int skipdir(const wchar_t *name)
{
    static const wchar_t *skip[] = { L"Windows", L"Users", L"ProgramData", L"$Recycle.Bin", L"System Volume Information",
        L"Recovery", L"PerfLogs", L"$WinREAgent", L"Microsoft", L"WindowsApps", L"Common Files", L"node_modules", NULL };
    if (name[0] == L'.') return 1;
    for (int i = 0; skip[i]; i++) if (!_wcsicmp(name, skip[i])) return 1;
    return 0;
}

static void scan(const wchar_t *dir, int depth)
{
    if (is_phoenix_dir(dir)) { add_install(dir); return; }
    if (depth <= 0 || nvers >= MAXVER) return;
    wchar_t pat[MAX_PATH];
    swprintf(pat, MAX_PATH, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchLimitToDirectories, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (skipdir(fd.cFileName)) continue;
        wchar_t sub[MAX_PATH];
        if (swprintf(sub, MAX_PATH, L"%ls\\%ls", dir, fd.cFileName) < 0) continue;
        scan(sub, depth - 1);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void from_uninstall(HKEY root, const wchar_t *path, REGSAM view)
{
    HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | view, &k)) return;
    wchar_t sub[256];
    for (DWORD i = 0; ; i++) {
        DWORD sl = 256;
        if (RegEnumKeyExW(k, i, sub, &sl, NULL, NULL, NULL, NULL)) break;
        HKEY e;
        if (RegOpenKeyExW(k, sub, 0, KEY_READ | view, &e)) continue;
        wchar_t name[256] = L"", loc[MAX_PATH] = L"", icon[MAX_PATH] = L"";
        DWORD l1 = sizeof name, l2 = sizeof loc, l3 = sizeof icon;
        RegQueryValueExW(e, L"DisplayName", NULL, NULL, (BYTE *)name, &l1);
        RegQueryValueExW(e, L"InstallLocation", NULL, NULL, (BYTE *)loc, &l2);
        RegQueryValueExW(e, L"DisplayIcon", NULL, NULL, (BYTE *)icon, &l3);
        RegCloseKey(e);
        name[255] = 0; loc[MAX_PATH - 1] = 0; icon[MAX_PATH - 1] = 0;
        if (!wcsstr(name, L"Phoenix")) continue;
        if (loc[0]) add_install(loc);
        if (icon[0]) {                            /* "C:\...\PhoenixRC/PhoenixRC.exe" -> folder */
            wchar_t *q = icon; if (*q == L'"') q++;
            wchar_t *e1 = wcsrchr(q, L'\\'), *e2 = wcsrchr(q, L'/');
            wchar_t *cut = e1 > e2 ? e1 : e2;
            if (cut) { *cut = 0; add_install(q); }
        }
    }
    RegCloseKey(k);
}

static int cmpver(const void *a, const void *b)
{
    const Ver *x = (const Ver *)a, *y = (const Ver *)b;
    if (x->v6 != y->v6) return y->v6 - x->v6;          /* PhoenixRC 6 first */
    return _wcsicmp(x->dir, y->dir);
}

static void discover(void)
{
    static const wchar_t *un = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    from_uninstall(HKEY_LOCAL_MACHINE, un, KEY_WOW64_32KEY);
    from_uninstall(HKEY_LOCAL_MACHINE, un, KEY_WOW64_64KEY);
    from_uninstall(HKEY_CURRENT_USER, un, 0);
    wchar_t pf[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILESX86, NULL, 0, pf))) scan(pf, 2);
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILES, NULL, 0, pf))) scan(pf, 2);
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(drives & (1u << d))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + d), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        root[2] = 0;
        scan(root, 3);
    }
    qsort(vers, nvers, sizeof vers[0], cmpver);
}

static void build_ui(void);

static void add_folder(void)
{
    BROWSEINFOW bi = { 0 };
    wchar_t name[MAX_PATH];
    bi.hwndOwner = mainwnd; bi.pszDisplayName = name;
    bi.lpszTitle = L"Select the Phoenix folder (containing Simulator.exe and PhoenixRC.exe)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi);
    if (!id) return;
    if (SHGetPathFromIDListW(id, name)) {
        int before = nvers;
        if (!is_phoenix_dir(name))
            MessageBoxW(mainwnd, L"This folder does not contain a Phoenix installation (Simulator.exe and PhoenixRC.exe are missing).",
                        WFIX(PATCHER_TITLE), MB_ICONWARNING);
        else {
            add_install(name);
            if (nvers == before) MessageBoxW(mainwnd, L"This installation is already in the list.", WFIX(PATCHER_TITLE), MB_ICONINFORMATION);
            else build_ui();
        }
    }
    CoTaskMemFree(id);
}

static HWND mk(const wchar_t *cls, const wchar_t *txt, DWORD style, int x, int y, int w, int h, int id, HFONT f)
{
    HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, mainwnd, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
    return c;
}

static BOOL CALLBACK killchild(HWND c, LPARAM l) { (void)l; DestroyWindow(c); return TRUE; }

static void build_ui(void)
{
    EnumChildWindows(mainwnd, killchild, 0);
    int y = 12;
    mk(L"STATIC", L"Fixes bugs in the Phoenix RC simulator without modifying any Phoenix files. "
       L"Each fix can be switched on and off separately; switching everything off removes the patch completely. "
       L"Phoenix must be closed.", 0, 16, y, 600, 48, 0, font);
    y += 56;
    if (!nvers) {
        mk(L"STATIC", L"No Phoenix installation found. Please use \x201c" L"Add folder\x2026\x201d.",
           0, 16, y + 4, 600, 22, 0, boldfont);
        y += 40;
    }
    for (int i = 0; i < nvers; i++) {
        Ver *v = &vers[i];
        mk(L"BUTTON", v->title, BS_GROUPBOX, 10, y, 612, 154, 0, boldfont);
        mk(L"STATIC", v->dir, SS_PATHELLIPSIS, 24, y + 24, 584, 20, 0, font);
        v->hStatus = mk(L"STATIC", L"", 0, 24, y + 46, 584, 20, 0, font);
        v->hFix1 = mk(L"BUTTON", L"Fix graphics glitches after UAC / VMRC (ghost models, missing sticks)",
                      BS_AUTOCHECKBOX | WS_TABSTOP, 24, y + 72, 584, 22, ID_FIX1 + i, font);
        v->hFix2 = mk(L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP, 24, y + 98, 584, 22, ID_FIX2 + i, font);
        v->hFix3 = mk(L"BUTTON", L"Security fix (recommended)",
                      BS_AUTOCHECKBOX | WS_TABSTOP, 24, y + 124, 584, 22, ID_FIX3 + i, font);
        refresh(v);
        y += 166;
    }
    mk(L"BUTTON", L"Sound (all Phoenix versions)", BS_GROUPBOX, 10, y, 612, 104, 0, boldfont);
    hSoundStatus = mk(L"STATIC", L"", 0, 24, y + 24, 584, 20, 0, font);
    hSoundBtn = mk(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, 24, y + 50, 170, 30, ID_SOUND, font);
    hSoundNote = mk(L"STATIC", L"", 0, 206, y + 48, 404, 48, 0, font);
    refresh_sound();
    y += 116;
    mk(L"BUTTON", L"Add folder\x2026", BS_PUSHBUTTON | WS_TABSTOP, 10, y + 4, 150, 30, ID_ADD, font);
    HWND ap = mk(L"BUTTON", L"Apply", BS_DEFPUSHBUTTON | WS_TABSTOP, 402, y + 4, 105, 30, ID_APPLY, font);
    EnableWindow(ap, nvers > 0);
    mk(L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, 517, y + 4, 105, 30, ID_CLOSE, font);
    mk(L"STATIC", L"Version " WFIX(FIX_VERSION), 0, 172, y + 11, 200, 20, 0, font);
    RECT r = { 0, 0, 634, y + 46 };
    AdjustWindowRect(&r, (DWORD)GetWindowLongW(mainwnd, GWL_STYLE), FALSE);
    SetWindowPos(mainwnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER);
}

static LRESULT CALLBACK wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        mainwnd = w;
        build_ui();
        return 0;
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == ID_ADD) add_folder();
        else if (id == ID_SOUND) sound_button();
        else if (id == ID_CLOSE) DestroyWindow(w);
        else if (id == ID_APPLY) {
            wchar_t msg[2400] = L"";
            int err = 0;
            for (int i = 0; i < nvers; i++) {
                const wchar_t *e = apply(&vers[i]);
                if (e) {
                    wchar_t line[300];
                    swprintf(line, 300, L"%ls: %ls\n", vers[i].title, e);
                    wcscat(msg, line); err = 1;
                }
                refresh(&vers[i]);
            }
            refresh_sound();
            if (err) {
                wcscat(msg, L"\nIs Phoenix still running? Please close it and try again.");
                MessageBoxW(w, msg, WFIX(PATCHER_TITLE), MB_ICONWARNING);
            } else MessageBoxW(w, L"Done.", WFIX(PATCHER_TITLE), MB_ICONINFORMATION);
        }
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* dllpath: the fix DLL to install (NULL = next to this exe). The Phoenix RC aio Installer builds this file in
   with -DPATCHER_EMBED and calls bugfix_patcher_main() from its own elevated instance. */
static int patcher_run(HINSTANCE inst, PWSTR cmd, int show, const wchar_t *dllpath)
{
#ifndef PATCHER_EMBED
    /* writing to Program Files needs admin rights: restart elevated */
    if (!IsUserAnAdmin()) {
        wchar_t self[MAX_PATH];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        if ((INT_PTR)ShellExecuteW(NULL, L"runas", self, NULL, NULL, SW_SHOWNORMAL) <= 32)
            MessageBoxW(NULL, L"The patcher needs administrator rights because Phoenix is installed under \x201c" L"Program Files\x201d.",
                        WFIX(PATCHER_TITLE), MB_ICONWARNING);
        return 0;
    }
#endif
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SetProcessDPIAware();

    hinst = inst;
    {   /* load the fix DLL that ships next to this exe */
        wchar_t self[MAX_PATH], p[MAX_PATH];
        GetModuleFileNameW(NULL, self, MAX_PATH);
        wchar_t *sl = wcsrchr(self, L'\\');
        if (sl) *sl = 0;
        if (dllpath) lstrcpynW(p, dllpath, MAX_PATH); else join(p, self, DLLNAME);
        dllblob = readfile(p, &dllsize);
        char mark[40];
        sprintf(mark, "PHOENIXFIX-VERSION=%s", FIX_VERSION);
        if (!dllblob || !findbytes(dllblob, dllsize, mark, 0)) {
            MessageBoxW(NULL, L"X3DAudio1_7.dll (version " WFIX(FIX_VERSION) L") was not found next to the patcher.\n\n"
                        L"Please extract the whole ZIP file to a folder first and start the patcher from there.",
                        WFIX(PATCHER_TITLE), MB_ICONWARNING);
            return 0;
        }
    }
    HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    DWORD t0 = GetTickCount();
    discover();
    SetCursor(old);
    if (cmd && wcsstr(cmd, L"/list")) {            /* test mode: write what was found, no window */
        wchar_t out[MAX_PATH];
        GetTempPathW(MAX_PATH, out); wcscat(out, L"PhoenixBugfixPatcher_list.txt");
        FILE *f = _wfopen(out, L"w, ccs=UTF-8");
        if (f) {
            fwprintf(f, L"%d installations, search took %lu ms\n", nvers, GetTickCount() - t0);
            for (int i = 0; i < nvers; i++)
                fwprintf(f, L"%ls | %ls | state %d | installed version %hs\n", vers[i].title, vers[i].dir, vers[i].state, vers[i].instver);
            char lib[40];
            fwprintf(f, L"sound library: %hs, forced: %d\n", read_soundlib(lib, sizeof lib) ? lib : "(no entry)", any_forced());
            fclose(f);
        }
        return 0;
    }

    NONCLIENTMETRICSW ncm = { sizeof ncm };
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0);
    font = CreateFontIndirectW(&ncm.lfMessageFont);
    ncm.lfMessageFont.lfWeight = FW_BOLD;
    boldfont = CreateFontIndirectW(&ncm.lfMessageFont);

    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc; wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = L"PhoenixBugfixPatcher";
    RegisterClassW(&wc);
    RECT r = { 0, 0, 634, 300 };
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, st, FALSE);
    HWND w = CreateWindowW(wc.lpszClassName, WFIX(PATCHER_TITLE " by cpt sunday flyer"), st, CW_USEDEFAULT, CW_USEDEFAULT,
                           r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    ShowWindow(w, show);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (IsDialogMessageW(w, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}

#ifdef PATCHER_EMBED
int bugfix_patcher_main(HINSTANCE inst, const wchar_t *dllpath, PWSTR cmd, int show)
{
    return patcher_run(inst, cmd, show, dllpath);
}
#else
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev;
    return patcher_run(inst, cmd, show, NULL);
}
#endif
