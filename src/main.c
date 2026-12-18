/* sniplite.exe: the background process (hotkeys, tray icon, capture overlay, pins, IPC),
 * plus the internal helper modes (--save-dialog, --settings, --shortcuts,
 * --update-check, --ocr, --quick-save, --record, --record-test, --uninstall), each its own
 * short-lived process. */
#include "common.h"
#include "config.h"
#include "draw.h"
#include "image.h"
#include "image_edit.h"
#include "install.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "ov_rot.h"
#include "pin.h"
#include "rec.h"
#include "settings.h"
#include "shot.h"
#include "update.h"
#include "resource.h"
#include "ov_layout.inc"
#include <dwmapi.h>
#include <emmintrin.h>
#include <oleacc.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#define WM_APP_TRAY (WM_APP + 2)
#define WM_APP_SETTINGS_DONE (WM_APP + 3)
#define WM_APP_ALSO_FAILED (WM_APP + 6)
#define WM_APP_SAVE_TOOLS (WM_APP + 35)
#define EXIT_PENDING (IPC_PENDING - IPC_BASE) /* cmd_run: the answer comes when the capture is over */
#define WM_APP_REC_DONE (WM_APP + 7) /* wParam 1: the helper could not be started; else lParam = RecDone* */
#define TIMER_MENU_CAPTURE 1
#define TIMER_UPDATE 2
#define TIMER_THEME 3 /* a theme that changed during a capture waits for its end */
#define TIMER_FRONT 4 /* the window in front, looked at again (front_check) */
#define UPDATE_FIRST_MS (60 * 1000)           /* first check a minute after start */
#define UPDATE_EVERY_MS (24 * 60 * 60 * 1000) /* then once a day */

typedef struct {
    UINT mod, vk;
    unsigned editor_action; /* matching built-in command, or zero */
    bool ok, registered, local;
    WCHAR text[40];
} Hotkey;

typedef struct {
    UINT mod[HK_COUNT], vk[HK_COUNT];
    bool set[HK_COUNT];
    int backend; /* 0 keep, 1 dxgi, 2 gdi */
} StartOpts;

static struct {
    HINSTANCE inst;
    HWND hwnd;
    Hotkey hk[HK_COUNT];
    Config cfg;          /* effective settings (ini, then command-line overrides) */
    bool tray_on;
    NOTIFYICONDATAW nid;
    HICON icon;
    UINT wm_taskbar;     /* "TaskbarCreated": Explorer restarted */
    HANDLE settings;     /* the preferences helper process while it is open */
    bool update_timer;   /* the daily update check is scheduled */
    WCHAR update_tag[32]; /* newer release already announced in a balloon */
    int asking; /* zero, a LEAVE_* source, or a different modal dialog */
    HWINEVENTHOOK watch[2]; /* the window in front changed (watch_apply) */
    HWND front;          /* that window, as last seen */
    int aside;           /* the hotkeys are released for it: 1 its program is listed, 2 it fills its screen */
    bool hk_disabled;    /* user paused all global hotkeys from the tray menu */
    bool hk_recording;   /* Settings needs the keys while recording a shortcut */
    HWND key_focus;      /* capture editor or pin that owns the keyboard */
    Binding scroll_key;  /* the scrolling capture owns Save even when the target page has focus */
    bool once;           /* opened for one capture: no hotkeys, no tray icon, and it quits when all is done (once_check) */
    volatile LONG helpers; /* files of also_save whose helper process is not started yet */
} D;

uint8_t ov_auto_copy;
extern uint8_t O[];                          /* the capture's state, laid out as ov_layout.inc says */
extern const uint32_t kPalLight[], kPalDark[]; /* the colors of the capture's bars (ov_base.S), by P_* */
extern const uint32_t *ui_pal;

void invalidate_capture_order(void);
static const signed char group_tools[][3] = {
    [TOOL_SHAPE] = {T_RECT, T_ELLIPSE, T_STAR}, [TOOL_STROKE] = {T_LINE, T_ARROW},
    [TOOL_BRUSH] = {T_PEN, T_MARKER},
};
static signed char session_tools[COUNTOF(group_tools)];
static unsigned dirty_tools;

static int tool_group_index(int id)
{
    if (id > 0)
        for (int i = 0; i < COUNTOF(group_tools); i++)
            if (id == group_tools[i][0] || id == group_tools[i][1] || id == group_tools[i][2])
                return i;
    return -1;
}

static void toolbar_set_pref(int field, int value)
{
    if (D.cfg.toolbar[field] != value) {
        D.cfg.toolbar[field] = value;
        dirty_tools |= 1u << field;
    }
}

static void toolbar_flush(void)
{
    if (dirty_tools && config_save_toolbar(D.cfg.toolbar, dirty_tools))
        dirty_tools = 0;
}

void toolbar_session_begin(void)
{
    for (int i = 0; i < COUNTOF(group_tools); i++) {
        int index = D.cfg.remember_tools ? D.cfg.toolbar[i] : 0;
        session_tools[i] = group_tools[i][index];
    }
    *(int *)(O + OV_LINE_STYLE) = D.cfg.toolbar[TOOL_LINE_PATTERN];
    *(int *)(O + OV_ARROW_STYLE) = D.cfg.toolbar[TOOL_ARROW_PATTERN] * 2 + D.cfg.toolbar[TOOL_ARROW_HEAD];
    *(int *)(O + OV_TEXT_STYLE) =
        (D.cfg.toolbar[TOOL_TEXT_BOLD] ? TEXT_BOLD : 0) |
        (D.cfg.toolbar[TOOL_TEXT_ITALIC] ? TEXT_ITALIC : 0) |
        (D.cfg.toolbar[TOOL_TEXT_SHADOW] ? TEXT_SHADOW : 0);
    invalidate_capture_order();
}

void toolbar_remember(int id)
{
    int i = tool_group_index(id);
    if (i < 0 || session_tools[i] == id)
        return;
    session_tools[i] = (signed char)id;
    if (D.cfg.remember_tools)
        toolbar_set_pref(i, id == group_tools[i][0] ? 0 : id == group_tools[i][1] ? 1 : 2);
    invalidate_capture_order();
}

void toolbar_remember_styles(void)
{
    int arrow = *(const int *)(O + OV_ARROW_STYLE);
    int text = *(const int *)(O + OV_TEXT_STYLE);
    toolbar_set_pref(TOOL_LINE_PATTERN, *(const int *)(O + OV_LINE_STYLE));
    toolbar_set_pref(TOOL_ARROW_HEAD, arrow & 1);
    toolbar_set_pref(TOOL_ARROW_PATTERN, arrow >> 1);
    toolbar_set_pref(TOOL_TEXT_BOLD, (text & TEXT_BOLD) != 0);
    toolbar_set_pref(TOOL_TEXT_ITALIC, (text & TEXT_ITALIC) != 0);
    toolbar_set_pref(TOOL_TEXT_SHADOW, (text & TEXT_SHADOW) != 0);
}

/* ---- hotkeys --------------------------------------------------------------------- */

static unsigned find_binding(const Config *c, UINT key, UINT mods)
{
    if (!key)
        return 0;
    for (int i = 0; i < BK_COUNT; i++)
        if (c->builtin[i].vk == key && c->builtin[i].mod == mods)
            return i + 1;
    if (key == 'Z' && mods == (MOD_CONTROL | MOD_SHIFT) && c->builtin[BK_REDO].vk == 'Y' &&
        c->builtin[BK_REDO].mod == MOD_CONTROL)
        return BK_REDO + 1;
    return 0;
}

static bool hotkey_is_local(const Hotkey *k)
{
    if (k->vk && k->vk == D.scroll_key.vk && k->mod == D.scroll_key.mod)
        return true;
    if (!D.key_focus || !k->editor_action)
        return false;
    if (D.key_focus == *(HWND *)(O + OV_HWND))
        return !O[OV_PICKER] || k->editor_action == BK_COLOR + 1;
    return k->editor_action == BK_COPY + 1 || k->editor_action == BK_SAVE + 1;
}

static void hotkey_release(int id)
{
    Hotkey *k = &D.hk[id];
    if (k->registered) {
        UnregisterHotKey(D.hwnd, id);
        k->registered = false;
    }
}

static void hotkey_apply(int id, UINT mod, UINT vk)
{
    Hotkey *k = &D.hk[id];
    if (k->mod != mod || k->vk != vk || !k->text[0]) {
        hotkey_release(id);
        k->mod = mod;
        k->vk = vk;
        hotkey_format(mod, vk, k->text);
    }
    /* the two for text only while there is a module to read it: without one they would take keys for nothing.
     * None while they step aside for the program in front: its own keys reach it. */
    k->local = hotkey_is_local(k);
    bool active = vk && ((id != HK_OCR && id != HK_OCRCOPY) || ocr_there) &&
                  !D.aside && !D.hk_disabled && !D.hk_recording && !k->local;
    if (!active)
        hotkey_release(id);
    else if (!k->registered)
        k->registered = RegisterHotKey(D.hwnd, id, mod | MOD_NOREPEAT, vk) != FALSE;
    k->ok = !active || k->registered;
}

static bool hotkeys_ok(void)
{
    for (int i = 1; i < HK_COUNT; i++)
        if (!D.hk[i].ok)
            return false;
    return true;
}

static void hotkeys_retry(void);
static void tray_refresh_tip(void);
static void once_check(void);

static bool app_listed(DWORD pid)
{
    WCHAR path[MAX_PATH];
    DWORD n = MAX_PATH;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool known = p && QueryFullProcessImageNameW(p, 0, path, &n);
    if (p)
        CloseHandle(p);
    if (!known)
        return false;
    const WCHAR *name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    for (const WCHAR *s = D.cfg.block_apps, *e; *s; s = *e ? e + 1 : e) {
        while (*s == L' ')
            s++;
        for (e = s; *e && *e != L'|'; e++) {
        }
        int len = (int)(e - s);
        while (len && s[len - 1] == L' ')
            len--;
        if (CompareStringOrdinal(s, len, name, -1, TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

/* Does the inside of w cover its whole screen, as a game's does? Not a maximized window, with a title
 * bar or one it draws itself (Obsidian, Windows Terminal): its inside is the work area, which is the
 * whole screen where there is no taskbar or it hides itself. A game or a video in full screen is not a
 * maximized window. Not a tool window (the overlay of a program like this one), nor what is part of
 * Windows: the desktop, Alt+Tab, the panels that are core windows. */
static bool fills_screen(HWND w, DWORD pid)
{
    RECT r;
    MONITORINFO mi = {sizeof mi};
    WCHAR cls[32];
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (pid == shell || (GetWindowLongW(w, GWL_STYLE) & WS_MAXIMIZE) ||
        (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetClassNameW(w, cls, COUNTOF(cls)) ||
        !lstrcmpW(cls, L"Windows.UI.Core.CoreWindow") || !GetClientRect(w, &r) ||
        !GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    MapWindowPoints(w, NULL, (POINT *)&r, 2);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right &&
           r.bottom >= mi.rcMonitor.bottom;
}

/* Release the hotkeys, or take them back, by the window in front: w when Windows names none this
 * moment, else the one last seen (between two windows, or while the lock screen has the keyboard).
 * The list goes first: a listed program needs no look each second. */
static void front_look(HWND w)
{
    HWND f = GetForegroundWindow();
    DWORD pid = 0;
    int aside = 0;
    if (f || w)
        D.front = f ? f : w;
    if (GetWindowThreadProcessId(D.front, &pid) && pid != GetCurrentProcessId())
        aside = D.cfg.block_apps[0] && app_listed(pid)                 ? 1
                : D.cfg.block_fullscreen && fills_screen(D.front, pid) ? 2
                                                                       : 0;
    bool flip = !aside != !D.aside;
    D.aside = aside;
    for (int id = 1; flip && id < HK_COUNT; id++)
        hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
    if (flip)
        tray_refresh_tip();
}

/* With the switch for full-screen programs, one more look a second later, then each second for as
 * long as it fills its screen and is not listed (WM_TIMER): a game takes its screen a moment after it
 * comes to front, and nothing tells when a window leaves full screen. */
static void front_check(HWND w)
{
    front_look(w);
    if (D.cfg.block_fullscreen && !ov_active()) /* in front is the capture itself: nothing to wait for */
        SetTimer(D.hwnd, TIMER_FRONT, 1000, NULL);
}

static void CALLBACK front_event(HWINEVENTHOOK hook, DWORD event, HWND w, LONG object, LONG child, DWORD thread, DWORD time)
{
    front_check(w);
    hotkeys_retry();
}

/* The window in front is watched while the settings name something to step aside for, and while a
 * hotkey failed to register (the first event only: hotkeys_retry). The second event: a window back
 * from the taskbar is in front before it has its size. The look first: it may take keys back. */
static void watch_apply(void)
{
    static const DWORD events[2] = {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZEEND};
    bool want = D.cfg.block_fullscreen || D.cfg.block_apps[0];
    if (D.watch[0] && !D.cfg.block_fullscreen) /* without the switch, no look a second later nor each second */
        KillTimer(D.hwnd, TIMER_FRONT);
    if (want || D.aside)
        front_check(NULL);
    for (int i = 0; i < 2; i++) {
        bool on = want || (!i && !hotkeys_ok());
        if (on && !D.watch[i]) {
            D.watch[i] = SetWinEventHook(events[i], events[i], NULL, front_event, 0, 0, WINEVENT_OUTOFCONTEXT);
        } else if (!on && D.watch[i]) {
            UnhookWinEvent(D.watch[i]);
            D.watch[i] = NULL;
        }
    }
}

/* ---- command helpers ---------------------------------------------------------------- */

static const WCHAR *opt_val(int argc, WCHAR **argv, const WCHAR *name)
{
    for (int i = 1; i + 1 < argc; i++)
        if (arg_eq(argv[i], name))
            return argv[i + 1];
    return NULL;
}

static bool opt_has(int argc, WCHAR **argv, const WCHAR *name)
{
    for (int i = 1; i < argc; i++)
        if (arg_eq(argv[i], name))
            return true;
    return false;
}

/* Every token after the command must be a known flag, a known option + value,
 * or (when allowed) the single positional argument. */
static bool args_valid(int argc, WCHAR **argv, const WCHAR *const *flags, const WCHAR *const *opts, int positional,
                       Str *out)
{
    int pos = 0;
    for (int i = 1; i < argc; i++) {
        bool known = false;
        for (int k = 0; flags[k] && !known; k++)
            known = arg_eq(argv[i], flags[k]);
        for (int k = 0; opts[k] && !known; k++)
            if (arg_eq(argv[i], opts[k])) {
                if (i + 1 >= argc) {
                    str_addf(out, T(ERR_MISSING_VALUE), argv[i]);
                    return false;
                }
                i++;
                known = true;
            }
        if (!known && argv[i][0] != L'-' && pos < positional) {
            pos++;
            known = true;
        }
        if (!known) {
            str_addf(out, T(ERR_UNKNOWN_ARG), argv[i]);
            return false;
        }
    }
    return true;
}

static bool parse_ints(const WCHAR *s, int *v, int n)
{
    for (int i = 0; i < n; i++) {
        bool neg = *s == L'-';
        if (neg)
            s++;
        if (*s < L'0' || *s > L'9')
            return false;
        long long x = 0;
        while (*s >= L'0' && *s <= L'9') {
            x = x * 10 + (*s++ - L'0');
            if (x > 1000000)
                return false;
        }
        v[i] = (int)(neg ? -x : x);
        if (i + 1 < n && *s++ != L',')
            return false;
    }
    return *s == 0;
}

static bool path_slash(WCHAR c) { return c == L'\\' || c == L'/'; }

/* The part a path rooted with one slash keeps from the caller's directory. */
static size_t path_root(const WCHAR *cwd, size_t length)
{
    if (length >= 2 && cwd[1] == L':')
        return 2;
    if (length < 3 || !path_slash(cwd[0]) || !path_slash(cwd[1]))
        return 0;
    size_t i = 2;
    if (length >= 6 && cwd[2] == L'?' && path_slash(cwd[3])) {
        if (cwd[5] == L':')
            return 6; /* \\?\C: */
        if (length < 9 || CompareStringOrdinal(cwd + 4, 3, L"UNC", 3, TRUE) != CSTR_EQUAL ||
            !path_slash(cwd[7]))
            return 0;
        i = 8;
    }
    for (int part = 0; part < 2; part++) {
        size_t first = i;
        while (i < length && !path_slash(cwd[i]))
            i++;
        if (i == first || (!part && i == length))
            return 0;
        if (!part)
            i++;
    }
    return i; /* the server and share */
}

/* The caller's file as a full path. False when it cannot be resolved or does not
 * fit. In this case out receives the original name for the error message. */
static bool resolve_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap)
{
    WCHAR tmp[1025];
    size_t n = wcslen(file), base = 0;
    const WCHAR *name = file;
    bool add_slash = false;
    if (!n)
        goto failed;
    if (cwd[0]) {
        bool drive = n >= 2 && file[1] == L':';
        bool rooted = path_slash(file[0]);
        if (drive && !path_slash(file[2])) {
            size_t length = wcslen(cwd), root = path_root(cwd, length);
            if (root < 2 || cwd[root - 1] != L':' || (cwd[root - 2] | 32) != (file[0] | 32))
                goto failed; /* the caller needs to resolve its other drive's directory */
            name += 2;
            n -= 2;
            base = length;
            add_slash = n && !path_slash(cwd[base - 1]);
        } else if (rooted && !path_slash(file[1])) {
            base = path_root(cwd, wcslen(cwd));
            if (!base)
                goto failed;
        } else if (!drive && !rooted) {
            base = wcslen(cwd);
            add_slash = !path_slash(cwd[base - 1]);
        }
    }
    if (base + add_slash + n < COUNTOF(tmp)) {
        memcpy(tmp, cwd, base * sizeof(WCHAR));
        if (add_slash)
            tmp[base++] = L'\\';
        memcpy(tmp + base, name, (n + 1) * sizeof(WCHAR));
        DWORD length = GetFullPathNameW(tmp, (DWORD)cap, out, NULL);
        if (length && length < (DWORD)cap)
            return true;
    }
failed:
    lstrcpynW(out, file, cap);
    return false;
}

/* --out: the caller's file or folder as a full path (resolve_path). A folder is one that is there, or a name that ends
 * with \ or /. */
static bool out_path(const WCHAR *cwd, const WCHAR *file, WCHAR *out, int cap, bool *folder)
{
    int n = lstrlenW(file);
    if (!resolve_path(cwd, file, out, cap))
        return false;
    DWORD a = GetFileAttributesW(out);
    *folder = (n && (file[n - 1] == L'\\' || file[n - 1] == L'/')) || (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY));
    return true;
}

/* the options that set a hotkey, by HK_*, and the NULL that ends a list for args_valid */
static const WCHAR *kHkOpts[HK_COUNT + 1] = {NULL,           L"--hotkey",        L"--copy-hotkey",
                                             L"--quick-hotkey", L"--pin-hotkey",    L"--toggle-hotkey",
                                             L"--pick-hotkey",  L"--record-hotkey", L"--ocr-hotkey",
                                             L"--ocr-copy-hotkey", L"--window-hotkey", L"--long-hotkey"};

static bool start_opts_parse(int argc, WCHAR **argv, StartOpts *so, Str *err)
{
    memset(so, 0, sizeof *so);
    for (int id = 1; id < HK_COUNT; id++) {
        const WCHAR *v = opt_val(argc, argv, kHkOpts[id]);
        if (!v)
            continue;
        if (!hotkey_parse(v, &so->mod[id], &so->vk[id])) {
            if (err)
                str_addf(err, T(ERR_BAD_HOTKEY), v);
            return false;
        }
        so->set[id] = true;
    }
    bool gdi = opt_has(argc, argv, L"--gdi"), dxgi = opt_has(argc, argv, L"--dxgi");
    if (gdi && dxgi) {
        if (err)
            str_add(err, T(ERR_GDI_DXGI));
        return false;
    }
    so->backend = dxgi ? 1 : gdi ? 2 : 0;
    return true;
}

/* ---- commands ---------------------------------------------------------------------- */

/* "  label" padded to column 16 (Chinese, Japanese and Korean characters take two
 * columns), with at least one space after a longer one. */
static void add_label(Str *out, const WCHAR *label)
{
    int w = 0;
    for (const WCHAR *p = label; *p; p++)
        w += *p >= 0x1100 ? 2 : 1;
    str_add(out, L"  ");
    str_add(out, label);
    do
        str_add(out, L" ");
    while (++w < 16);
}

static void status_text(Str *out)
{
    static const int labels[HK_COUNT] = {
        [HK_CAPTURE] = S_ST_HK_CAPTURE, [HK_COPY] = S_ST_HK_COPY, [HK_QUICK] = S_ST_HK_QUICK,
        [HK_PIN] = S_ST_HK_PIN, [HK_TOGGLE] = S_ST_HK_TOGGLE, [HK_PICK] = S_ST_HK_PICK,
        [HK_RECORD] = S_ST_HK_RECORD, [HK_OCR] = S_ST_HK_OCR, [HK_OCRCOPY] = S_ST_HK_OCRCOPY,
        [HK_WINDOW] = S_H_WINDOW, [HK_LONG] = S_H_LONG};
    str_addf(out, T(ST_RUNNING), SNIPLITE_VERSION, GetCurrentProcessId());
    for (int id = 1; id < HK_COUNT; id++) {
        const Hotkey *k = &D.hk[id];
        add_label(out, g_tr[labels[id]]);
        str_addf(out, L"%s%s\n", k->vk ? k->text : T(UNSET), k->ok ? L"" : T(ST_HK_FAILED));
    }
    const WCHAR *b = shot_backend();
    add_label(out, T(ST_BACKEND));
    str_addf(out, L"%s\n", !lstrcmpW(b, L"dxgi") ? T(ST_DXGI) : !lstrcmpW(b, L"starting") ? T(ST_DXGI_STARTING) : L"GDI");
    add_label(out, T(ST_PINS));
    str_addf(out, L"%d\n", pin_count());
    OvTiming t;
    if (ov_last_timing(&t)) {
        add_label(out, T(ST_LAST));
        str_add(out, T(ST_LAST_1));
        str_add_ms(out, t.total);
        str_add(out, T(ST_LAST_2));
        str_add_ms(out, t.grab);
        str_add(out, T(ST_LAST_3));
        str_add_ms(out, t.paint);
        str_add(out, T(ST_LAST_4));
    }
}

static void status_json(Str *out)
{
    static const WCHAR *keys[HK_COUNT] = {NULL,      L"capture",     L"copy",   L"quick", L"pin",
                                          L"toggle_pins", L"picker", L"record", L"ocr", L"ocr_copy", L"window", L"long"};
    str_addf(out, L"{\"running\":true,\"version\":\"%s\",\"pid\":%lu,\"backend\":\"%s\",\"capturing\":%s,\"pins\":%d,",
             SNIPLITE_VERSION, GetCurrentProcessId(), shot_backend(), ov_active() ? L"true" : L"false", pin_count());
    str_add(out, L"\"hotkeys\":{");
    for (int id = 1; id < HK_COUNT; id++)
        str_addf(out, L"%s\"%s\":{\"key\":\"%s\",\"ok\":%s}", id > 1 ? L"," : L"", keys[id], D.hk[id].text,
                 D.hk[id].ok ? L"true" : L"false");
    str_addf(out, L"},\"hotkeys_released\":%s,\"last_capture\":",
             D.aside || D.hk_disabled || D.hk_recording ? L"true" : L"false");
    OvTiming t;
    if (ov_last_timing(&t)) {
        const double v[] = {t.total, t.grab, t.windows, t.paint, t.focus};
        const WCHAR *k[] = {L"total_ms", L"grab_ms", L"windows_ms", L"paint_ms", L"focus_ms"};
        for (int i = 0; i < COUNTOF(v); i++) {
            str_addf(out, L"%s\"%s\":", i ? L"," : L"{", k[i]);
            str_add_ms(out, v[i]);
        }
        str_add(out, L"}");
    } else {
        str_add(out, L"null");
    }
    str_add(out, L"}\n");
}

/* ---- tray icon --------------------------------------------------------------------- */

/* The two main hotkeys, each with the words of the status when it is not registered */
static void tray_tip(WCHAR *tip, int cap)
{
    WCHAR t[256];
    lstrcpyW(t, L"sniplite");
    if (D.hk_disabled) {
        wsprintfW(t + lstrlenW(t), L"\n%s", T(M_DISABLE_HK));
    } else {
        for (int i = 0; i < 2; i++) {
            const Hotkey *k = &D.hk[i ? HK_PIN : HK_CAPTURE];
            if (k->vk)
                wsprintfW(t + lstrlenW(t), i ? T(TRAY_PIN) : T(TRAY_CAPTURE), k->text);
            if (!k->ok)
                lstrcatW(t, T(ST_HK_FAILED));
        }
    }
    lstrcpynW(tip, t, cap);
}

static void tray_add(void)
{
    if (D.tray_on)
        return;
    if (!D.icon) {
        int sz = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
        D.icon = LoadImageW(D.inst, MAKEINTRESOURCEW(1), IMAGE_ICON, sz, sz, 0);
    }
    NOTIFYICONDATAW *n = &D.nid;
    memset(n, 0, sizeof *n);
    n->cbSize = sizeof *n;
    n->hWnd = D.hwnd;
    n->uID = 1;
    n->uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    n->uCallbackMessage = WM_APP_TRAY;
    n->hIcon = D.icon;
    tray_tip(n->szTip, COUNTOF(n->szTip));
    if (Shell_NotifyIconW(NIM_ADD, n)) {
        n->uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, n);
        D.tray_on = true;
    }
}

static void tray_remove(void)
{
    if (D.tray_on) {
        Shell_NotifyIconW(NIM_DELETE, &D.nid);
        D.tray_on = false;
    }
}

static void tray_refresh_tip(void)
{
    if (!D.tray_on)
        return;
    tray_tip(D.nid.szTip, COUNTOF(D.nid.szTip));
    D.nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &D.nid);
}

/* A hotkey that did not register (another program held it, as Snipaste and PixPin do F1) is tried
 * again at each change of the window in front, a hook watch_apply keeps only while one is missing,
 * and when the mouse comes over the tray icon, before its tooltip shows. Not while the preferences
 * window is open: it lets the keys through while a field records one, and takes them all back as it
 * closes (settings_done). */
static void hotkeys_retry(void)
{
    int got = 0;
    for (int id = 1; id < HK_COUNT && !D.settings; id++)
        if (!D.hk[id].ok) {
            hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
            got += D.hk[id].ok;
        }
    if (got) {
        tray_refresh_tip();
        watch_apply();
    }
}

/* Registered shortcuts intercept input before the focused control sees WM_KEYDOWN.
 * Only yield combinations used by the local editor. Other globals keep working. */
static void refresh_editor_hotkeys(void)
{
    bool changed = false;
    for (int id = 1; id < HK_COUNT; id++) {
        Hotkey *k = &D.hk[id];
        if (k->local == hotkey_is_local(k))
            continue;
        bool ok = k->ok;
        hotkey_apply(id, k->mod, k->vk);
        changed |= ok != k->ok;
    }
    if (changed) {
        tray_refresh_tip();
        watch_apply();
    }
}

void editor_hotkey_blur(HWND window)
{
    if (window && window == D.key_focus) {
        D.key_focus = NULL;
        refresh_editor_hotkeys();
    }
}

LRESULT CALLBACK editor_hotkey_focus(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
    if (message == WM_SETFOCUS) {
        D.key_focus = window;
        refresh_editor_hotkeys();
    } else {
        editor_hotkey_blur(window);
    }
    return DefWindowProcW(window, message, wp, lp);
}

void scroll_save_reserve(Binding key)
{
    D.scroll_key = key;
    refresh_editor_hotkeys();
}

/* The capture's bars, light or dark: as the settings say, or as Windows is set for apps
 * (where it keeps that; no other way is documented). Looked up when it can have changed,
 * never on the way to a capture. A capture that is open keeps its look to its end. */
/* A function of kernelbase.dll, which every process has. advapi32.dll, where these are documented, only
 * forwards to it, and would load two more modules. */
static FARPROC kernelbase(const char *name)
{
    HMODULE k = GetModuleHandleW(L"kernelbase.dll");
    return k ? GetProcAddress(k, name) : NULL;
}

static uint32_t ui_color(int index)
{
    COLORREF c = GetSysColor(index);
    return (uint32_t)GetRValue(c) << 16 | (uint32_t)GetGValue(c) << 8 | GetBValue(c);
}

static uint32_t ui_tint(uint32_t bg, uint32_t fg, unsigned weight)
{
    uint32_t c = 0;
    for (unsigned s = 0; s < 24; s += 8)
        c |= ((((bg >> s) & 255) * (16 - weight) + ((fg >> s) & 255) * weight) / 16) << s;
    return c;
}

static const uint32_t *contrast_palette(void)
{
    HIGHCONTRASTW mode = {sizeof mode};
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof mode, &mode, 0) || !(mode.dwFlags & HCF_HIGHCONTRASTON))
        return NULL;
    static uint32_t palette[P_COUNT];
    uint32_t bg = ui_color(COLOR_WINDOW), fg = ui_color(COLOR_WINDOWTEXT);
    uint32_t accent = ui_color(COLOR_HOTLIGHT), disabled = ui_color(COLOR_GRAYTEXT);
    bool dark = ((bg >> 16) + ((bg >> 8) & 255) + (bg & 255)) < 384;
    palette[P_BG] = palette[P_TIP_BG] = bg;
    palette[P_EDGE] = palette[P_TIP_EDGE] = palette[P_SWATCH] = fg;
    palette[P_SEP] = palette[P_ICON_OFF] = disabled;
    palette[P_ICON] = palette[P_ICON_ON] = palette[P_TIP_TEXT] = palette[P_NOTE] = palette[P_WARN] = fg;
    palette[P_HOVER] = ui_tint(bg, fg, 2);
    palette[P_DOWN] = palette[P_ON] = ui_tint(bg, fg, 4);
    palette[P_OK] = palette[P_RING] = palette[P_ACCENT] = accent;
    palette[P_HIDE] = dark ? 0 : 0xffffff;
    palette[P_SHOWN] = fg;
    return palette;
}

static void theme_apply(void)
{
    typedef LSTATUS(WINAPI *PFN_RegGetValueW)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    static PFN_RegGetValueW get;
    if (ov_active()) {
        SetTimer(D.hwnd, TIMER_THEME, 500, NULL);
        return;
    }
    KillTimer(D.hwnd, TIMER_THEME);
    const uint32_t *contrast = contrast_palette();
    if (contrast) {
        ui_pal = contrast;
        return;
    }
    bool dark = D.cfg.theme == THEME_DARK;
    if (D.cfg.theme == THEME_AUTO) {
        if (!get)
            get = (PFN_RegGetValueW)(void *)kernelbase("RegGetValueW");
        DWORD light = 1, n = sizeof light;
        if (get && get(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                       RRF_RT_REG_DWORD, NULL, &light, &n) == ERROR_SUCCESS)
            dark = !light;
    }
    ui_pal = dark ? kPalDark : kPalLight;
}

/* Let go of every changed shortcut first, so two actions can exchange keys. */
static void hotkeys_configure(const Config *config)
{
    for (int id = 1; id < HK_COUNT; ++id)
        if (config->mod[id] != D.hk[id].mod || config->vk[id] != D.hk[id].vk)
            hotkey_release(id);
    for (int id = 1; id < HK_COUNT; ++id) {
        D.hk[id].editor_action = find_binding(config, config->vk[id], config->mod[id]);
        hotkey_apply(id, config->mod[id], config->vk[id]);
    }
}

static void update_toolbar_labels(const Config *cfg);
static HWND tray_recorder(void);
bool picker_live;
BYTE picker_feedback;
static WCHAR picked_value[40];
static void apply_config(const Config *in)
{
    Config one;
    const Config *c = in;
    if (D.once) { /* no hotkeys and no tray icon, so nothing to watch for them nor an update check */
        one = *in;
        memset(one.vk, 0, sizeof one.vk);
        one.tray = one.block_fullscreen = false;
        one.block_apps[0] = 0;
        c = &one;
    }
    O[OV_DETECT] = (uint8_t)c->detect;
    ov_rotate_on = c->rotate ? 1 : 0;
    picker_live = c->picker_live;
    update_toolbar_labels(c);
    O[OV_HEX] = c->color_hex ? 1 : 0;
    hotkeys_configure(c);
    pin_top_all(c->pin_top);
    if (c->gdi && gpu_enabled())
        gpu_stop();
    else if (!c->gdi && !gpu_enabled())
        gpu_start(D.hwnd);
    if (c->tray)
        tray_add();
    else
        tray_remove();
    /* the result is shown as a tray balloon: without the icon there is no point checking,
     * nor in a portable copy, which the installer does not update */
    bool check = !SNIPLITE_PORTABLE && c->auto_update && c->tray;
    if (check && !D.update_timer) {
        D.update_timer = SetTimer(D.hwnd, TIMER_UPDATE, UPDATE_FIRST_MS, NULL) != 0;
    } else if (!check && D.update_timer) {
        KillTimer(D.hwnd, TIMER_UPDATE);
        D.update_timer = false;
    }
    if (D.cfg.rec_border != c->rec_border) {
        HWND recorder = tray_recorder();
        if (recorder)
            PostMessageW(recorder, REC_WM_BORDER, c->rec_border, 0);
    }
    D.cfg = *c;
    tray_refresh_tip();
    theme_apply();
    watch_apply();
}

bool pin_default_top_set(bool on)
{
    if (!config_set_pin_top(on))
        return false;
    D.cfg.pin_top = on;
    pin_top_all(on);
    return true;
}

/* The picker toggles HEX / RGB with Shift: the choice goes into the file as the other settings changed
 * outside the preferences do (config_set_*), so nothing newer in the file is written over. */
void color_hex_set(int on)
{
    on = !!on;
    if (D.cfg.color_hex == on)
        return;
    D.cfg.color_hex = on;
    config_set_color_hex(on);
}

/* A newer release was found by `--update-check`: say so once, in a balloon. */
static void update_notify(const WCHAR *tag)
{
    for (const WCHAR *p = tag; *p; p++)
        if (!((*p >= L'0' && *p <= L'9') || (*p >= L'a' && *p <= L'z') || (*p >= L'A' && *p <= L'Z') || *p == L'.' ||
              *p == L'-' || *p == L'_'))
            return;
    if (!*tag || lstrlenW(tag) >= COUNTOF(D.update_tag) || !lstrcmpW(tag, D.update_tag) || !D.tray_on)
        return;
    lstrcpyW(D.update_tag, tag);
    NOTIFYICONDATAW n = D.nid;
    n.uFlags = NIF_INFO | NIF_SHOWTIP; /* without NIF_SHOWTIP the tooltip would go away */
    n.dwInfoFlags = NIIF_INFO;
    lstrcpynW(n.szInfoTitle, T(UPD_BALLOON_TITLE), COUNTOF(n.szInfoTitle));
    wsprintfW(n.szInfo, T(UPD_BALLOON_TEXT), tag);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void apply_start(const StartOpts *so)
{
    Config c = D.cfg;
    for (int id = 1; id < HK_COUNT; id++)
        if (so->set[id]) {
            c.mod[id] = so->mod[id];
            c.vk[id] = so->vk[id];
        }
    if (so->backend)
        c.gdi = so->backend == 2;
    apply_config(&c);
}

/* ---- preferences window (separate short-lived process) -------------------------------- */

static DWORD WINAPI settings_wait(void *proc)
{
    WaitForSingleObject((HANDLE)proc, INFINITE);
    PostMessageW(D.hwnd, WM_APP_SETTINGS_DONE, 0, 0);
    return 0;
}

/* Start sniplite.exe with a helper switch (its own short-lived process). quiet: a
 * background job, so no busy cursor while it starts. */
static bool run_helper(const WCHAR *args, bool quiet)
{
    WCHAR exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args);
    STARTUPINFOW si = {sizeof si};
    if (quiet)
        si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);
    bool ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return ok;
}

/* page: NULL, or the tab to open the window on: "update", "ocr" (an open window switches) */
bool settings_open(const WCHAR *page)
{
    WCHAR args[40] = L" --settings ";
    lstrcpynW(args + 12, page ? page : L"", COUNTOF(args) - 12);
    if (D.settings) {
        if (page)
            return run_helper(args, false); /* finds the open window and tells it */
        HWND w = ipc_find_dialog(SETTINGS_MARK);
        if (w) {
            ShowWindow(w, SW_RESTORE);
            SetForegroundWindow(w);
        }
        return true;
    }
    WCHAR exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return false;
    Str cmd = {0};
    str_add_quoted(&cmd, exe);
    str_add(&cmd, args);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    AllowSetForegroundWindow(ASFW_ANY);
    bool ok = cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    str_free(&cmd);
    HANDLE th = NULL;
    if (ok) {
        CloseHandle(pi.hThread);
        D.settings = pi.hProcess;
        th = CreateThread(NULL, 0, settings_wait, pi.hProcess, 0, NULL);
    }
    if (!th) { /* without a watcher a crash mid-recording could leave hotkeys off */
        if (ok) {
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hProcess);
            D.settings = NULL;
        }
        return false;
    }
    CloseHandle(th);
    return true;
}

/* sniplite.ini again: the preferences window saves every change, the language too. */
static void reload(void)
{
    toolbar_flush();
    lang_init(NULL);
    Config c;
    config_load(&c);
    /* Keep unsaved choices available for a retry if the INI was temporarily locked. */
    for (unsigned fields = dirty_tools, i = 0; fields; fields >>= 1, ++i)
        if (fields & 1)
            c.toolbar[i] = D.cfg.toolbar[i];
    ov_palette_load(c.palette);
    ocr_refresh(); /* the module may have been installed or removed there: its buttons and hotkeys follow */
    D.hk_recording = false;
    apply_config(&c);
}

static void settings_done(void)
{
    if (D.settings) {
        CloseHandle(D.settings);
        D.settings = NULL;
    }
    reload(); /* also restores the hotkeys if the window died while recording one */
    once_check();
}

static int cmd_start(int argc, WCHAR **argv, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--gdi", L"--dxgi", NULL};
    StartOpts so;
    if (!args_valid(argc, argv, flags, kHkOpts + 1, 0, out) || !start_opts_parse(argc, argv, &so, out))
        return EXIT_USAGE;
    apply_start(&so);
    if (json)
        status_json(out);
    else
        status_text(out);
    return hotkeys_ok() ? EXIT_OK : EXIT_HOTKEY;
}

/* One capture opened by `capture` without --rect or --full, from then until it and what it began (a save dialog, a
 * long screenshot) are over: phase is CAP_NONE again then, the one thing to look at to know whether all is done. */
enum { CAP_NONE, CAP_OPEN, CAP_CLOSED, CAP_LONG, CAP_LONG_EDIT };
typedef struct {
    int phase;
    int how;                  /* END_*: what came of it so far */
    RECT r;                   /* the selection on the screen; empty when none was made */
    bool clip, pin, folder;   /* the outputs asked for in place of the copy: also out, a file or a folder */
    bool json;
    bool saved, copied, pinned, used_copy_destinations;
    WCHAR out[MAX_PATH * 2];
    WCHAR file[MAX_PATH * 2]; /* the file written, or that could not be */
    HWND waiter;              /* the reply window of `capture --wait` */
} Capture;
static Capture K;

static bool folder_file(WCHAR *path, POINT at);
static void capture_end(int how);

static int capture_now(RECT sr, WCHAR *path, bool folder, bool clip, bool pin, bool json, Str *out)
{
    Shot sh;
    if (!shot_take_in(&sh, &sr)) { /* only the monitors that meet sr */
        RECT bounds = {sh.vx, sh.vy, sh.vx + sh.vw, sh.vy + sh.vh};
        RECT inside = rect_isect(sr, bounds);
        if (sh.vw > 0 && sh.vh > 0 && rect_empty(&inside)) {
            str_add(out, T(CAP_OUTSIDE));
            return EXIT_USAGE;
        }
        str_add(out, T(CAP_FAILED));
        return EXIT_FAIL;
    }
    RECT vs = {sh.vx, sh.vy, sh.vx + sh.vw, sh.vy + sh.vh};
    RECT r = rect_isect(sr, vs);
    if (rect_empty(&r)) {
        shot_free(&sh);
        str_add(out, T(CAP_OUTSIDE));
        return EXIT_USAGE;
    }
    RECT cr = {r.left - sh.vx, r.top - sh.vy, r.right - sh.vx, r.bottom - sh.vy};
    if (sh.gaps && !shot_region_ready(&sh, cr)) {
        shot_free(&sh);
        str_add(out, T(CAP_FAILED));
        return EXIT_FAIL;
    }
    int w = r.right - r.left, h = r.bottom - r.top;
    double grab = sh.grab_ms;
    Img im;
    Tile *tile = &sh.tile[0];
    if (sh.ntile == 1 && tile->gdi.px && EqualRect(&cr, &tile->rc)) {
        /* GDI and converted HDR tiles already own the complete requested DIB. */
        im = tile->gdi;
        tile->gdi = (Img){0};
    } else {
        if (!img_create(&im, w, h)) {
            shot_free(&sh);
            str_add(out, T(NO_MEMORY));
            return EXIT_FAIL;
        }
        shot_copy(&sh, cr, im.px, w);
    }
    shot_free(&sh);
    bool saved = false, copied = false, pinned = false;
    if (path) { /* a folder: name the file for the middle of what was taken */
        if (folder)
            saved = folder_file(path, (POINT){(r.left + r.right) / 2, (r.top + r.bottom) / 2}) &&
                    image_save_next_png(path, MAX_PATH * 2, im.px, w, w, h);
        else
            saved = image_save(path, im.px, w, w, h);
    }
    if (clip)
        copied = clip_put_image(D.hwnd, im.px, w, w, h);
    if (pin)
        pinned = pin_add(&im, r.left, r.top, false);
    else
        img_destroy(&im);
    bool ok = (!path || saved) && (!clip || copied) && (!pin || pinned);
    if (json) {
        str_addf(out, L"{\"ok\":%s,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"grab_ms\":", ok ? L"true" : L"false",
                 (int)r.left, (int)r.top, w, h);
        str_add_ms(out, grab);
        str_add(out, L",\"file\":");
        if (path)
            str_add_json(out, path);
        else
            str_add(out, L"null");
        str_addf(out, L",\"saved\":%s,\"clipboard\":%s,\"pinned\":%s}\n", saved ? L"true" : L"false",
                 copied ? L"true" : L"false", pinned ? L"true" : L"false");
    } else {
        str_addf(out, T(CAP_DONE_1), w, h);
        str_add_ms(out, grab);
        str_add(out, T(CAP_DONE_2));
        if (path)
            str_addf(out, saved ? T(SAVED) : T(SAVE_FAILED), path);
        if (clip)
            str_add(out, copied ? T(COPIED) : T(COPY_FAILED));
        if (pin)
            str_add(out, pinned ? T(PINNED) : T(PIN_FAILED));
    }
    return ok ? EXIT_OK : EXIT_FAIL;
}

static int cmd_capture(int argc, WCHAR **argv, const WCHAR *cwd, HWND reply, Str *out)
{
    static const WCHAR *flags[] = {L"--json", L"--full", L"--clip", L"--pin", L"--wait", L"--once", NULL};
    static const WCHAR *opts[] = {L"--rect", L"--out", NULL};
    if (!args_valid(argc, argv, flags, opts, 0, out))
        return EXIT_USAGE;
    int rect_arg = capture_option_index(argc, argv, L"--rect"), out_arg = capture_option_index(argc, argv, L"--out");
    const WCHAR *rect = rect_arg ? argv[rect_arg + 1] : NULL;
    const WCHAR *file = out_arg ? argv[out_arg + 1] : NULL;
    bool full = capture_option_index(argc, argv, L"--full") != 0;
    bool clip = capture_option_index(argc, argv, L"--clip") != 0;
    bool pin = capture_option_index(argc, argv, L"--pin") != 0;
    bool json = capture_option_index(argc, argv, L"--json") != 0;
    bool wait = reply && capture_option_index(argc, argv, L"--wait");
    WCHAR path[MAX_PATH * 2];
    bool folder = false;
    if (ov_active()) {
        str_add(out, T(CAPTURING));
        return EXIT_FAIL;
    }
    if (!rect && !full) { /* the capture F1 opens; what was asked for comes out when it is confirmed the way that copies */
        if (file && !out_path(cwd, file, path, COUNTOF(path), &folder)) {
            str_addf(out, T(SAVE_FAILED), path);
            return EXIT_FAIL;
        }
        if (K.phase == CAP_CLOSED || K.phase == CAP_LONG) /* the one before is told first */
            capture_end(K.how);
        memset(&K, 0, sizeof K);
        K.phase = CAP_OPEN;
        K.waiter = wait ? reply : NULL;
        K.clip = clip, K.pin = pin, K.folder = folder, K.json = json;
        if (file)
            lstrcpyW(K.out, path);
        if (!ov_begin()) {
            K.phase = CAP_NONE;
            K.waiter = NULL;
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        return wait ? EXIT_PENDING : EXIT_OK;
    }
    RECT sr;
    if (rect) {
        int v[4];
        if (full || !parse_ints(rect, v, 4) || v[2] <= 0 || v[3] <= 0) {
            str_add(out, T(ERR_RECT));
            return EXIT_USAGE;
        }
        SetRect(&sr, v[0], v[1], v[0] + v[2], v[1] + v[3]);
    } else {
        int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        SetRect(&sr, x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN));
    }
    if (file && !out_path(cwd, file, path, COUNTOF(path), &folder)) {
        str_addf(out, T(SAVE_FAILED), path);
        return EXIT_FAIL;
    }
    if (!file && !pin)
        clip = true; /* the useful default */
    return capture_now(sr, file ? path : NULL, folder, clip, pin, json, out);
}

/* sniplite opened by hand with the setting on: the capture of `capture`, unless one is on the screen */
static void open_capture(void)
{
    WCHAR *argv[1] = {L"capture"};
    Str out = {0};
    if (!ov_active())
        cmd_capture(1, argv, L"", NULL, &out);
    str_free(&out);
}

static int cmd_pin(int argc, WCHAR **argv, const WCHAR *cwd, bool json, Str *out)
{
    static const WCHAR *flags[] = {L"--json", NULL};
    static const WCHAR *opts[] = {NULL};
    if (!args_valid(argc, argv, flags, opts, 1, out))
        return EXIT_USAGE;
    const WCHAR *file = NULL;
    for (int i = 1; i < argc; i++)
        if (argv[i][0] != L'-')
            file = argv[i];
    Img im;
    int rc;
    WCHAR path[MAX_PATH * 2];
    if (file) {
        rc = resolve_path(cwd, file, path, COUNTOF(path)) && image_load(path, &im) ? EXIT_OK : EXIT_FAIL;
        if (rc)
            str_addf(out, T(ERR_READ_IMAGE), path);
    } else {
        rc = clip_get_image(D.hwnd, &im, D.cfg.pin_text);
        if (rc == EXIT_NOTHING)
            str_add(out, D.cfg.pin_text ? T(CLIP_EMPTY) : T(CLIP_NO_IMAGE));
        else if (rc)
            str_add(out, T(CLIP_FAILED));
    }
    if (rc)
        return rc;
    int w = im.w, h = im.h;
    if (!pin_add(&im, 0, 0, true)) {
        str_add(out, T(PIN_FAILED));
        return EXIT_FAIL;
    }
    if (json)
        str_addf(out, L"{\"ok\":true,\"width\":%d,\"height\":%d}\n", w, h);
    else
        str_addf(out, T(PIN_DONE), w, h);
    return EXIT_OK;
}

static int cmd_run(int argc, WCHAR **argv, const WCHAR *cwd, HWND reply, Str *out)
{
    WCHAR *tmp[66];
    if (argc == 0 || argv[0][0] == L'-') { /* no command or bare options mean "start" */
        int tc = 0;
        tmp[tc++] = L"start";
        for (int i = 0; i < argc && tc < COUNTOF(tmp); i++)
            tmp[tc++] = argv[i];
        argv = tmp;
        argc = tc;
    }
    const WCHAR *c = argv[0];
    if (arg_eq(c, L"capture"))
        return cmd_capture(argc, argv, cwd, reply, out);
    bool json = opt_has(argc, argv, L"--json");
    if (arg_eq(c, L"start"))
        return cmd_start(argc, argv, json, out);
    if (arg_eq(c, L"pin"))
        return cmd_pin(argc, argv, cwd, json, out);
    if (arg_eq(c, L"pick")) { /* the color picker: the capture overlay without a selection */
        static const WCHAR *flags[] = {L"--json", NULL};
        static const WCHAR *opts[] = {NULL};
        if (!args_valid(argc, argv, flags, opts, 0, out))
            return EXIT_USAGE;
        if (ov_active()) {
            str_add(out, T(CAPTURING));
            return EXIT_FAIL;
        }
        if (!ov_begin_pick()) {
            str_add(out, T(CAP_CANNOT));
            return EXIT_FAIL;
        }
        return EXIT_OK;
    }
    if (arg_eq(c, L"ocr")) { /* a capture for its text: shown beside the selection, or with --copy copied at once */
        ocr_capture(opt_has(argc, argv, L"--copy"));
        return EXIT_OK;
    }
    if (arg_eq(c, L"status")) {
        json ? status_json(out) : status_text(out);
        return EXIT_OK;
    }
    if (arg_eq(c, L"quit") || arg_eq(c, L"exit")) {
        PostMessageW(D.hwnd, WM_CLOSE, 0, 0);
        str_add(out, json ? L"{\"ok\":true}\n" : T(QUIT_DONE));
        return EXIT_OK;
    }
    if (arg_eq(c, L"_hotkeys")) { /* a hotkey field is recording: let the keys through */
        if (argc != 2 || !arg_eq(argv[1], L"off"))
            return EXIT_USAGE;
        D.hk_recording = true;
        for (int id = 1; id < HK_COUNT; id++)
            hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_reload") || arg_eq(c, L"_hkstate")) {
        if (arg_eq(c, L"_reload"))
            reload();
        for (int id = 1; id < HK_COUNT; id++) /* 1 registered or stepping aside, 0 failed, 2 none */
            str_addf(out, L"%d ", !D.hk[id].vk || ((id == HK_OCR || id == HK_OCRCOPY) && !ocr_there) ? 2
                                   : D.hk[id].ok ? 1 : 0);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_update")) { /* from `--update-check` */
        if (argc > 1)
            update_notify(argv[1]);
        return EXIT_OK;
    }
    if (arg_eq(c, L"_open")) { /* sniplite was opened by hand while it runs, with the setting on */
        open_capture();
        return EXIT_OK;
    }
    if (arg_eq(c, L"_cancel")) { /* from the text panel: its text was copied, the capture is done */
        ov_cancel();
        long_cancel();
        return EXIT_OK;
    }
    /* sniplite was started while it runs (_again), or `settings`; `settings update`, `settings ocr`,
     * `settings about`: on that tab */
    if (arg_eq(c, L"_again") || arg_eq(c, L"settings")) {
        static const WCHAR *pages[] = {L"general", L"capture", L"hotkeys", L"advanced", L"update",
                                       L"ocr",     L"about",   L"record",  L"pin",      L"picker"};
        const WCHAR *page = NULL;
        for (int i = 0; argc > 1 && i < COUNTOF(pages); i++)
            if (arg_eq(argv[1], pages[i]))
                page = pages[i];
        if (!settings_open(page)) {
            str_add(out, T(ERR_SETTINGS));
            return EXIT_FAIL;
        }
        return EXIT_OK;
    }
    if (arg_eq(c, L"version") || arg_eq(c, L"--version")) {
        str_addf(out, L"sniplite %s\n", SNIPLITE_VERSION);
        return EXIT_OK;
    }
    str_addf(out, T(ERR_UNKNOWN_CMD), c);
    return EXIT_USAGE;
}

/* ---- daemon window ------------------------------------------------------------------- */

static LRESULT ipc_handle(HWND h, HWND reply, const COPYDATASTRUCT *cd)
{
    if (!cd || cd->dwData != IPC_REQ || !cd->lpData || cd->cbData < sizeof(WCHAR) ||
        cd->cbData > IPC_MAX_BYTES || cd->cbData % sizeof(WCHAR))
        return 0;
    int n = (int)(cd->cbData / sizeof(WCHAR)) - 1;
    const WCHAR *request = cd->lpData;
    if (request[n] || (int)wcslen(request) != n)
        return 0;
    WCHAR *buf = mem_alloc(cd->cbData);
    if (!buf)
        return 0;
    memcpy(buf, request, cd->cbData);
    WCHAR *parts[IPC_MAX_ARGS + 1];
    int np = 0;
    parts[np++] = buf;
    for (WCHAR *p = buf; *p; p++)
        if (*p == IPC_SEP) {
            *p = 0;
            if (np == COUNTOF(parts)) {
                mem_free(buf);
                return 0;
            }
            parts[np++] = p + 1;
        }
    Str out = {0};
    int code = cmd_run(np - 1, parts + 1, parts[0], reply, &out);
    if (code != EXIT_PENDING && reply && IsWindow(reply)) {
        COPYDATASTRUCT rc = {IPC_REPLY, (DWORD)((out.n + 1) * sizeof(WCHAR)), out.p ? out.p : (WCHAR *)L""};
        SendMessageTimeoutW(reply, WM_COPYDATA, (WPARAM)h, (LPARAM)&rc, SMTO_ABORTIFHUNG, 5000, NULL);
    }
    str_free(&out);
    mem_free(buf);
    once_check(); /* e.g. `capture --rect` done, or a command that failed */
    return IPC_BASE + code;
}

static void pin_clipboard(void)
{
    Img im;
    if (clip_get_image(D.hwnd, &im, D.cfg.pin_text) == EXIT_OK)
        pin_add(&im, 0, 0, true);
    else
        MessageBeep(MB_ICONWARNING);
}

/* The file name of the program whose window the user saw at that point of the screen (path: MAX_PATH characters);
 * NULL for the desktop, the taskbar, or none. With title (MAX_PATH characters), that window's title instead, unless
 * nothing of it would be left in a file's name. What cannot be seen there (hidden, cloaked, click-through or wholly
 * transparent windows) is looked through, and so is sniplite's own: a pin lies where its selection was, a capture
 * that has just ended may still be there. A Store app is a window of ApplicationFrameHost.exe with the app's own
 * window inside; its title is the frame's. Asked only when a file is named, so a capture never waits for it. */
static const WCHAR *app_at(POINT at, WCHAR *path, WCHAR *title)
{
    static const WCHAR *const shell[] = {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"};
    DWORD me = GetCurrentProcessId(), pid = 0;
    WCHAR cls[32] = L"";
    HWND w = GetTopWindow(NULL);
    for (; w; w = GetWindow(w, GW_HWNDNEXT)) {
        RECT r;
        BYTE alpha = 255;
        DWORD how = 0, cloaked = 0;
        LONG ex = GetWindowLongW(w, GWL_EXSTYLE);
        if (!IsWindowVisible(w) || (ex & WS_EX_TRANSPARENT) ||
            (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) && !GetWindowRect(w, &r)) ||
            !PtInRect(&r, at) || (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked))
            continue;
        if ((ex & WS_EX_LAYERED) && GetLayeredWindowAttributes(w, NULL, &alpha, &how) && (how & LWA_ALPHA) && !alpha)
            continue;
        if (GetWindowThreadProcessId(w, &pid) && pid != me)
            break;
    }
    if (!w)
        return NULL;
    GetClassNameW(w, cls, COUNTOF(cls));
    for (int i = 0; i < COUNTOF(shell); i++)
        if (!lstrcmpW(cls, shell[i]))
            return NULL;
    if (title && GetWindowTextW(w, title, MAX_PATH) && name_app(title, path)) /* not asked of another program */
        return title;
    HWND core = lstrcmpW(cls, L"ApplicationFrameWindow") ? NULL : FindWindowExW(w, NULL, L"Windows.UI.Core.CoreWindow", NULL);
    if (core)
        GetWindowThreadProcessId(core, &pid);
    DWORD n = MAX_PATH;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    bool known = p && QueryFullProcessImageNameW(p, 0, path, &n);
    if (p)
        CloseHandle(p);
    const WCHAR *name = known ? wcsrchr(path, L'\\') : NULL;
    return !known ? NULL : name ? name + 1 : path;
}

/* A file's name for this moment, as the settings say, without its ending; when they say so, with the name of the
 * program whose window is at that point of the screen, or that window's title, in front. Returns its length. */
static int file_name(WCHAR *out, POINT at)
{
    SYSTEMTIME now;
    WCHAR path[MAX_PATH], title[MAX_PATH];
    GetLocalTime(&now);
    return name_format(D.cfg.name, &now, D.cfg.app_name ? app_at(at, path, D.cfg.app_title ? title : NULL) : NULL, out);
}

static bool shell_folder(int csidl, WCHAR *dir)
{
    return SUCCEEDED(SHGetFolderPathW(NULL, csidl, NULL, 0, dir));
}

/* ---- the save dialog, in a process of its own (image.S) ---- */

/* What follows --save-dialog: the file it suggests, then the folders to open in, the one of the file last
 * saved through it and the default save location. Which of them is there is for the helper to find out: a
 * network folder that is gone can keep it waiting for seconds. x, y: the middle of the picture on the screen. */
void save_dialog_args(Str *cmd, int x, int y)
{
    WCHAR name[NAME_CAP + 4];
    lstrcpyW(name + file_name(name, (POINT){x, y}), L".png");
    str_add_quoted(cmd, name);
    str_add(cmd, L" ");
    str_add_quoted(cmd, D.cfg.last_dir);
    str_add(cmd, L" ");
    str_add_quoted(cmd, D.cfg.save_dir);
}

/* path was chosen in the dialog: the next one opens in its folder, also after a restart. */
void save_dialog_done(const WCHAR *path)
{
    const WCHAR *sl = wcsrchr(path, L'\\');
    int n = !sl ? 0 : sl == path + 2 && path[1] == L':' ? 3 : (int)(sl - path); /* "C:\" keeps its backslash */
    WCHAR dir[MAX_PATH];
    if (!n || n >= MAX_PATH)
        return;
    lstrcpynW(dir, path, n + 1);
    if (lstrcmpiW(dir, D.cfg.last_dir)) {
        lstrcpyW(D.cfg.last_dir, dir);
        config_set_last_dir(dir);
    }
}

/* The helper: the file the dialog begins with (file: MAX_PATH * 2 characters), in the first of the folders
 * that is there, else in Pictures. The folder is part of the name: given apart, Windows opens where the
 * dialog was used last instead whenever it is the folder the dialog was first given. */
void save_dialog_file(int argc, WCHAR **argv, WCHAR *file)
{
    int n = 0;
    file[0] = 0;
    for (int i = 3; i < argc && !file[0]; i++) {
        DWORD a = GetFileAttributesW(argv[i]);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY))
            lstrcpynW(file, argv[i], MAX_PATH);
    }
    if (file[0] || shell_folder(CSIDL_MYPICTURES, file))
        n = lstrlenW(file);
    if (n && file[n - 1] != L'\\')
        file[n++] = L'\\';
    lstrcpynW(file + n, argc > 2 ? argv[2] : L"sniplite.png", 2 * MAX_PATH - n);
}

/* ---- the quick capture: the screen the mouse is on, into a file, at once and without a window ---- */

/* What the helper is given: this at the start of a file mapping, the pixels a page further. */
typedef struct {
    int32_t w, h;
    POINT at;             /* the mouse: the notice goes to its monitor */
    int32_t quiet;        /* say nothing unless it failed */
    WCHAR name[NAME_CAP]; /* the file's name, without its ending */
    WCHAR dir[MAX_PATH];  /* the folder from the settings, or empty: the desktop */
} Quick;
#define QUICK_PX 4096
_Static_assert(sizeof(Quick) < QUICK_PX, "quick screenshot header fits in the first page");

static size_t quick_bytes(int w, int h)
{
    return w > 0 && h > 0 && (int64_t)w * h <= (1 << 28) ? QUICK_PX + (size_t)w * h * 4 : 0;
}

/* The mapping for a picture w by h and the event "its pixels are in it", both for the helper to
 * inherit. Returns the mapping's view with all but the pixels filled in; NULL: no memory. mid: the
 * point of the screen whose window may name the file. */
static Quick *quick_open(int w, int h, POINT at, POINT mid, HANDLE give[2])
{
    uint64_t bytes = quick_bytes(w, h);
    if (!bytes)
        return NULL;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    give[0] = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, (DWORD)(bytes >> 32), (DWORD)bytes, NULL);
    give[1] = CreateEventW(&sa, TRUE, FALSE, NULL);
    Quick *q = give[0] && give[1] ? MapViewOfFile(give[0], FILE_MAP_WRITE, 0, 0, 0) : NULL;
    if (q) {
        q->w = w, q->h = h, q->at = at;
        file_name(q->name, mid);
        lstrcpynW(q->dir, D.cfg.save_dir, MAX_PATH);
    }
    return q;
}

static void quick_close(HANDLE give[2])
{
    for (int i = 0; i < 2; i++)
        if (give[i])
            CloseHandle(give[i]);
}

/* sniplite.exe --quick-save <mapping>,<event>, with those two handles inherited and no
 * other. A thread: it takes some milliseconds, and the pixels are copied meanwhile. */
static DWORD WINAPI quick_helper(void *give)
{
    WCHAR exe[MAX_PATH], cmd[MAX_PATH + 60];
    HANDLE *h = give;
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return 0;
    wsprintfW(cmd, L"\"%s\" --quick-save %d,%d", exe, (int)(INT_PTR)h[0], (int)(INT_PTR)h[1]);
    si.dwFlags = STARTF_FORCEOFFFEEDBACK;
    bool ok = spawn_inheriting(exe, cmd, &si, h, 2, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    return (DWORD)ok;
}

/* A part of the mapping's pixels, read one byte a page so that its pages are there when the pixels come. */
typedef struct {
    const volatile uint8_t *p;
    size_t n;
} Touch;

static DWORD WINAPI quick_touch(void *part)
{
    const Touch *t = part;
    uint8_t s = 0;
    for (size_t k = 0; k < t->n; k += 4096)
        s += t->p[k];
    return s;
}

/* The quick capture's copy when one monitor holds all of r and the rows are whole 16-byte units: streaming
 * stores, which pass the cache by (the helper reads the pixels in another process, later). False: not so. */
static bool quick_stream(const Shot *sh, RECT r, uint8_t *px)
{
    int w = r.right - r.left;
    if ((w & 3) || ((uintptr_t)px & 15))
        return false;
    for (int i = 0; i < sh->ntile; i++) {
        const Tile *t = &sh->tile[i];
        if (!t->bits || t->rc.left > r.left || t->rc.top > r.top || t->rc.right < r.right || t->rc.bottom < r.bottom)
            continue;
        for (int y = r.top; y < r.bottom; y++, px += (size_t)w * 4) {
            const __m128i *s = (const __m128i *)tile_row(t, r.left, y);
            __m128i *d = (__m128i *)px;
            for (int k = 0; k < w / 4; k++)
                _mm_stream_si128(d + k, _mm_loadu_si128(s + k));
        }
        _mm_sfence();
        return true;
    }
    return false;
}

/* A quick capture's helper and view, handed to quick_run. */
typedef struct {
    HANDLE give[2]; /* the mapping, and an event: the pixels are in it */
    Quick *q;
} QuickRun;

/* Starts the helper, and lets the view go once the pixels are in it (unmapping a filled view takes
 * milliseconds): the capture waits for neither. Beeps when the helper could not be started. */
static DWORD WINAPI quick_run(void *run)
{
    QuickRun *k = run;
    bool started = quick_helper(k->give);
    WaitForSingleObject(k->give[1], INFINITE);
    UnmapViewOfFile(k->q);
    quick_close(k->give);
    mem_free(k);
    if (!started)
        MessageBeep(MB_ICONWARNING);
    return 0;
}

/* Only the screen is read here. Naming the file, encoding and writing it take far
 * longer, and a folder can be slow: all that, and the notice, is the helper's. The
 * mapping is made, the helper started and the mapping's pages touched before the
 * screen is read, while the capture waits for the GPU. */
static void quick_capture(bool window_only)
{
    POINT at = {0, 0};
    MONITORINFO mi = {sizeof mi};
    Shot sh;
    if (ov_active() || D.asking)
        return;
    GetCursorPos(&at);
    RECT area;
    if (window_only) {
        HWND front = GetAncestor(GetForegroundWindow(), GA_ROOT);
        DWORD cloaked = 0, pid = 0;
        WCHAR cls[32] = L"";
        if (front)
            GetClassNameW(front, cls, COUNTOF(cls));
        if (!front || !IsWindowVisible(front) || IsIconic(front) ||
            !GetWindowThreadProcessId(front, &pid) || pid == GetCurrentProcessId() ||
            !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW") || !lstrcmpW(cls, L"Shell_TrayWnd") ||
            (SUCCEEDED(DwmGetWindowAttribute(front, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) ||
            (FAILED(DwmGetWindowAttribute(front, DWMWA_EXTENDED_FRAME_BOUNDS, &area, sizeof area)) &&
             !GetWindowRect(front, &area))) {
            MessageBeep(MB_ICONWARNING);
            return;
        }
    } else {
        if (!GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi)) {
            MessageBeep(MB_ICONWARNING);
            return;
        }
        area = mi.rcMonitor;
    }
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    RECT vs = {vx, vy, vx + GetSystemMetrics(SM_CXVIRTUALSCREEN), vy + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    RECT r = rect_isect(area, vs);
    int w = r.right - r.left, h = r.bottom - r.top;
    QuickRun *k = w > 0 && h > 0 ? mem_alloc(sizeof *k) : NULL;
    POINT mid = window_only ? (POINT){r.left + w / 2, r.top + h / 2} : at;
    Quick *q = k ? quick_open(w, h, at, mid, k->give) : NULL;
    HANDLE th = NULL, tt[2] = {NULL, NULL};
    bool ok = false;
    if (q) {
        k->q = q;
        th = CreateThread(NULL, 0, quick_run, k, 0, NULL);
    }
    if (th) { /* from here on the view and the handles are quick_run's once the event is set */
        uint8_t *px = (uint8_t *)q + QUICK_PX;
        size_t bytes = (size_t)w * h * 4;
        /* A worker can cover a small window while its frame comes in. Two
         * help the larger maps without adding thread setup to tiny regions. */
        int touches = bytes >= (8u << 20) ? 2 : bytes >= (128u << 10) ? 1 : 0;
        size_t split = touches == 2 ? (bytes / 2) & ~(size_t)(QUICK_PX - 1) : bytes;
        Touch t[2] = {{px, split}, {px + split, bytes - split}};
        for (int i = 0; i < touches; i++)
            tt[i] = CreateThread(NULL, 0, quick_touch, &t[i], 0, NULL);
        ok = shot_take_in(&sh, &r); /* only this monitor */
        if (ok) {
            OffsetRect(&r, -sh.vx, -sh.vy);
            ok = !sh.gaps || shot_region_ready(&sh, r);
            if (ok && !quick_stream(&sh, r, px))
                shot_copy(&sh, r, (uint32_t *)px, w);
            shot_free(&sh);
        }
        if (!ok)
            q->w = 0; /* the helper writes nothing */
        for (int i = 0; i < touches; i++)
            if (tt[i]) {
                WaitForSingleObject(tt[i], INFINITE); /* done long ago as a rule; the view is theirs until then */
                CloseHandle(tt[i]);
            }
        SetEvent(k->give[1]);
        CloseHandle(th);
    } else {
        if (q)
            UnmapViewOfFile(q);
        if (k)
            quick_close(k->give);
        mem_free(k);
    }
    if (!ok)
        MessageBeep(MB_ICONWARNING);
}

/* ---- also save: a capture that was copied or pinned goes into a file as well ---- */

/* nothing was written, and no helper is there to say so */
static void also_failed(void)
{
    POINT at = {0, 0};
    GetCursorPos(&at);
    notice_corner(T(OV_SAVE_FAILED), D.cfg.save_dir, at, 4000);
}

/* the helper is started: the two handles are done with */
static DWORD WINAPI also_helper(void *give)
{
    if (!quick_helper(give))
        PostMessageW(D.hwnd, WM_APP_ALSO_FAILED, 0, 0);
    quick_close(give);
    mem_free(give);
    InterlockedDecrement(&D.helpers);
    once_check();
    return 0;
}

/* Called when the copy or the pin is done and the capture is gone, so nothing here delays them.
 * The file is written like a quick capture's, by the same helper, which speaks only when that failed.
 * x, y: the middle of where the capture was on the screen. */
void also_save(const uint32_t *px, int w, int h, int x, int y)
{
    HANDLE *give = D.cfg.also_save ? mem_alloc(2 * sizeof *give) : NULL, th = NULL;
    if (!give)
        return;
    POINT at = {0, 0};
    GetCursorPos(&at);
    Quick *q = quick_open(w, h, at, (POINT){x, y}, give);
    if (q) {
        q->quiet = 1;
        memcpy((uint8_t *)q + QUICK_PX, px, (size_t)w * h * 4);
        UnmapViewOfFile(q);
        SetEvent(give[1]);
        InterlockedIncrement(&D.helpers);
        th = CreateThread(NULL, 0, also_helper, give, 0, NULL); /* starting a process takes some milliseconds */
    }
    if (th) {
        CloseHandle(th);
        return;
    }
    if (q)
        InterlockedDecrement(&D.helpers);
    quick_close(give);
    mem_free(give);
    also_failed();
}

/* Create missing parents without treating a drive or a network share as a folder to create. */
static bool ensure_folder(WCHAR *path, int cap)
{
    if (!*path)
        return false;
    WCHAR full[MAX_PATH * 2];
    DWORD length = 0;
    if (!(path_slash(path[0]) && path_slash(path[1])) && !(path[1] == L':' && path_slash(path[2]))) {
        length = GetFullPathNameW(path, COUNTOF(full), full, NULL);
        if (!length || length >= COUNTOF(full) || length >= (DWORD)cap)
            return false;
        memcpy(path, full, (length + 1) * sizeof(WCHAR));
    }
    DWORD a = GetFileAttributesW(path);
    if (a != INVALID_FILE_ATTRIBUTES)
        return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND && error != ERROR_BAD_NETPATH)
        return false;

    if (!length)
        length = GetFullPathNameW(path, COUNTOF(full), full, NULL);
    if (!length || length >= COUNTOF(full))
        return false;
    size_t root = path_root(full, length);
    if (!root && length > 12 && wcsncmp(full, L"\\\\?\\", 4) == 0 &&
        CompareStringOrdinal(full + 4, 7, L"Volume{", 7, TRUE) == CSTR_EQUAL) {
        WCHAR *end = wcschr(full + 11, L'}');
        if (end && path_slash(end[1]))
            root = (size_t)(end + 1 - full);
    }
    if (!root)
        return false;
    WCHAR *part = full + root;
    while (path_slash(*part))
        part++;
    if (!*part) { /* GetFileAttributes may fail on a share root. */
        HANDLE h = CreateFileW(full, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        BY_HANDLE_FILE_INFORMATION info;
        bool ok = GetFileInformationByHandle(h, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        CloseHandle(h);
        return ok;
    }
    while (*part) {
        while (*part && !path_slash(*part))
            part++;
        WCHAR next = *part;
        *part = 0;
        bool ok = CreateDirectoryW(full, NULL) != FALSE;
        if (!ok) { /* It may have been created by another save. */
            a = GetFileAttributesW(full);
            ok = a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
        }
        *part = next;
        if (!ok)
            return false;
        while (path_slash(*part))
            part++;
    }
    return true;
}

/* The helper: write the file under its name, and say so in the corner (when quiet, only a failure). */
static int quick_save(const WCHAR *arg)
{
    int v[2];
    if (!parse_ints(arg, v, 2))
        return EXIT_USAGE;
    HANDLE map = (HANDLE)(INT_PTR)v[0], ready = (HANDLE)(INT_PTR)v[1];
    const Quick *header = WaitForSingleObject(ready, 10000) == WAIT_OBJECT_0 ?
                          MapViewOfFile(map, FILE_MAP_READ, 0, 0, QUICK_PX) : NULL;
    CloseHandle(ready);
    Quick q = {0};
    if (header) {
        q = *header;
        UnmapViewOfFile(header);
    }
    size_t bytes = quick_bytes(q.w, q.h);
    const uint8_t *view = bytes ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, bytes) : NULL;
    CloseHandle(map);
    if (!view) /* no pixels: the capture failed, or the mapping is incomplete */
        return EXIT_FAIL;
    q.name[COUNTOF(q.name) - 1] = 0;
    q.dir[COUNTOF(q.dir) - 1] = 0;
    WCHAR dir[MAX_PATH * 2], path[MAX_PATH * 2 + 80] = L"";
    lstrcpyW(dir, q.dir);
    bool ok = dir[0] || shell_folder(CSIDL_DESKTOPDIRECTORY, dir);
    if (ok) {
        ok = ensure_folder(dir, COUNTOF(dir));
        int n = lstrlenW(dir);
        wsprintfW(path, L"%s%s%s.png", dir, n && path_slash(dir[n - 1]) ? L"" : L"\\", q.name);
        ok = ok && image_save_next_png(path, COUNTOF(path), (const uint32_t *)(view + QUICK_PX),
                                      q.w, q.w, q.h);
    }
    if (!ok || !q.quiet)
        notice_corner(ok ? T(QUICK_SAVED) : T(OV_SAVE_FAILED), path, q.at, ok ? 2000 : 4000);
    UnmapViewOfFile(view);
    notice_wait();
    return ok ? EXIT_OK : EXIT_FAIL;
}

/* ---- the end of a capture of `capture` ------------------------------------------------------ */

/* A capture's file in the folder path (made when it is not there, with the folders above it): path becomes the file,
 * named as the settings say, with ".png". The writer claims a free name when it publishes. at: the
 * middle of the capture on the screen. False when the name does not fit in MAX_PATH * 2 characters. */
static bool folder_file(WCHAR *path, POINT at)
{
    if (!ensure_folder(path, MAX_PATH * 2))
        return false;
    WCHAR name[NAME_CAP];
    int n = lstrlenW(path);
    bool slash = n && path_slash(path[n - 1]);
    int k = file_name(name, at);
    if (n + k + (slash ? 8 : 9) > MAX_PATH * 2)
        return false;
    n += wsprintfW(path + n, slash ? L"%s" : L"\\%s", name);
    lstrcpyW(path + n, L".png");
    return true;
}

/* Did `capture` ask for outputs in place of the copy? */
static bool capture_asked(const Capture *capture) { return capture->out[0] || capture->clip || capture->pin; }

/* Tell the waiting caller what came out after the overlay or long screenshot has closed. */
static void capture_end(int how)
{
    static const WCHAR *const kHow[] = {L"cancel", L"copy", L"pin", L"save", L"text", L"long"};
    if (K.phase == CAP_NONE)
        return;
    Capture result = K;
    K.phase = CAP_NONE;
    K.waiter = NULL;
    bool asked = result.used_copy_destinations;
    if (!result.waiter)
        return;
    /* what had to come out did: each output asked for, else what the button used gives */
    bool file = asked ? result.out[0] != 0 : how == END_SAVE;
    bool clip = asked ? result.clip : how == END_COPY, pin = asked ? result.pin : how == END_PIN;
    bool ok = (!file || result.saved) && (!clip || result.copied) && (!pin || result.pinned);
    int code = how == END_CANCEL || (how == END_LONG && !result.saved && !result.copied && !result.pinned) ? EXIT_CANCELLED
               : ok ? EXIT_OK : EXIT_FAIL;
    int rw = result.r.right - result.r.left, rh = result.r.bottom - result.r.top;
    WCHAR c = (WCHAR)(L'0' + code);
    /* Even with every UTF-16 unit of the path escaped, the reply fits this
     * buffer. Finish the request with an error if the allocation fails. */
    int cap = 512 + lstrlenW(result.file) * (result.json ? 6 : 1);
    Str s = {mem_alloc((size_t)cap * sizeof(WCHAR)), 0, cap};
    WCHAR unavailable[96];
    if (!s.p) {
        unavailable[0] = L'0' + EXIT_FAIL;
        lstrcpynW(unavailable + 1, result.json ? L"{\"ok\":false}\n" : T(NO_MEMORY), COUNTOF(unavailable) - 1);
    } else {
        str_addn(&s, &c, 1);
    }
    if (s.p && result.json) {
        str_addf(&s, L"{\"ok\":%s,\"action\":\"%s\",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"file\":",
                 code == EXIT_OK ? L"true" : L"false", kHow[how], (int)result.r.left, (int)result.r.top, rw, rh);
        if (result.file[0])
            str_add_json(&s, result.file);
        else
            str_add(&s, L"null");
        str_addf(&s, L",\"saved\":%s,\"clipboard\":%s,\"pinned\":%s}\n", result.saved ? L"true" : L"false",
                 result.copied ? L"true" : L"false", result.pinned ? L"true" : L"false");
    } else if (s.p && how == END_CANCEL) {
        str_add(&s, T(CAP_CANCELLED));
    } else if (s.p) {
        if (how == END_LONG)
            str_add(&s, T(CAP_LONG));
        else
            str_addf(&s, T(CAP_SEL), rw, rh);
        if (how == END_TEXT)
            str_add(&s, T(CAP_TEXT));
        if (result.file[0])
            str_addf(&s, result.saved ? T(SAVED) : T(SAVE_FAILED), result.file);
        if (clip || result.copied)
            str_add(&s, result.copied ? T(COPIED) : T(COPY_FAILED));
        if (pin || result.pinned)
            str_add(&s, result.pinned ? T(PINNED) : T(PIN_FAILED));
    }
    WCHAR *reply = s.p ? s.p : unavailable;
    COPYDATASTRUCT cd = {IPC_DONE, (DWORD)((lstrlenW(reply) + 1) * sizeof(WCHAR)), reply};
    /* a caller that is gone (Ctrl+C, its window closed) fails at once, one that hangs is not waited for long */
    if (IsWindow(result.waiter))
        SendMessageTimeoutW(result.waiter, WM_COPYDATA, (WPARAM)D.hwnd, (LPARAM)&cd, SMTO_ABORTIFHUNG, 1000, NULL);
    str_free(&s);
}

void capture_note(int how, const WCHAR *file, bool ok)
{
    if (K.phase == CAP_NONE)
        return;
    if (how == END_LONG_EDIT) {
        if (K.phase == CAP_LONG)
            K.phase = CAP_LONG_EDIT;
        return;
    }
    if (how == END_LONG_DONE) {
        if (K.phase == CAP_LONG)
            capture_end(END_LONG);
        once_check();
        return;
    }
    if (K.phase == CAP_LONG && image_editing && how < END_LONG)
        return; /* an independent pin editor is not an output of the scrolling capture */
    if (how == END_LONG)
        K.phase = CAP_LONG;
    if (K.how != END_LONG) /* what a long screenshot gives is told with it */
        K.how = how;
    if (how == END_SAVE) {
        K.saved = ok;
        lstrcpynW(K.file, file, COUNTOF(K.file));
    } else if (how == END_COPY) {
        K.copied = ok;
    } else if (how == END_PIN) {
        K.pinned = ok;
    }
}

static RECT capture_selection(void)
{
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    if (*(int32_t *)(O + OV_PHASE) == PH_EDIT)
        return (RECT){sh->vx + sel->left, sh->vy + sel->top, sh->vx + sel->right, sh->vy + sel->bottom};
    return (RECT){0};
}

/* ov_cancel, while the selection is still there. A long screenshot tells its own end. */
void capture_closing(void)
{
    if (dirty_tools)
        PostMessageW(D.hwnd, WM_APP_SAVE_TOOLS, 0, 0);
    editor_hotkey_blur(*(HWND *)(O + OV_HWND));
    if (K.phase == CAP_LONG && !image_editing) {
        K.r = capture_selection();
        return;
    }
    if (K.phase != CAP_OPEN && K.phase != CAP_LONG_EDIT)
        return;
    if (K.phase == CAP_OPEN)
        K.r = capture_selection();
    K.phase = CAP_CLOSED;
    PostMessageW(D.hwnd, WM_APP_CAPTURE_END, 0, 0);
}

void capture_image_size(int w, int h)
{
    if (K.phase == CAP_LONG_EDIT || (K.phase == CAP_LONG && !image_editing)) {
        K.r.right = K.r.left + w;
        K.r.bottom = K.r.top + h;
    }
}

static bool capture_requested(HWND owner, const uint32_t *px, int stride, int w, int h)
{
    RECT r = K.phase == CAP_OPEN ? capture_selection() : K.r;
    POINT at = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    if (K.out[0]) {
        lstrcpyW(K.file, K.out);
        K.saved = K.folder ? folder_file(K.file, at) &&
                                 image_save_next_png(K.file, COUNTOF(K.file), px, stride, w, h)
                           : image_save(K.file, px, stride, w, h);
    }
    if (K.clip)
        K.copied = clip_put_image(owner, px, stride, w, h);
    Img im;
    if (K.pin && img_create(&im, w, h)) {
        for (int y = 0; y < h; y++)
            memcpy(im.px + (size_t)y * w, px + (size_t)y * stride, (size_t)w * sizeof(*px));
        K.pinned = pin_add(&im, r.left, r.top, false);
    }
    /* Keep the selection for a retry if every destination failed. A partial
     * success closes it and reports the outcome of each destination to the caller. */
    if (K.saved || K.copied || K.pinned) {
        capture_image_size(w, h);
        if (K.how != END_LONG)
            K.how = END_COPY;
        K.used_copy_destinations = true;
        return true;
    }
    if (K.out[0])
        notice_corner(T(OV_SAVE_FAILED), K.file, at, 4000);
    K.file[0] = 0;
    return false;
}

CaptureCopy capture_copy(HWND owner, const uint32_t *px, int stride, int w, int h)
{
    bool owns_output = K.phase == CAP_OPEN || K.phase == CAP_LONG_EDIT || (K.phase == CAP_LONG && !image_editing);
    if (owns_output && capture_asked(&K))
        return capture_requested(owner, px, stride, w, h) ? COPY_EXPLICIT : COPY_NO_OUTPUT;
    bool ok = clip_put_image(owner, px, stride, w, h);
    if (ok) {
        capture_image_size(w, h);
        capture_note(END_COPY, NULL, true);
    }
    return ok ? COPY_DEFAULT : COPY_NO_OUTPUT;
}

void capture_copied(const uint32_t *px, int w, int h, int x, int y)
{
    bool asked = K.phase == CAP_CLOSED && K.used_copy_destinations;
    if (K.phase == CAP_CLOSED)
        capture_end(K.how == END_LONG ? END_LONG : END_COPY);
    if (!asked)
        also_save(px, w, h, x, y);
}

bool capture_pin(Img *img, int x, int y, bool at_cursor)
{
    int w = img->w, h = img->h;
    bool ok = pin_add(img, x, y, at_cursor);
    if (ok) {
        capture_image_size(w, h);
        capture_note(END_PIN, NULL, true);
    }
    return ok;
}

bool capture_saved(const WCHAR *path, const uint32_t *px, int stride, int w, int h)
{
    bool ok = image_save(path, px, stride, w, h);
    if (ok) {
        capture_image_size(w, h);
        capture_note(END_SAVE, path, true);
    }
    return ok;
}

/* ---- a once process (opened for a capture, or `capture --once`) ---------------------------- */

/* Something a once process waited for may be over: the capture (with its save dialog or long screenshot), a pin, the
 * preferences window, the start of a helper that writes a file. Asked from the events that end each of them, and
 * answered from the message loop (WM_APP_CAPTURE_END), where nothing is half done. Nothing looks while it waits. */
static void once_check(void)
{
    if (D.once)
        PostMessageW(D.hwnd, WM_APP_CAPTURE_END, 1, 0);
}

static volatile LONG g_rec_busy; /* a recording is starting or running: its helper process, until it ends */
static volatile LONG g_rec_pid;  /* the helper this daemon launched */
static HANDLE g_rec_cancel; /* signaled when the daemon exits during a recording */

/* Is anything left? */
static bool once_busy(void)
{
    return K.phase != CAP_NONE || ov_active() || pin_count() || D.settings || D.helpers || g_rec_busy;
}

/* Opened by hand, as the Startup folder's shortcut opens it too, without arguments: was it that shortcut? Windows
 * names the shortcut a program was started through as the title of its start. */
static bool from_startup(void)
{
    static const int folders[2] = {CSIDL_STARTUP, CSIDL_COMMON_STARTUP};
    STARTUPINFOW si = {sizeof si};
    WCHAR dir[MAX_PATH];
    GetStartupInfoW(&si);
    for (int i = 0; i < 2 && (si.dwFlags & STARTF_TITLEISLINKNAME) && si.lpTitle; i++) {
        int n = shell_folder(folders[i], dir) ? lstrlenW(dir) : 0;
        if (n && lstrlenW(si.lpTitle) > n && si.lpTitle[n] == L'\\' &&
            CompareStringOrdinal(si.lpTitle, n, dir, n, TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

/* ---- recording: the selection, encoded through a helper ---------------------------------- */

/* What the thread that starts the recorder is given. The name and the folder come from the
 * window thread, so that the settings are read where they are changed. */
typedef struct {
    int x, y, w, h;
    POINT at;
    HANDLE stop;
    WCHAR name[NAME_CAP];
    WCHAR dir[MAX_PATH];
    bool gif;
} RecStart;

/* What that thread tells the window thread when the helper has ended. */
typedef struct {
    int code;
    POINT at;
    RecOutput output;
} RecDone;

static const WCHAR *rec_ext(int format)
{
    return format == REC_FORMAT_WMV ? L".wmv" : format == REC_FORMAT_GIF ? L".gif" : L".mp4";
}

/* The file's path: as the settings say, on the desktop when they say nothing; a second
 * recording with the same name gets a number when the helper publishes it. */
static bool rec_path(const RecStart *rs, int format, WCHAR *path, int cap)
{
    WCHAR dir[MAX_PATH * 2];
    if (rs->dir[0])
        lstrcpynW(dir, rs->dir, COUNTOF(dir));
    else if (!shell_folder(CSIDL_DESKTOPDIRECTORY, dir))
        return false;
    if (!ensure_folder(dir, COUNTOF(dir)))
        return false;
    int n = lstrlenW(dir), name = lstrlenW(rs->name);
    bool slash = n && path_slash(dir[n - 1]);
    if (n + name + (slash ? 9 : 10) >= cap)
        return false;
    wsprintfW(path, L"%s%s%s%s", dir, slash ? L"" : L"\\", rs->name, rec_ext(format));
    return true;
}

/* Starting the helper takes some milliseconds, and a folder on a network can take more:
 * neither happens in the window thread. The helper is a process, so its DXGI and Media
 * Foundation DLLs never enter this one. */
static DWORD WINAPI rec_start_thread(void *arg)
{
    RecStart *rs = arg;
    WCHAR exe[MAX_PATH], path[2 * MAX_PATH] = L"", cmd[1024];
    DWORD n = GetModuleFileNameW(NULL, exe, COUNTOF(exe));
    /* The last recorder may have saved options before its recording was discarded. */
    Config cfg;
    config_load(&cfg);
    int format = rs->gif ? REC_FORMAT_GIF : cfg.rec_format;
    bool ok = n && n < COUNTOF(exe) && rec_path(rs, format, path, COUNTOF(path));
    if (ok) {
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        HANDLE result = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(RecOutput), NULL);
        const RecOutput *out = result ? MapViewOfFile(result, FILE_MAP_READ, 0, 0, sizeof *out) : NULL;
        wsprintfW(cmd, L"\"%s\" --record %d %d %d %d \"%s\" %d %d %d %d %d %d %d", exe, rs->x, rs->y, rs->w, rs->h, path,
                  (int)(INT_PTR)rs->stop, (int)(INT_PTR)result, (int)(INT_PTR)D.hwnd,
                  cfg.recording.fps, cfg.recording.quality, cfg.recording.kbps, cfg.rec_border);
        STARTUPINFOW si = {sizeof si};
        PROCESS_INFORMATION pi;
        si.dwFlags = STARTF_FORCEOFFFEEDBACK;
        HANDLE handles[] = {rs->stop, result};
        ok = out && spawn_inheriting(exe, cmd, &si, handles, COUNTOF(handles), &pi);
        if (ok) {
            InterlockedExchange(&g_rec_pid, (LONG)pi.dwProcessId);
            PostMessageW(D.hwnd, WM_APP_REC_CHANGED, 0, 0);
            CloseHandle(pi.hThread);
            WaitForSingleObject(pi.hProcess, INFINITE);
            InterlockedExchange(&g_rec_pid, 0);
            PostMessageW(D.hwnd, WM_APP_REC_CHANGED, 0, 0);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hProcess);
            RecDone *d = mem_alloc(sizeof *d);
            if (d) {
                d->code = (int)code;
                d->at = rs->at;
                d->output = *out;
            }
            if (!PostMessageW(D.hwnd, WM_APP_REC_DONE, 0, (LPARAM)d) && d) /* without d too: the recording is over */
                mem_free(d);
        }
        if (out)
            UnmapViewOfFile(out);
        if (result)
            CloseHandle(result);
    }
    mem_free(rs);
    if (!ok)
        PostMessageW(D.hwnd, WM_APP_REC_DONE, 1, 0);
    return 0;
}

/* Called by the capture overlay (ov_show.S) with the selection in screen coordinates. */
static bool record_start(int x, int y, int w, int h, bool gif)
{
    POINT at = {x + w / 2, y + h / 2};
    if (w < 2 || h < 2)
        return false;
    if (InterlockedExchange(&g_rec_busy, 1)) { /* one recording at a time */
        notice_corner(T(REC_BUSY), L"", at, 2000);
        return false;
    }
    RecStart *rs = mem_alloc(sizeof *rs);
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE stop = rs ? CreateEventW(&sa, TRUE, FALSE, NULL) : NULL;
    if (!stop) {
        mem_free(rs);
        InterlockedExchange(&g_rec_busy, 0);
        notice_corner(T(REC_FAILED), L"", at, 4000);
        return false;
    }
    rs->x = x, rs->y = y, rs->w = w, rs->h = h;
    rs->at = at;
    rs->stop = stop;
    rs->gif = gif;
    file_name(rs->name, at);
    lstrcpynW(rs->dir, D.cfg.rec_dir[0] ? D.cfg.rec_dir : D.cfg.save_dir, COUNTOF(rs->dir));
    HANDLE th = CreateThread(NULL, 0, rec_start_thread, rs, 0, NULL);
    if (th) {
        g_rec_cancel = stop;
        CloseHandle(th);
        return true;
    }
    CloseHandle(stop);
    mem_free(rs);
    InterlockedExchange(&g_rec_busy, 0);
    notice_corner(T(REC_FAILED), L"", at, 4000);
    return false;
}

bool record_begin(int x, int y, int w, int h) { return record_start(x, y, w, h, false); }

bool record_begin_gif(int x, int y, int w, int h) { return record_start(x, y, w, h, true); }

/* ---- leaving a capture ---------------------------------------------------------------------- */

static INT_PTR CALLBACK leave_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemTextW(h, IDC_L_TEXT, image_editing ? T(LEAVE_EDIT_ASK) : T(LEAVE_ASK));
        if (D.asking == LEAVE_CLOSE)
            ShowWindow(GetDlgItem(h, IDC_L_ASK), SW_HIDE);
        else
            SetDlgItemTextW(h, IDC_L_ASK, D.asking == LEAVE_RIGHT ? T(C_EXIT_ASK_RIGHT) : T(LEAVE_KEEP));
        SetDlgItemTextW(h, IDOK, T(LEAVE_YES));
        SetDlgItemTextW(h, IDCANCEL, image_editing ? T(LEAVE_EDIT_STAY) : T(LEAVE_STAY));
        CheckDlgButton(h, IDC_L_ASK, BST_CHECKED);
        SetFocus(GetDlgItem(h, IDCANCEL));
        return FALSE; /* Enter keeps the selection unless the user focuses Leave. */
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            bool keep_asking = IsDlgButtonChecked(h, IDC_L_ASK) == BST_CHECKED;
            if (!keep_asking && D.asking != LEAVE_CLOSE) {
                bool right = D.asking == LEAVE_RIGHT;
                if (config_disable_exit_ask(right)) {
                    if (right)
                        D.cfg.exit_ask_right = false;
                    else
                        D.cfg.exit_ask = false;
                } else {
                    RECT box;
                    if (GetWindowRect(h, &box))
                        notice_corner(T(SETTINGS_SAVE_FAILED), L"", (POINT){box.left, box.top}, 3000);
                }
            }
            EndDialog(h, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* May the capture be left? The question has a box that switches it off. */
bool leave_ok(HWND owner, int source)
{
    if (D.asking)
        return false; /* it is being asked: that answer decides */
    bool ask = source == LEAVE_ESC ? D.cfg.exit_ask : source == LEAVE_RIGHT ? D.cfg.exit_ask_right
                                                                           : D.cfg.exit_ask && D.cfg.exit_ask_right;
    if (!ask)
        return true;
    D.asking = source;
    bool go = lang_dialog_box(D.inst, IDD_LEAVE, owner, leave_proc) == IDOK;
    D.asking = 0;
    return go;
}

/* The user leaves the capture: Esc, right click or the close button. */
void ov_leave(int source)
{
    DWORD session = *(DWORD *)(O + OV_SESSION);
    if (!O[OV_PICKER]) {
        if (!leave_ok(*(HWND *)(O + OV_HWND), source)) {
            ov_recover_gdi(session);
            return;
        }
        if (session != *(DWORD *)(O + OV_SESSION))
            return;
    }
    ov_cancel();
}

/* ---- the selection's position and size ----------------------------------------------------- */

static const short kPresets[][2] = {{1920, 1080}, {1600, 900}, {1280, 720}, {1080, 1080},
                                    {1024, 768},  {800, 600},  {640, 480}};
static int g_size[4]; /* x, y, w, h on the screen: the dialog's start, and what it was confirmed with */

/* A number typed into the dialog, with spaces around it and a minus sign. Past a million it is a million, which the
 * clamp makes what fits. False when there is none. */
static bool size_num(const WCHAR *s, int *v)
{
    while (*s == L' ')
        s++;
    bool neg = *s == L'-';
    if (neg)
        s++;
    if (*s < L'0' || *s > L'9')
        return false;
    int x = 0;
    while (*s >= L'0' && *s <= L'9') {
        x = x * 10 + (*s++ - L'0');
        if (x > 1000000)
            x = 1000000;
    }
    while (*s == L' ')
        s++;
    if (*s)
        return false;
    *v = neg ? -x : x;
    return true;
}

/* x, y, w, h on the screen, as `capture --rect` takes them, as a selection of the overlay, which covers vw x vh from
 * vx, vy: at least 1 x 1 as the handles leave it, at most all of it, and moved back where it reaches past an edge. */
static RECT size_clamp(const int *v, int vx, int vy, int vw, int vh)
{
    int w = v[2] < 1 ? 1 : v[2] > vw ? vw : v[2];
    int h = v[3] < 1 ? 1 : v[3] > vh ? vh : v[3];
    int x = v[0] - vx, y = v[1] - vy;
    x = x < 0 ? 0 : x > vw - w ? vw - w : x;
    y = y < 0 ? 0 : y > vh - h ? vh - h : y;
    return (RECT){x, y, x + w, y + h};
}

static INT_PTR CALLBACK size_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const int ids[4] = {IDC_SZ_X, IDC_SZ_Y, IDC_SZ_W, IDC_SZ_H};
    WCHAR t[24];
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SetWindowTextW(h, T(SC_SIZE));
        SetDlgItemTextW(h, IDC_SZ_POS, T(SZ_POS));
        SetDlgItemTextW(h, IDC_SZ_SIZE, T(SZ_SIZE));
        SetDlgItemTextW(h, IDC_SZ_BY, L"\x00D7");
        SetDlgItemTextW(h, IDC_SZ_PRESET_LABEL, T(SZ_PRESET));
        SetDlgItemTextW(h, IDOK, T(OK_BTN));
        SetDlgItemTextW(h, IDCANCEL, T(O_CANCEL_BTN));
        for (int i = 0; i < 4; i++)
            SetDlgItemInt(h, ids[i], (UINT)g_size[i], TRUE);
        for (int i = 0; i < COUNTOF(kPresets); i++) {
            wsprintfW(t, L"%d \x00D7 %d", kPresets[i][0], kPresets[i][1]);
            SendDlgItemMessageW(h, IDC_SZ_PRESET, CB_ADDSTRING, 0, (LPARAM)t);
        }
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_SZ_PRESET && HIWORD(wp) == CBN_SELCHANGE) { /* its width and height; the place stays */
            int i = (int)SendDlgItemMessageW(h, IDC_SZ_PRESET, CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < COUNTOF(kPresets)) {
                SetDlgItemInt(h, IDC_SZ_W, (UINT)kPresets[i][0], FALSE);
                SetDlgItemInt(h, IDC_SZ_H, (UINT)kPresets[i][1], FALSE);
            }
            return TRUE;
        }
        if (LOWORD(wp) == IDOK) /* a box without a number keeps what it had */
            for (int i = 0; i < 4; i++) {
                GetDlgItemTextW(h, ids[i], t, COUNTOF(t));
                size_num(t, &g_size[i]);
            }
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            EndDialog(h, LOWORD(wp));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* The capture's dialog for the selection's position and size (Ctrl+R, a click on the size label), above the overlay.
 * It starts from the selection; while choosing, from the window in the highlight, else the monitor under the cursor.
 * True when it is confirmed: r is then the selection, in the overlay's coordinates, for the overlay to take. */
bool size_ask(RECT *r)
{
    if (image_editing)
        return false;
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *hl = (const RECT *)(O + OV_HL);
    if (D.asking)
        return false;
    if (*(int32_t *)(O + OV_PHASE) == PH_EDIT) {
        *r = *(const RECT *)(O + OV_SEL);
    } else if (hl->right > hl->left && hl->bottom > hl->top) {
        *r = *hl;
    } else {
        POINT at = *(const POINT *)(O + OV_CUR);
        MONITORINFO mi = {sizeof mi};
        at.x += sh->vx, at.y += sh->vy;
        GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST), &mi);
        *r = mi.rcMonitor;
        OffsetRect(r, -sh->vx, -sh->vy);
    }
    g_size[0] = sh->vx + r->left, g_size[1] = sh->vy + r->top;
    g_size[2] = r->right - r->left, g_size[3] = r->bottom - r->top;
    D.asking = -1; /* the hotkeys wait for it, as for the question before leaving */
    bool ok = lang_dialog_box(D.inst, IDD_SIZE, *(HWND *)(O + OV_HWND), size_proc) == IDOK;
    D.asking = 0;
    if (!ok || !ov_active())
        return false;
    *r = size_clamp(g_size, sh->vx, sh->vy, sh->vw, sh->vh);
    return true;
}

/* ---- the tray menu ------------------------------------------------------------------------- */

/* The capture toolbar calls this only after a click or a keyboard menu request. */
typedef struct { int id; RECT rect; } ToolbarItem;
_Static_assert(sizeof(ToolbarItem) == ITEM_BYTES, "toolbar item layout");
int tb_items(const void *visual, ToolbarItem *items);
void on_button(int id);
void on_mouse_move(POINT p, int repaint);
void refresh(void);
#include "annotation_size.inc"
#include "mosaic.inc"

int marker_opacity_menu(int alpha)
{
    static const int percent[] = {25, 50, 75, 90, 100};
    ToolbarItem items[BAR_ITEM_CAP];
    int count = tb_items(O + OV_VIS, items);
    for (int i = 0; i < count; ++i) {
        if (items[i].id != B_OPACITY) continue;
        HMENU menu = CreatePopupMenu();
        if (!menu) return 0;
        for (int j = 0; j < COUNTOF(percent); ++j) {
            int value = (percent[j]*255 + 50)/100;
            WCHAR text[8];
            wsprintfW(text, L"&%d%%", percent[j]);
            AppendMenuW(menu, MF_STRING | (alpha == value ? MF_CHECKED : 0), value, text);
        }
        HWND window = *(HWND *)(O + OV_HWND);
        TPMPARAMS anchor = {sizeof anchor, items[i].rect};
        MapWindowPoints(window, NULL, (POINT *)&anchor.rcExclude, 2);
        int value = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_VERTICAL,
                                     anchor.rcExclude.left, anchor.rcExclude.bottom, window, &anchor);
        DestroyMenu(menu);
        return value;
    }
    return 0;
}

HCURSOR picker_cursor(void)
{
    UINT dpi = GetDpiForWindow(*(HWND *)(O + OV_HWND));
    int side = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    static HCURSOR cursor;
    static int previous;
    if (!cursor || previous != side) {
        HCURSOR next = LoadImageW(D.inst, MAKEINTRESOURCEW(301), IMAGE_CURSOR, side, side, 0);
        if (next) {
            HCURSOR old = cursor;
            cursor = next;
            previous = side;
            if (old) {
                if (GetCursor() == old)
                    SetCursor(cursor);
                DestroyCursor(old);
            }
        }
    }
    return cursor ? cursor : LoadCursorW(NULL, IDC_CROSS);
}
void picker_copied(const WCHAR *value)
{
    picker_feedback = 1;
    lstrcpynW(picked_value, value, COUNTOF(picked_value));
    SetTimer(*(HWND *)(O + OV_HWND), 95, 950, NULL);
}
const WCHAR *picker_hint(void)
{
    static WCHAR msg[80];
    if (!picker_feedback)
        return T(P_PICK_SHORT);
    wsprintfW(msg, L"%s  %s", T(P_COPIED), picked_value);
    return msg;
}
void picker_readout(unsigned rgb, WCHAR *first, WCHAR *second)
{
    wsprintfW(first, L"#%06X", rgb & 0xffffff);
    wsprintfW(second, L"RGB  %u, %u, %u", (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}
/* Geometry, rendering and hit testing consume the same visible order. */
static const signed char bar_order[] = {
    T_RECT, T_LINE, T_PEN, T_MOSAIC, T_TEXT, T_NUMBER, T_SPOT, T_LENS,
    -1, B_UNDO, B_REDO, -1, B_LONG, B_REC, B_GIF, B_OCR, B_OCRCOPY, B_PIN, B_SAVE, B_CLOSE, B_OK
};
_Static_assert(COUNTOF(bar_order) == TB_ITEMS, "toolbar capacity");
signed char capture_order[TB_ITEMS];
int capture_count;
static int order_mode = -1;
static bool order_dirty;
static unsigned short capture_order_age;
extern int ovp_scale_key;

unsigned toolbar_visual_stamp(void)
{
    return (capture_order_age << 3) | ov_toolbar_stroke_style(session_tools[TOOL_STROKE]);
}

void invalidate_capture_order(void)
{
    order_dirty = true;
}

void prepare_capture_order(void)
{
    bool can_record = !image_editing && !g_rec_busy;
    int mode = (ocr_there ? 1 : 0) | (image_editing ? 2 : 0) | (can_record ? 4 : 0);
    if (!order_dirty && mode == order_mode)
        return;
    order_dirty = false;
    if (mode != order_mode) {
        order_mode = mode;
        ovp_scale_key = -1;
    }
    ++capture_order_age;
    capture_count = 0;
    for (int i = 0; i < TB_ITEMS; ++i) {
        int id = bar_order[i];
        if (((id == B_OCR || id == B_OCRCOPY) && !ocr_there) ||
            (id == B_LONG && image_editing) || ((id == B_REC || id == B_GIF) && !can_record))
            continue;
        if (i < 3) id = session_tools[i];
        capture_order[capture_count++] = id;
    }
}

/* Both input and painting enumerate these same rectangles. The second row starts
 * at the tool/action boundary, anchored to the monitor rather than the selection. */
int capture_bar_items(const unsigned char *v, ToolbarItem *items)
{
    const RECT *bar = (const RECT *)(v + VIS_TB);
    int pad = v[VIS_HANDLES + 2], size = v[VIS_HANDLES + 1], gap = v[VIS_HANDLES + 3];
    int x = bar->left + pad, y = bar->top + pad, n = 0;
    prepare_capture_order();
    for (int i = 0; i < capture_count; i++) {
        int id = capture_order[i];
        if (id == -1) {
            if (v[VIS_BAR_ROWS] == 2 && y == bar->top + pad) {
                x = bar->left + pad;
                y += size;
            } else
                x += gap;
        } else {
            int right = x + size;
            items[n++] = (ToolbarItem){id, {x, y, right, y + size}};
            x = right;
        }
    }
    return n;
}
int capture_bar_hit(int x, int y)
{
    ToolbarItem items[TB_ITEMS];
    int n = capture_bar_items(O + OV_VIS, items);
    for (int i = 0; i < n; i++)
        if (x >= items[i].rect.left && x < items[i].rect.right && y >= items[i].rect.top && y < items[i].rect.bottom)
            return items[i].id;
    return -1;
}

/* Only a visible dropdown owns a DIB. The menu supplies capture, monitor-edge
 * placement and keyboard navigation; the icons use the same rasterizer as the bar. */
Img menu_cell; /* its bitmap also suppresses overlay hints during the menu's modal loop */
static int menu_checked;
extern const WCHAR *toolbar_override[B_LAST + 1];
enum { STROKE_MENU_FIRST = 100, STROKE_CHOICES = 9 };

static void variant_preview(const Surf *s, int id, RECT r, uint32_t ink)
{
    if (id >= STROKE_MENU_FIRST) {
        ov_stroke_preview(s, id - STROKE_MENU_FIRST, &r, ink);
        return;
    }
    float size = (r.bottom - r.top) * .64f;
    d_icon(s, id == T_STAR ? IC_STAR : IC_RECT + id - T_RECT, (r.left + r.right - size) * .5f,
           (r.top + r.bottom - size) * .5f, size, ink);
}

void toolbar_variant_button(const Surf *s, const RECT *r)
{
    int tool = prop_tool();
    float size = r->bottom - r->top, x = r->right - size * .21f, y = r->top + size * .53f;
    float arm = size * .094f;
    float points[] = {x - arm, y - arm * .5f, x, y + arm * .5f, x + arm, y - arm * .5f};
    uint32_t fg = ui_pal[P_ICON];
    RECT sample = *r;
    sample.left += (int)(size * .23f);
    sample.right -= (int)(size * .53f);
    if (tool == T_LINE || tool == T_ARROW) tool = STROKE_MENU_FIRST + ov_stroke_choice(tool);
    variant_preview(s, tool, sample, fg);
    d_polyline(s, points, 3, MAXI(1.f, arm * .48f), fg, 255, false);
}

static const WCHAR *menu_name(int id, WCHAR *name)
{
    if (id >= STROKE_MENU_FIRST) {
        int i = id - STROKE_MENU_FIRST;
        const WCHAR *pattern = g_tr[S_STROKE_SOLID + i % 3];
        if (i < 3) return pattern;
        wsprintfW(name, L"%s, %s", i < 6 ? T(ARROW_TAPER) : T(ARROW_EVEN), pattern);
        return name;
    }
    if (id <= B_LAST && toolbar_override[id]) return toolbar_override[id];
    return g_tr[S_TIP_TOOL1 + id - T_RECT];
}

LRESULT toolbar_menu_message(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INITMENUPOPUP) {
        /* Mouse-opened menus follow the pointer. A keyboard-opened menu
         * needs an initial focus before Windows can move between columns. */
        if (menu_cell.bmp && ov_int(OV_KEY_FOCUS)) {
            PostMessageW(h, WM_KEYDOWN, VK_DOWN, 1);
            for (int i = 0; i < menu_checked; ++i)
                PostMessageW(h, WM_KEYDOWN, VK_DOWN, 1);
        }
        return 0;
    }
    if (menu_cell.bmp && l && ((MEASUREITEMSTRUCT *)l)->CtlType == ODT_MENU) {
        if (msg == WM_MEASUREITEM) {
            MEASUREITEMSTRUCT *m = (MEASUREITEMSTRUCT *)l;
            /* A native menu column also includes its own horizontal margins. */
            m->itemHeight = menu_cell.h;
            int margin = GetSystemMetricsForDpi(SM_CXMENUCHECK, GetDpiForWindow(h)) + GetSystemMetrics(SM_CXDLGFRAME);
            m->itemWidth = MAXI(1, menu_cell.w - margin);
        } else {
            DRAWITEMSTRUCT *m = (DRAWITEMSTRUCT *)l;
            Surf s = surf_img(&menu_cell, 0, 0);
            int checked = m->itemState & ODS_CHECKED, size = menu_cell.h, width = menu_cell.w;
            uint32_t bg = ui_pal[checked ? P_ON : m->itemState & ODS_SELECTED ? P_HOVER : P_BG];
            uint32_t fg = ui_pal[P_ICON];
            d_fill(&s, (RECT){0,0,width,size}, bg);
            variant_preview(&s, m->itemID, (RECT){size / 4, 0, width - size / 4, size}, fg);
            /* Windows adds menu-column margins on some themes. */
            COLORREF old = SetDCBrushColor(m->hDC, RGB(bg >> 16, bg >> 8, bg));
            FillRect(m->hDC, &m->rcItem, GetStockObject(DC_BRUSH));
            SetDCBrushColor(m->hDC, old);
            int blit = MINI(width, m->rcItem.right - m->rcItem.left);
            BitBlt(m->hDC, (m->rcItem.left + m->rcItem.right - blit) / 2,
                   (m->rcItem.top + m->rcItem.bottom - size) / 2, blit, size, menu_cell.dc, (width - blit) / 2, 0, SRCCOPY);
            GdiFlush(); /* the next native item reuses these source pixels */
        }
        return TRUE;
    }
    return DefWindowProcW(h, msg, w, l);
}

static int track_variants(HWND owner, HMENU menu, RECT anchor)
{
    const BYTE *vis = O + OV_VIS;
    const RECT *main_bar = (const RECT *)(vis + VIS_TB);
    RECT bars, selection = *(RECT *)(O + OV_SEL);
    bool above = anchor.top < main_bar->top;
    UnionRect(&bars, main_bar, (const RECT *)(vis + VIS_PB));
    MapWindowPoints(owner, NULL, (POINT *)&bars, 2);
    MapWindowPoints(owner, NULL, (POINT *)&anchor, 2);
    MapWindowPoints(owner, NULL, (POINT *)&selection, 2);
    MONITORINFO mi = {.cbSize = sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &mi))
        return 0;
    UINT dpi = GetDpiForWindow(owner);
    int frame = 2 * GetSystemMetricsForDpi(SM_CYEDGE, dpi);
    int count = GetMenuItemCount(menu);
    int height = count * menu_cell.h + frame;
    int width = menu_cell.w + frame;
    int x = CLAMPI(anchor.left, mi.rcWork.left, MAXI(mi.rcWork.left, mi.rcWork.right - width));
    int top = MAXI(0, bars.top - mi.rcWork.top), bottom = MAXI(0, mi.rcWork.bottom - bars.bottom);
    int scroll = 2 * GetSystemMetricsForDpi(SM_CYVSCROLL, dpi);
    int top_rows = top >= height ? count : MAXI(0, top-frame-scroll) / menu_cell.h;
    int bottom_rows = bottom >= height ? count : MAXI(0, bottom-frame-scroll) / menu_cell.h;
    if (top_rows != bottom_rows) above = top_rows > bottom_rows;
    else if (!top_rows && top != bottom) above = top > bottom;
    else {
        /* If both sides expose the same number of choices, preserve the selection
         * and its resize handles; break a tie towards the outside of the property row. */
        InflateRect(&selection, frame, frame);
        if (selection.right > x && selection.left < x + width) {
            int over_top = MAXI(0, MINI(selection.bottom, bars.top) - MAXI(selection.top, bars.top-MINI(top,height)));
            int over_bottom = MAXI(0, MINI(selection.bottom, bars.bottom+MINI(bottom,height)) - MAXI(selection.top, bars.bottom));
            if (over_top != over_bottom) above = over_top < over_bottom;
        }
    }
    int room = above ? top : bottom;
    if (room < height) {
        /* Windows provides the scroll arrows. Leave enough room for one visible
         * entry even when a very short work area cannot accommodate both bars. */
        int minimum = menu_cell.h + scroll;
        MENUINFO limit = {.cbSize = sizeof limit, .fMask = MIM_MAXHEIGHT, .cyMax = MAXI(minimum, room - frame)};
        SetMenuInfo(menu, &limit);
    }
    KillTimer(owner, TIMER_TIP);
    *(int *)(O + OV_HOVER) = *(int *)(O + OV_TIP) = 0;
    refresh();
    UpdateWindow(owner);
    return TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | (above ? TPM_BOTTOMALIGN : TPM_TOPALIGN),
                            x, above ? bars.top : bars.bottom, owner, NULL);
}

void toolbar_popup(void)
{
    ToolbarItem items[BAR_ITEM_CAP];
    int current = prop_tool(), group = tool_group_index(current), i = 0;
    if (group < 0 || menu_cell.bmp) return;
    int n = tb_items(O + OV_VIS, items);
    while (i < n && items[i].id != B_VARIANTS) ++i;
    if (i == n) return;
    RECT r = items[i].rect;
    bool strokes = group == TOOL_STROKE;
    if (strokes) current = STROKE_MENU_FIRST + ov_stroke_choice(current);
    int size = r.bottom - r.top;
    if (!img_create(&menu_cell, r.right - r.left, size)) return;
    HMENU menu = CreatePopupMenu();
    int cmd = 0, session = ov_int(OV_SESSION);
    if (menu) {
        uint32_t bg = ui_pal[P_BG];
        HBRUSH back = CreateSolidBrush(RGB(bg >> 16, bg >> 8, bg));
        MENUINFO info = {.cbSize = sizeof info, .fMask = MIM_STYLE | MIM_BACKGROUND,
                         .dwStyle = MNS_NOCHECK, .hbrBack = back};
        SetMenuInfo(menu, &info);
        MSAAMENUINFO names[STROKE_CHOICES];
        WCHAR stroke_names[6][96];
        menu_checked = 0;
        for (int j = 0; j < (strokes ? STROKE_CHOICES : 3); ++j) {
            int id = strokes ? STROKE_MENU_FIRST + j : group_tools[group][j];
            if (!id) break;
            if (id == current) menu_checked = j;
            const WCHAR *name = menu_name(id, strokes && j >= 3 ? stroke_names[j - 3] : NULL);
            names[j] = (MSAAMENUINFO){MSAA_MENU_SIG, lstrlenW(name), (LPWSTR)name};
            MENUITEMINFOW item = {.cbSize = sizeof item, .fMask = MIIM_ID | MIIM_FTYPE | MIIM_STATE | MIIM_DATA,
                .wID = id, .fType = MFT_OWNERDRAW,
                .fState = id == current ? MFS_CHECKED : 0, .dwItemData = (ULONG_PTR)&names[j]};
            InsertMenuItemW(menu, j, TRUE, &item);
        }
        HWND owner = *(HWND *)(O + OV_HWND);
        cmd = track_variants(owner, menu, r);
        DestroyMenu(menu);
        if (back) DeleteObject(back);
    }
    img_destroy(&menu_cell);
    if (!ov_active() || session != ov_int(OV_SESSION) || ov_int(OV_PHASE) != PH_EDIT) return;
    POINT mouse;
    HWND owner = *(HWND *)(O + OV_HWND);
    if (GetCursorPos(&mouse) && ScreenToClient(owner, &mouse))
        on_mouse_move(mouse, 0);
    if (!cmd) return;
    if (strokes) {
        int choice = cmd - STROKE_MENU_FIRST;
        if (!ov_stroke_choose(choice)) return;
        cmd = choice < 3 ? T_LINE : T_ARROW;
    } else if (!ov_shape_or_brush_choose(cmd)) return;
    /* Property choices edit within the displayed family. Keep the edited
     * annotation selected; a freshly finished brush stays free to draw over. */
    *(int *)(O + OV_TOOL) = cmd;
    toolbar_remember(cmd);
}

static bool toolbar_enabled(int id)
{
    if (id == B_FINE && size_tool() == T_LENS && lens_slider_max() <= 0)
        return false;
    uint64_t key = *(const uint64_t *)(O + OV_VIS + VIS_TB_KEY);
    return ((id != B_REC && id != B_GIF) || !g_rec_busy) &&
           ((id != B_UNDO && id != B_REDO && id != B_FRONT && id != B_BACK) || (key & (UINT64_C(1) << (id + 4))));
}

/* The first press of a Windows double-click is delivered as a normal click.
 * Roll back only the point mark that this press put on previously empty canvas. */
void undo(void);
void text_end(bool keep);
static struct { int tool, session, ops, count; POINT at; } point_click;

void remember_point_tool(POINT at)
{
    int tool = ov_int(OV_TOOL);
    point_click.tool = T_NONE;
    if ((tool != T_NUMBER && tool != T_PEN && tool != T_MARKER && tool != T_TEXT) ||
        O[OV_TE_ON])
        return;
    point_click.tool = tool;
    point_click.at = at;
    point_click.session = ov_int(OV_SESSION);
    point_click.ops = ov_int(OV_NOPS);
    point_click.count = ov_int(OV_NANN);
}

void unwind_point_tool(POINT at)
{
    int tool = point_click.tool;
    point_click.tool = T_NONE;
    if (!tool || tool != ov_int(OV_TOOL) || point_click.session != ov_int(OV_SESSION) ||
        abs(at.x - point_click.at.x) > GetSystemMetrics(SM_CXDOUBLECLK) ||
        abs(at.y - point_click.at.y) > GetSystemMetrics(SM_CYDOUBLECLK))
        return;
    if (tool == T_TEXT) {
        if (O[OV_TE_ON] && !ov_int(OV_TE_LEN) && !ov_int(OV_TE_EDIT1))
            text_end(false);
        return;
    }
    if (ov_int(OV_NOPS) != point_click.ops + 1 || ov_int(OV_NANN) != point_click.count + 1)
        return;
    const uint8_t *a = *(uint8_t **)(O + OV_ANN) + (size_t)point_click.count * AN_BYTES;
    if (*(const int *)(a + AN_TOOL) != tool)
        return;
    const POINT *pts = *(const POINT *const *)(a + AN_PT);
    for (int i = 1; i < *(const int *)(a + AN_NPT); ++i)
        if (pts[i].x != pts[0].x || pts[i].y != pts[0].y)
            return;
    undo();
}

static struct { POINT grab, origin, position; int session; bool moved, placed; } toolbars;

void toolbar_drag_begin(POINT p)
{
    RECT *bar = (RECT *)(O + OV_VIS + VIS_TB);
    toolbars.grab = p;
    toolbars.origin = (POINT){bar->left, bar->top};
    toolbars.moved = false;
}

bool toolbar_drag_to(POINT p)
{
    int dx = p.x - toolbars.grab.x, dy = p.y - toolbars.grab.y;
    if (!toolbars.moved && abs(dx) < GetSystemMetrics(SM_CXDRAG) && abs(dy) < GetSystemMetrics(SM_CYDRAG))
        return false;
    toolbars.session = ov_int(OV_SESSION);
    toolbars.position = (POINT){toolbars.origin.x + dx, toolbars.origin.y + dy};
    toolbars.placed = toolbars.moved = true;
    *(int *)(O + OV_DRAG) = DR_BAR;
    *(int *)(O + OV_BTN_DOWN) = *(int *)(O + OV_HOVER) = *(int *)(O + OV_TIP) = 0;
    return true;
}

void toolbar_apply_position(uint8_t *visual, const RECT *bounds)
{
    if (!toolbars.placed || toolbars.session != ov_int(OV_SESSION))
        return;
    RECT *bar = (RECT *)(visual + VIS_TB), *props = (RECT *)(visual + VIS_PB);
    RECT group = *bar;
    bool has_props = props->right > props->left;
    if (has_props)
        UnionRect(&group, bar, props);
    int dx = CLAMPI(toolbars.position.x - bar->left, bounds->left - group.left,
                    MAXI(bounds->left - group.left, bounds->right - group.right));
    int dy = CLAMPI(toolbars.position.y - bar->top, bounds->top - group.top,
                    MAXI(bounds->top - group.top, bounds->bottom - group.bottom));
    OffsetRect(bar, dx, dy);
    if (has_props)
        OffsetRect(props, dx, dy);
}

static void toolbar_step(bool backward)
{
    ToolbarItem items[BAR_ITEM_CAP];
    int *focus = (int *)(O + OV_KEY_FOCUS);
    int count = tb_items(O + OV_VIS, items), slot = 0;
    while (slot < count && items[slot].id != *focus)
        slot++;
    if (slot == count)
        slot = backward ? 0 : -1;
    for (int i = 0; i < count; i++) {
        slot += backward ? -1 : 1;
        if (slot < 0)
            slot = count - 1;
        else if (slot == count)
            slot = 0;
        if (toolbar_enabled(items[slot].id)) {
            *focus = items[slot].id;
            refresh();
            return;
        }
    }
}

bool overlay_toolbar_key(UINT key, bool backward, bool repeated)
{
    if (*(int *)(O + OV_PHASE) != PH_EDIT || *(int *)(O + OV_DRAG) != DR_NONE)
        return false;
    if (key == VK_TAB) {
        toolbar_step(backward);
        return true;
    }
    int id = *(int *)(O + OV_KEY_FOCUS);
    if (!id)
        return false;
    if (key == VK_DOWN) {
        int group = tool_group_index(id);
        if (group >= 0) {
            if (group != tool_group_index(prop_tool())) {
                if (repeated) return true;
                on_button(id);
            }
            *(int *)(O + OV_KEY_FOCUS) = id = B_VARIANTS;
        } else if (id != B_VARIANTS)
            return false;
    }
    if (id == B_FINE) {
        if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END) {
            int tool = size_tool();
            int step = tool == T_LENS ? LENS_STEP : 1;
            int value = key == VK_HOME ? size_min(tool) : key == VK_END ? size_max(tool)
                                                                        : size_value() + (key == VK_RIGHT ? step : -step);
            adjust_size(value, -1);
            refresh();
        }
        return true;
    }
    if (!repeated && toolbar_enabled(id)) {
        DWORD session = *(DWORD *)(O + OV_SESSION);
        on_button(id);
        if (ov_active() && session == *(DWORD *)(O + OV_SESSION) && !toolbar_enabled(id))
            toolbar_step(false);
    }
    return true;
}

const WCHAR *toolbar_override[B_LAST + 1];
extern unsigned char toolbar_tip_valid[64];
static void update_toolbar_labels(const Config *cfg)
{
    static WCHAR labels[BK_COUNT][128];
    static const BYTE ids[BK_COUNT] = {
        [BK_COPY] = B_OK,          [BK_SAVE] = B_SAVE, [BK_PIN] = B_PIN,         [BK_OCR] = B_OCR,
        [BK_OCR_COPY] = B_OCRCOPY, [BK_LONG] = B_LONG, [BK_RECORD] = B_REC,      [BK_GIF] = B_GIF,
        [BK_UNDO] = B_UNDO,
        [BK_REDO] = B_REDO,        [BK_RECT] = T_RECT, [BK_ELLIPSE] = T_ELLIPSE, [BK_LINE] = T_LINE,
        [BK_ARROW] = T_ARROW,      [BK_PEN] = T_PEN,   [BK_MARKER] = T_MARKER,   [BK_MOSAIC] = T_MOSAIC,
        [BK_NUMBER] = T_NUMBER,    [BK_TEXT] = T_TEXT, [BK_SPOT] = T_SPOT,       [BK_LENS] = T_LENS};
    for (int i = 0; i < BK_COUNT; i++) {
        int id = ids[i];
        if (!id)
            continue;
        Binding b = cfg->builtin[i];
        if (b.mod == builtin_defaults[i].mod && b.vk == builtin_defaults[i].vk) {
            if (toolbar_override[id])
                toolbar_tip_valid[id] = 0;
            toolbar_override[id] = NULL;
            continue;
        }
        int text = id >= B_UNDO ? S_TIP_UNDO + id - B_UNDO : S_TIP_TOOL1 + id - T_RECT;
        WCHAR *label = labels[i];
        lstrcpynW(label, g_tr[text], 72);
        WCHAR *cut = wcsstr(label, L"  ");
        if (cut)
            *cut = 0;
        if (b.vk) {
            lstrcatW(label, L"  ");
            hotkey_format(b.mod, b.vk, label + lstrlenW(label));
        }
        toolbar_override[id] = label;
        toolbar_tip_valid[id] = 0;
    }
}
static void capture_menu_item(HMENU menu, int id, int text, UINT state)
{
    WCHAR label[128];
    lstrcpynW(label, id >= 0 && id <= B_LAST && toolbar_override[id] ? toolbar_override[id] : g_tr[text],
              COUNTOF(label));
    for (WCHAR *p = label; p[0] && p[1]; ++p) {
        if (p[0] == L' ' && p[1] == L' ') {
            *p = L'\t';
            memmove(p + 1, p + 2, (lstrlenW(p + 2) + 1) * sizeof *p);
            break;
        }
    }
    AppendMenuW(menu, MF_STRING | state, (UINT)id, label);
}

bool overlay_popup_active(HWND owner)
{
    GUITHREADINFO mode = {sizeof mode};
    if (GetGUIThreadInfo(GetCurrentThreadId(), &mode) && (mode.flags & (GUI_INMENUMODE | GUI_POPUPMENUMODE)))
        return true;
    HWND popup = GetWindow(owner, GW_ENABLEDPOPUP);
    return popup && popup != owner;
}

/* Zero means unbound. A matched command is its bindings.def index plus one. */
Binding scroll_save_binding(void)
{
    return D.cfg.builtin[BK_SAVE];
}

unsigned editor_binding(UINT key, UINT mods)
{
    if (GetKeyState(VK_MENU) < 0)
        mods |= MOD_ALT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0)
        return 0;
    return find_binding(&D.cfg, key, mods);
}

int overlay_more(void)
{
    if (*(int *)(O + OV_PHASE) != PH_EDIT || *(int *)(O + OV_DRAG) != DR_NONE)
        return 0;
    HWND owner = *(HWND *)(O + OV_HWND);
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return 0;
    static const uint8_t tools[] = {T_ELLIPSE, T_LINE, T_MARKER, T_NUMBER, T_SPOT, T_LENS};
    int tool = *(int *)(O + OV_TOOL);
    for (int i = 0; i < COUNTOF(tools); ++i)
        capture_menu_item(menu, tools[i], S_TIP_TOOL1 + tools[i] - T_RECT, tool == tools[i] ? MF_CHECKED : 0);

    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    bool can_redo = *(int *)(O + OV_NOPS) < *(int *)(O + OV_NOPS_ALL);
    capture_menu_item(menu, B_REDO, S_TIP_REDO, can_redo ? 0 : MF_GRAYED);
    if (!image_editing || ocr_there) {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        if (ocr_there) {
            capture_menu_item(menu, B_OCR, S_TIP_OCR, 0);
            capture_menu_item(menu, B_OCRCOPY, S_TIP_OCRCOPY, 0);
        }
        if (!image_editing) {
            capture_menu_item(menu, B_LONG, S_TIP_LONG, 0);
            capture_menu_item(menu, B_REC, S_TIP_REC, g_rec_busy ? MF_GRAYED : 0);
        }
    }

    TPMPARAMS position = {sizeof position, *(RECT *)(O + OV_VIS + VIS_TB)};
    MapWindowPoints(owner, NULL, (POINT *)&position.rcExclude, 2);
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    int x = align ? position.rcExclude.right : position.rcExclude.left;
    int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_VERTICAL | align,
                               x, position.rcExclude.bottom, owner, &position);
    DestroyMenu(menu);
    return ov_active() && *(int *)(O + OV_PHASE) == PH_EDIT ? cmd : 0;
}

enum {
    TM_CAPTURE = 1,
    TM_PIN,
    TM_PICK,
    TM_GIF,
    TM_RECORD,
    TM_TOGGLE,
    TM_CLOSE_PINS,
    TM_DISABLE_HK,
    TM_SETTINGS,
    TM_HELP,
    TM_EXIT,
    TM_REC_PAUSE,
    TM_REC_RESUME,
    TM_REC_END
};

/* Private copies and --once processes can record on the same desktop. */
static HWND tray_recorder(void)
{
    DWORD pid = (DWORD)InterlockedCompareExchange(&g_rec_pid, 0, 0);
    HWND h = NULL;
    if (!pid)
        return NULL;
    while ((h = FindWindowExW(NULL, h, REC_CLASS, NULL))) {
        DWORD owner = 0;
        GetWindowThreadProcessId(h, &owner);
        if (owner == pid)
            return h;
    }
    return NULL;
}

static int tray_rec_state(HWND h)
{
    return h ? (int)(INT_PTR)GetPropW(h, REC_STATE_PROP) : REC_IDLE;
}

static int tray_menu_rec_state = -1; /* snapshot while TrackPopupMenu runs */

static void menu_item(HMENU m, UINT id, const WCHAR *text, int hk, bool enabled)
{
    WCHAR t[96];
    if (hk && D.hk[hk].vk)
        wsprintfW(t, L"%s\t%s", text, D.hk[hk].text);
    else
        lstrcpynW(t, text, COUNTOF(t));
    AppendMenuW(m, MF_STRING | (enabled ? 0 : MF_GRAYED), id, t);
}

static void tray_menu(POINT at)
{
    if (tray_menu_rec_state != -1)
        return;
    HMENU m = CreatePopupMenu();
    if (!m)
        return;
    menu_item(m, TM_CAPTURE, T(M_CAPTURE), HK_CAPTURE, true);
    menu_item(m, TM_PIN, T(M_PIN), HK_PIN, true);
    menu_item(m, TM_PICK, T(SC_PICKER), HK_PICK, true);
    menu_item(m, TM_GIF, T(SC_GIF), 0, !g_rec_busy);
    menu_item(m, TM_RECORD, T(SC_REC), HK_RECORD, !g_rec_busy);
    HWND recorder = tray_recorder();
    int state = tray_rec_state(recorder);
    if (state == REC_RUNNING || state == REC_ON_PAUSE) {
        bool paused = state == REC_ON_PAUSE;
        menu_item(m, paused ? TM_REC_RESUME : TM_REC_PAUSE, paused ? T(REC_TRAY_RESUME) : T(REC_TRAY_PAUSE), 0, true);
        menu_item(m, TM_REC_END, T(REC_TRAY_END), 0, true);
    }
    if (pin_count()) {
        HMENU pins = CreatePopupMenu();
        if (pins) {
            menu_item(pins, TM_TOGGLE, pin_any_visible() ? T(M_HIDE_PINS) : T(M_SHOW_PINS), HK_TOGGLE, true);
            menu_item(pins, TM_CLOSE_PINS, T(M_CLOSE_PINS), 0, true);
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)pins, T(TRAY_PINS)))
                DestroyMenu(pins);
        }
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    menu_item(m, TM_SETTINGS, T(M_SETTINGS), 0, true);
    menu_item(m, TM_HELP, T(M_HELP), 0, true);
    AppendMenuW(m, MF_STRING | (D.hk_disabled ? MF_CHECKED : 0), TM_DISABLE_HK, T(M_DISABLE_HK));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    menu_item(m, TM_EXIT, T(M_EXIT), 0, true);
    SetMenuDefaultItem(m, TM_CAPTURE, FALSE); /* bold: what a left click does */
    SetForegroundWindow(D.hwnd);              /* so the menu closes when clicking elsewhere */
    UINT align = GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    tray_menu_rec_state = state;
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | align | TPM_BOTTOMALIGN, at.x, at.y,
                             0, D.hwnd, NULL);
    tray_menu_rec_state = -1;
    PostMessageW(D.hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
    case TM_CAPTURE: /* let the menu's fade-out finish so it is not in the screenshot */
        SetTimer(D.hwnd, TIMER_MENU_CAPTURE, 200, NULL);
        break;
    case TM_PIN:
        pin_clipboard();
        break;
    case TM_PICK:
        if (!ov_active())
            ov_begin_pick();
        break;
    case TM_GIF:
        if (!ov_active() && !g_rec_busy)
            ov_begin_gif();
        break;
    case TM_RECORD:
        if (!ov_active() && !g_rec_busy)
            ov_begin_record();
        break;
    case TM_REC_PAUSE:
    case TM_REC_RESUME:
    case TM_REC_END:
        if (recorder && recorder == tray_recorder() && tray_rec_state(recorder) != REC_IDLE)
            PostMessageW(recorder, REC_WM_CONTROL,
                         cmd == TM_REC_END ? REC_CTL_END : cmd == TM_REC_PAUSE ? REC_CTL_PAUSE : REC_CTL_RESUME, 0);
        break;
    case TM_TOGGLE:
        pin_toggle_all();
        break;
    case TM_CLOSE_PINS:
        pin_close_all();
        break;
    case TM_DISABLE_HK:
        D.hk_disabled = !D.hk_disabled;
        for (int id = 1; id < HK_COUNT; id++)
            hotkey_apply(id, D.hk[id].mod, D.hk[id].vk);
        tray_refresh_tip();
        watch_apply();
        break;
    case TM_SETTINGS:
        settings_open(NULL);
        break;
    case TM_HELP:
        run_helper(L" --shortcuts", false);
        break;
    case TM_EXIT:
        PostMessageW(D.hwnd, WM_CLOSE, 0, 0);
        break;
    }
}

/* WM_APP_REC_DONE: a recording is over (its file and where to say so in d), or it could not start (failed). */
static __attribute__((noinline)) void rec_message(WPARAM failed, LPARAM lp)
{
    RecDone *d = (RecDone *)lp;
    if (failed) {
        POINT at = {0, 0};
        GetCursorPos(&at);
        notice_corner(T(REC_FAILED), L"", at, 4000);
    } else if (d) {
        if (d->output.path[0]) {
            bool complete = d->code == EXIT_OK;
            const WCHAR *title = complete ? T(REC_SAVED) : T(REC_INTERRUPTED);
            WCHAR summary[96];
            bool missing = d->output.requested_audio != d->output.active_audio;
            if (missing) {
                if (d->output.lost_audio)
                    wsprintfW(summary, T(REC_AUD_PARTIAL), title, rec_audio_label(d->output.lost_audio));
                else
                    wsprintfW(summary, T(REC_AUD_RESULT), title, rec_audio_label(d->output.active_audio));
                title = summary;
            }
            notice_corner(title, d->output.path, d->at, missing ? 6500 : complete ? 3000 : 4500);
        } else if (d->code != EXIT_CANCELLED) {
            notice_corner(T(REC_FAILED), L"", d->at, 4000);
        }
        mem_free(d);
    }
    if (D.once && (failed || d)) /* a once process: the notice is seen before the process goes */
        notice_wait();
    if (g_rec_cancel) {
        CloseHandle(g_rec_cancel);
        g_rec_cancel = NULL;
    }
    InterlockedExchange(&g_rec_busy, 0);
    once_check();
}

static LRESULT CALLBACK daemon_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == D.wm_taskbar && m) { /* Explorer restarted: the icon is gone */
        D.tray_on = false;
        if (D.cfg.tray)
            tray_add();
        return 0;
    }
    switch (m) {
    case WM_APP_TRAY:
        switch (LOWORD(lp)) {
        case WM_MOUSEMOVE: /* the mouse over the icon */
            hotkeys_retry();
            break;
        case NIN_SELECT:
        case NIN_KEYSELECT:
            if (!ov_active())
                ov_begin();
            break;
        case WM_CONTEXTMENU: {
            POINT at = {GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
            tray_menu(at);
            break;
        }
        case NIN_BALLOONUSERCLICK: /* the "new version" balloon was clicked */
            settings_open(L"update");
            break;
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_MENU_CAPTURE) {
            KillTimer(h, TIMER_MENU_CAPTURE);
            if (!ov_active())
                ov_begin();
        } else if (wp == TIMER_UPDATE) { /* the check runs in its own process */
            SetTimer(h, TIMER_UPDATE, UPDATE_EVERY_MS, NULL);
            if (D.cfg.auto_update && D.cfg.tray)
                run_helper(L" --update-check", true);
        } else if (wp == TIMER_THEME) {
            theme_apply();
        } else if (wp == TIMER_FRONT) {
            front_look(NULL);
            if (D.aside != 2)
                KillTimer(h, TIMER_FRONT);
        }
        return 0;
    case WM_SETTINGCHANGE: /* Windows went dark or light */
        if (wp == SPI_SETHIGHCONTRAST || (lp && !lstrcmpW((const WCHAR *)lp, L"ImmersiveColorSet")))
            theme_apply();
        return 0;
    case WM_SYSCOLORCHANGE:
        theme_apply();
        return 0;
    case WM_APP_SETTINGS_DONE:
        settings_done();
        return 0;
    case WM_APP_ALSO_FAILED:
        also_failed();
        return 0;
    case WM_APP_CAPTURE_END: /* what the capture began in the message that closed it is done (0), or something else (1) */
        if (K.phase == CAP_CLOSED && !wp)
            capture_end(K.how);
        if (D.once && !once_busy()) /* a once process: nothing is left */
            SendMessageW(h, WM_CLOSE, 0, 0);
        return 0;
    case WM_HOTKEY:
        /* Windows may already have queued a key when Preferences released it. */
        if (wp < 1 || wp >= HK_COUNT || !D.hk[wp].registered ||
            (LOWORD(lp) & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN)) != D.hk[wp].mod || HIWORD(lp) != D.hk[wp].vk)
            return 0;
        if (wp == HK_CAPTURE) {
            if (!ov_active())
                ov_begin();
        } else if (D.asking) { /* a capture is waiting for its answer: nothing else happens to it */
        } else if (wp == HK_COPY) {
            if (!ov_active()) {
                ov_auto_copy = 1;
                if (!ov_begin())
                    ov_auto_copy = 0;
            }
        } else if (wp == HK_QUICK || wp == HK_WINDOW) {
            quick_capture(wp == HK_WINDOW);
        } else if (wp == HK_PIN) {
            if (ov_active())
                ov_pin_hotkey();
            else
                pin_clipboard();
        } else if (wp == HK_TOGGLE) {
            pin_toggle_all();
        } else if (wp == HK_PICK) {
            if (!ov_active())
                ov_begin_pick();
        } else if (wp == HK_LONG) {
            if (!ov_active())
                ov_begin_long();
        } else if (wp == HK_RECORD) {
            if (!ov_active() && !g_rec_busy)
                ov_begin_record();
        } else if (wp == HK_OCR || wp == HK_OCRCOPY) {
            ocr_capture(wp == HK_OCRCOPY);
        }
        return 0;
    case WM_APP_OCR_THEN:
        ocr_then((int)wp);
        return 0;
    case WM_COPYDATA:
        return ipc_handle(h, (HWND)wp, (const COPYDATASTRUCT *)lp);
    case WM_APP_GPU_READY:
        gpu_ready((void *)lp);
        return 0;
    case WM_APP_PRESENT_LOST:
        if (!D.asking)
            ov_recover_gdi((DWORD)wp);
        return 0;
    case WM_DISPLAYCHANGE:
        gpu_display_changed();
        if (D.cfg.block_fullscreen) /* a game that takes its screen often changes the display mode */
            front_check(NULL);
        return 0;
    case WM_CLOSE:
        if (g_rec_cancel)
            SetEvent(g_rec_cancel);
        ov_cancel();
        long_cancel();
        rec_cancel();
        pin_close_all();
        ipc_close(ipc_find_dialog(SHORTCUTS_MARK)); /* its windows go with it */
        ipc_close(ipc_find_dialog(SETTINGS_MARK));
        tray_remove();
        for (int id = 1; id < HK_COUNT; id++)
            hotkey_release(id);
        gpu_stop();
        DestroyWindow(h);
        return 0;
    case WM_APP_SAVE_TOOLS:
        toolbar_flush();
        return 0;
    case WM_DESTROY:
        toolbar_flush();
        PostQuitMessage(0);
        return 0;
    }
    /* not a case of the switch: more cases there change the order of its tests, and put some before the capture key */
    if (m == WM_APP_REC_DONE) {
        rec_message(wp, lp);
        return 0;
    }
    /* An already-open menu must not offer a stale action while the bar changes state. */
    if (m == WM_APP_REC_CHANGED) {
        HWND recorder = tray_recorder();
        int state = tray_rec_state(recorder);
        /* Catch a preference change made while the helper was starting. */
        if (state != REC_IDLE)
            PostMessageW(recorder, REC_WM_BORDER, D.cfg.rec_border, 0);
        if (tray_menu_rec_state != -1 && state != tray_menu_rec_state)
            EndMenu();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* open: 1 a capture right away, 2 the preferences (opened by hand, see wWinMain) */
static int daemon_main(HINSTANCE inst, int argc, WCHAR **argv, bool from_cli, int open)
{
    D.inst = inst;

    /* Wake up fast: above-normal priority, and never put into EcoQoS/efficiency mode.
     * Both cost nothing while idle because the thread sleeps in GetMessage. */
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#ifdef PROCESS_POWER_THROTTLING_CURRENT_VERSION
    PROCESS_POWER_THROTTLING_STATE pt = {PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                         PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
#endif
    /* A folder on a card reader without its card fails quietly instead of with Windows' "no disk" box,
     * here and in the helpers, which take this over. */
    SetErrorMode(SEM_FAILCRITICALERRORS);
    /* Do not keep the caller's directory locked. */
    WCHAR cwd[MAX_PATH * 2];
    DWORD cwd_n = GetCurrentDirectoryW(COUNTOF(cwd), cwd);
    if (!cwd_n || cwd_n >= COUNTOF(cwd))
        cwd[0] = 0;
    int file = command_path_arg(argc, argv);
    WCHAR full[MAX_PATH * 2];
    if (file) {
        const WCHAR *named = caller_path(argv[file], cwd[0] != 0, full, COUNTOF(full));
        if (!named)
            return EXIT_FAIL;
        if (named == full)
            argv[file] = full;
    }
    WCHAR exe_dir[MAX_PATH];
    DWORD exe_chars = GetModuleFileNameW(NULL, exe_dir, COUNTOF(exe_dir));
    if (exe_chars && exe_chars < COUNTOF(exe_dir)) {
        WCHAR *sl = wcsrchr(exe_dir, L'\\');
        if (sl) {
            *sl = 0;
            if (SetCurrentDirectoryW(exe_dir)) {
                /* left by an update that had to move running files aside */
                WIN32_FIND_DATAW fd;
                HANDLE fh = FindFirstFileW(L"sniplite*.old", &fd);
                if (fh != INVALID_HANDLE_VALUE) {
                    do
                        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && old_install_image(fd.cFileName))
                            DeleteFileW(fd.cFileName);
                    while (FindNextFileW(fh, &fd));
                    FindClose(fh);
                }
            }
        }
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = daemon_proc;
    wc.hInstance = inst;
    wc.lpszClassName = DAEMON_CLASS;
    if (!RegisterClassW(&wc))
        return EXIT_FAIL;
    D.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, DAEMON_CLASS, L"sniplite", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!D.hwnd)
        return EXIT_FAIL;
    /* Keep the default UIPI filter. Commands execute with this process's rights. */
    D.wm_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(D.hwnd, D.wm_taskbar, MSGFLT_ALLOW, NULL);
    ocr_refresh();
    if (!ov_init(inst, D.hwnd) || !pin_init(inst, D.hwnd))
        return EXIT_FAIL;

    /* Settings: defaults, then sniplite.ini, then command-line start options
     * (lenient here: invalid ones are reported by the CLI's own start call). */
    bool start = argc == 0 || arg_eq(argv[0], L"start") || argv[0][0] == L'-';
    StartOpts so = {0};
    if (start) {
        WCHAR *tmp[66];
        int tc = 0;
        tmp[tc++] = L"start";
        for (int i = argc > 0 && arg_eq(argv[0], L"start") ? 1 : 0; i < argc && tc < 66; i++)
            tmp[tc++] = argv[i];
        if (!start_opts_parse(tc, tmp, &so, NULL))
            memset(&so, 0, sizeof so);
    }
    Config c;
    config_load(&c);
    ov_palette_load(c.palette);
    for (int id = 1; id < HK_COUNT; id++)
        if (so.set[id]) {
            c.mod[id] = so.mod[id];
            c.vk[id] = so.vk[id];
        }
    if (so.backend)
        c.gdi = so.backend == 2;
    apply_config(&c);

    if (!from_cli && !hotkeys_ok()) {
        Str msg = {0};
        str_add(&msg, T(HK_WARN_1));
        status_text(&msg);
        str_add(&msg, T(HK_WARN_2));
        MessageBoxW(NULL, msg.p, L"sniplite", MB_OK | MB_ICONWARNING);
        str_free(&msg);
    }
    if (open == 1)
        open_capture();
    else if (open == 2)
        settings_open(NULL);
    if (!start) { /* e.g. `sniplite.exe capture` or `sniplite.exe pin a.png` */
        Str out = {0};
        int code = cmd_run(argc, argv, cwd, NULL, &out);
        if (code && out.n && !from_cli)
            MessageBoxW(NULL, out.p, L"sniplite", MB_OK | MB_ICONWARNING);
        str_free(&out);
    }
    if (!from_cli) /* the command-line client sends its request after startup */
        once_check();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return EXIT_OK;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    (void)prev;
    (void)cmdline;
    (void)show;
    int argc;
    WCHAR **argv = cmdline_split(GetCommandLineW(), &argc);
    if (!argv)
        return EXIT_FAIL;
    lang_init(NULL); /* every mode below talks to the user */
    bool forwarded = argc > 1 && arg_eq(argv[1], L"--cli");
    if (forwarded) {
        argv++;
        argc--;
    }
    if (argc > 1 && arg_eq(argv[1], L"--save-dialog"))
        return save_dialog_helper(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--settings"))
        return settings_main(inst, argc > 2 ? argv[2] : NULL);
    if (argc > 1 && arg_eq(argv[1], L"--shortcuts"))
        return shortcuts_main(inst);
    if (argc > 1 && arg_eq(argv[1], L"--update-check"))
        return SNIPLITE_PORTABLE ? EXIT_NOTHING : update_check_main();
    if (argc > 1 && (arg_eq(argv[1], L"--ocr") || arg_eq(argv[1], L"--ocr-file")))
        return ocr_helper(argc, argv);
    if (argc > 2 && arg_eq(argv[1], L"--quick-save"))
        return quick_save(argv[2]);
    if (argc > 1 && arg_eq(argv[1], L"--record"))
        return rec_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--record-test"))
        return rec_test_main(argc, argv);
    if (argc > 1 && arg_eq(argv[1], L"--uninstall-prepare"))
        return SNIPLITE_PORTABLE ? EXIT_USAGE : uninstall_prepare(argc > 2 ? argv[2] : NULL);
    if (argc > 1 && arg_eq(argv[1], L"--uninstall")) {
        if (SNIPLITE_PORTABLE)
            return EXIT_USAGE;
        return uninstall_main(argc > 2 && (arg_eq(argv[2], L"/S") || arg_eq(argv[2], L"-S")));
    }

    if (forwarded || (argc > 1 && !arg_eq(argv[1], L"--daemon") && !arg_eq(argv[1], L"--once")))
        return cli_main(argc, argv);

    bool from_cli = false, once = false;
    WCHAR *av[64];
    int ac = 0;
    for (int i = 1; i < argc; i++) {
        if (arg_eq(argv[i], L"--daemon"))
            from_cli = true;
        else if (arg_eq(argv[i], L"--once")) /* a process that quits when what it was started for is done */
            once = true;
        else {
            if (ac < COUNTOF(av))
                av[ac++] = argv[i];
            /* A directly launched capture can have an output named --once or --daemon. */
            if (ac && arg_eq(av[0], L"capture") && capture_option_takes_value(argv[i]) && i + 1 < argc) {
                i++;
                if (ac < COUNTOF(av))
                    av[ac++] = argv[i];
            }
        }
    }
    /* Opened by hand, without arguments, while the settings say so (not by the Startup folder's shortcut, which
     * keeps it in the tray), or with --once alone: a capture right away, by the sniplite that runs or by this one,
     * which then quits when it is done. Shift held: the preferences instead. */
    int open = 0;
    if (!ac && !from_cli) {
        Config c;
        config_load(&c);
        if (once || (c.open_capture && !from_startup()))
            open = GetAsyncKeyState(VK_SHIFT) < 0 ? 2 : 1;
    }

    HANDLE mutex = CreateMutexW(NULL, FALSE, DAEMON_MUTEX);
    DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS || (!mutex && err == ERROR_ACCESS_DENIED)) {
        /* Already running, maybe with more rights (its mutex is then not ours to open): act as a client.
         * No arguments: what a second start does (cmd_run, "_again"), or the capture of one opened by hand ("_open"). */
        if (from_cli)
            return EXIT_OK;
        HWND d = NULL;
        for (int i = 0; i < 300 && !(d = ipc_find()); i++)
            Sleep(10);
        if (!d)
            return EXIT_FAIL;
        WCHAR *again[1] = {open == 1 ? L"_open" : L"_again"};
        Str reply = {0};
        int code = ac ? ipc_call(d, ac, av, &reply) : ipc_call(d, 1, again, &reply);
        if (code != 0 && reply.n)
            MessageBoxW(NULL, reply.p, L"sniplite", MB_OK | MB_ICONWARNING);
        str_free(&reply);
        return code < 0 ? EXIT_FAIL : code;
    }
    D.once = once || open;
    int rc = daemon_main(inst, ac, av, from_cli, open);
    if (mutex)
        CloseHandle(mutex);
    return rc;
}
