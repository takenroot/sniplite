#include <math.h>
#include "settings.h"
#include "config.h"
#include "ini.h"
#include "draw.h"
#include "image.h"
#include "resource.h"
#include "install.h"
#include "lang.h"
#include "ocr.h"
#include "update.h"
#include "ov_layout.inc"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <dwmapi.h>

typedef BOOL(WINAPI *PFN_InitCommonControlsEx)(const INITCOMMONCONTROLSEX *);
typedef BOOL(WINAPI *PFN_SetWindowSubclass)(HWND, SUBCLASSPROC, UINT_PTR, DWORD_PTR);
typedef LRESULT(WINAPI *PFN_DefSubclassProc)(HWND, UINT, WPARAM, LPARAM);

#define HKM_SETKEY (WM_USER + 10) /* wParam = modifiers, lParam = vk */
#define HKN_BEGIN 1               /* field notifications (WM_COMMAND high word) */
#define HKN_DONE 2
#define ETDT_ENABLETAB_ 6

#define WM_APP_UPD_CHECKED (WM_APP + 20)  /* wParam = UpdState */
#define WM_APP_UPD_PROGRESS (WM_APP + 21) /* wParam = percent, or -1 when the size is unknown */
#define WM_APP_UPD_FETCHED (WM_APP + 22)  /* wParam = downloaded */
#define WM_APP_UPD_DONE (WM_APP + 23)     /* wParam = installer exit code */
#define WM_APP_SHOW_PAGE (WM_APP + 24)    /* wParam = page, lParam = begin its download; from a second `--settings <page>` */
#define WM_APP_OCR_PROGRESS (WM_APP + 25) /* wParam = percent */
#define WM_APP_OCR_DONE (WM_APP + 26)     /* wParam = OCR_GET_... */
#define WM_APP_SAVE_FAILED (WM_APP + 27)  /* sniplite.ini could not be written */
#define WM_APP_LAYOUT_PAGES (WM_APP + 28) /* after Windows has scaled the dialog and its controls */
#define WM_APP_LANGUAGE (WM_APP + 32)     /* apply a selection after the native combo returns */

enum { PG_GENERAL, PG_CAPTURE, PG_PIN, PG_RECORD, PG_PICKER, PG_OCR, PG_HOTKEYS, PG_UPDATE, PG_ABOUT, PG_COUNT };
static const int kTabLabels[PG_COUNT] = {S_TAB_GENERAL, S_TAB_CAPTURE, S_G_PINS_GROUP, S_P_RECORD, S_P_PICKER,
                                         S_TAB_OCR,     S_TAB_HOTKEYS, S_TAB_UPDATE,   S_TAB_ABOUT};
static const WCHAR kViewport[] = L"sniplite.settings.viewport";

static struct {
    HINSTANCE inst;
    Config cfg, saved;
    HWND dlg, tabs, viewport, page[PG_COUNT];
    HWND nav[PG_COUNT], scroll_bar, scroll_face;
    WCHAR ini_path[MAX_PATH], shared_path[MAX_PATH];
    bool custom, confirm_update, reload_pending;
    int last_width;
    int page_width[PG_COUNT], page_height[PG_COUNT];
    SIZE natural_window, page_size;
    UINT natural_dpi;
    int scroll[2], wheel[2]; /* SB_HORZ, SB_VERT */
    int state[HK_COUNT]; /* 0 failed, 1 registered or stepping aside, 2 no hotkey */
    PFN_SetWindowSubclass subclass;
    PFN_DefSubclassProc subclass_default;
    int start_page, active_page;
    bool busy;       /* an update check, download or install is running */
    bool installing; /* the installer is swapping files: keep the window open */
    WCHAR tag[32];   /* newer release found by the check */
    WCHAR setup[MAX_PATH];
    WCHAR ocr_state[160];
    bool ocr_busy;   /* the text recognition module is being downloaded */
    bool ocr_auto;   /* opened to download it: begin at once */
    volatile LONG ocr_cancel;
} S;
static HWND pref_tip, tip_anchor;
static void show_tip(HWND anchor, const WCHAR *msg, bool timed);
static void hide_tip(void);
#include "preferences_style.inc"
static void layout_pages(void);
static void select_page(int i);

/* ---- talking to the background process ------------------------------------ */

static void daemon_cmd(const WCHAR *a, const WCHAR *b)
{
    HWND d = ipc_find();
    if (!d)
        return;
    WCHAR *argv[2] = {(WCHAR *)a, (WCHAR *)b};
    Str r = {0};
    if (ipc_call(d, b ? 2 : 1, argv, &r) == 0 && r.p) {
        const WCHAR *p = r.p;
        for (int id = 1; id < HK_COUNT && *p; id++) { /* "1 1 0": per-hotkey state */
            while (*p == L' ')
                p++;
            if (*p >= L'0' && *p <= L'2')
                S.state[id] = *p++ - L'0';
        }
        if (S.page[PG_HOTKEYS])
            for (int id = 1; id < HK_COUNT; id++) {
                HWND field = GetDlgItem(S.page[PG_HOTKEYS], IDC_HK_FIELD1 + id - 1);
                if (field)
                    InvalidateRect(field, NULL, FALSE);
            }
    }
    str_free(&r);
}

static bool apply_language(int language)
{
    bool saved = config_save_changes(&S.saved, &S.cfg, language);
    if (saved)
        S.saved = S.cfg;
    else {
        S.cfg = S.saved;
        /* Refresh after any in-progress focus or shortcut control callback returns. */
        PostMessageW(S.dlg, WM_APP_SAVE_FAILED, 0, 0);
    }
    if (saved && !S.reload_pending) {
        S.reload_pending = true;
        PostMessageW(S.dlg, WM_APP + 29, 0, 0);
    }
    return saved;
}

static bool apply(void) { return apply_language(CONFIG_KEEP_LANGUAGE); }

/* ---- startup shortcut ------------------------------------------------------------- */

static bool startup_link(WCHAR *path)
{
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_STARTUP, NULL, 0, path)))
        return false;
    lstrcatW(path, L"\\sniplite.lnk");
    return true;
}

static bool autostart_set(bool on)
{
    WCHAR link[MAX_PATH + 20];
    if (!startup_link(link))
        return false;
    if (!on)
        return DeleteFileW(link) || GetLastError() == ERROR_FILE_NOT_FOUND;
    WCHAR exe[MAX_PATH], dir[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH))
        return false;
    lstrcpyW(dir, exe);
    WCHAR *sl = wcsrchr(dir, L'\\');
    if (sl)
        *sl = 0;
    IShellLinkW *sh = NULL;
    IPersistFile *pf = NULL;
    bool ok = false;
    if (SUCCEEDED(com_create(&CLSID_ShellLink, &IID_IShellLinkW, (void **)&sh))) {
        IShellLinkW_SetPath(sh, exe);
        IShellLinkW_SetWorkingDirectory(sh, dir);
        IShellLinkW_SetDescription(sh, L"sniplite");
        if (SUCCEEDED(IShellLinkW_QueryInterface(sh, &IID_IPersistFile, (void **)&pf))) {
            ok = SUCCEEDED(IPersistFile_Save(pf, link, TRUE));
            IPersistFile_Release(pf);
        }
        IShellLinkW_Release(sh);
    }
    return ok;
}

static bool autostart_on(void)
{
    WCHAR link[MAX_PATH + 20];
    return startup_link(link) && GetFileAttributesW(link) != INVALID_FILE_ATTRIBUTES;
}

/* ---- hotkey field ------------------------------------------------------------------
 * A flat field showing the key combination. Click (or Space) to record; while
 * recording it shows the modifiers being held and takes the next real key.
 * Esc or Backspace clears the binding. */

typedef struct {
    UINT mod, vk;
    bool rec, clearing_escape;
    HFONT font;
} HkField;

static bool is_modifier(UINT vk)
{
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN;
}

static bool ok_without_modifier(UINT vk)
{
    return (vk >= VK_F1 && vk <= VK_F24) || vk == VK_SNAPSHOT || vk == VK_PAUSE || vk == VK_SCROLL ||
           vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR || vk == VK_NEXT ||
           (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) || vk == VK_OEM_3;
}

static UINT held_mods(void)
{
    UINT m = 0;
    if (GetKeyState(VK_CONTROL) < 0) m |= MOD_CONTROL;
    if (GetKeyState(VK_MENU) < 0) m |= MOD_ALT;
    if (GetKeyState(VK_SHIFT) < 0) m |= MOD_SHIFT;
    if (GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) m |= MOD_WIN; /* no one key code covers both, as VK_SHIFT does */
    return m;
}

static void hk_notify(HWND h, int code)
{
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static void hk_record(HWND h, HkField *f, bool on)
{
    if (f->rec == on)
        return;
    f->rec = on;
    InvalidateRect(h, NULL, FALSE);
    hk_notify(h, on ? HKN_BEGIN : HKN_DONE);
}

static void draw_key_field(HWND h, HDC dc)
{
    HkField *f = (HkField *)GetWindowLongPtrW(h, GWLP_USERDATA);
    RECT r;
    GetClientRect(h, &r);
    bool focus = GetFocus() == h;
    FillRect(dc, &r, style.paper_brush);
    RECT face = r;
    InflateRect(&face, -1, -1);
    shape(dc, face, dip(h, 10), style.field);
    ink_wave(h, dc, face, style.field);
    if (focus) {
        RECT line = {dip(h, 8), r.bottom - dip(h, 3), r.right - dip(h, 8), r.bottom - dip(h, 2)};
        shape(dc, line, 1, style.ink);
    }
    WCHAR t[64];
    COLORREF tc = style.ink;
    if (f->rec) {
        UINT m = held_mods();
        t[0] = 0;
        if (m) { /* in the order hotkey_format writes them */
            if (m & MOD_WIN) lstrcatW(t, L"Win+");
            if (m & MOD_CONTROL) lstrcatW(t, L"Ctrl+");
            if (m & MOD_ALT) lstrcatW(t, L"Alt+");
            if (m & MOD_SHIFT) lstrcatW(t, L"Shift+");
        } else {
            lstrcpynW(t, T(HKF_PRESS), COUNTOF(t));
        }
        tc = style.ink;
    } else if (f->vk) {
        hotkey_format(f->mod, f->vk, t);
    } else {
        lstrcpynW(t, T(UNSET), COUNTOF(t));
        tc = style.muted;
    }
    int hk = GetDlgCtrlID(h) - IDC_HK_FIELD1 + 1;
    if (!f->rec && hk > 0 && hk < HK_COUNT && f->vk && S.state[hk] == 0) {
        lstrcatW(t, L"  !");
        tc = style.high ? style.ink : RGB(169, 74, 44);
    }
    HGDIOBJ of = SelectObject(dc, f->font ? (HGDIOBJ)f->font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, tc);
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, of);
}

static LRESULT CALLBACK hk_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    HkField *f = (HkField *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        f = mem_alloc(sizeof *f);
        if (!f)
            return FALSE;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)f);
    }
    if (!f)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        mem_free(f);
        return 0;
    case WM_SETFONT:
        f->font = (HFONT)wp;
        return 0;
    case WM_GETFONT:
        return (LRESULT)f->font;
    case WM_GETDLGCODE:
        if (f->rec || (f->clearing_escape && wp == VK_ESCAPE))
            return DLGC_WANTALLKEYS;
        return wp == VK_RETURN || wp == VK_SPACE ? DLGC_WANTMESSAGE : DLGC_WANTCHARS;
    case WM_GETTEXT:
    case WM_GETTEXTLENGTH: {
        WCHAR text[40];
        if (f->vk)
            hotkey_format(f->mod, f->vk, text);
        else
            lstrcpynW(text, T(UNSET), COUNTOF(text));
        if (m == WM_GETTEXT && wp && lp) {
            int cap = wp < COUNTOF(text) ? (int)wp : COUNTOF(text);
            lstrcpynW((WCHAR *)lp, text, cap);
            return lstrlenW((WCHAR *)lp);
        }
        return m == WM_GETTEXTLENGTH ? lstrlenW(text) : 0;
    }
    case WM_LBUTTONDOWN:
        start_wave(h, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        SetFocus(h);
        hk_record(h, f, true);
        return 0;
    case WM_SETFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        f->clearing_escape = false;
        hk_record(h, f, false); /* clicking elsewhere cancels */
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        UINT vk = (UINT)wp, mods = held_mods();
        if (vk == VK_ESCAPE && f->clearing_escape)
            return 0;
        if (!f->rec) {
            if (vk == VK_SPACE || vk == VK_RETURN) {
                RECT r;
                GetClientRect(h, &r);
                start_wave(h, r.right / 2, r.bottom / 2);
                hk_record(h, f, true);
                return 0;
            }
            break;
        }
        if (is_modifier(vk)) {
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (!mods && (vk == VK_ESCAPE || vk == VK_BACK)) {
            f->clearing_escape = vk == VK_ESCAPE; /* repeats belong to this edit until key-up */
            f->mod = f->vk = 0;
            hk_record(h, f, false);
            return 0;
        }
        if (GetDlgCtrlID(h) >= PREF_BIND && GetDlgCtrlID(h) < PREF_BIND + BK_COUNT && !binding_allowed(mods, vk)) {
            show_tip(h, T(P_INVALID_KEY), true);
            return 0;
        }
        WCHAR name[40];
        hotkey_format(0, vk, name); /* empty for a key the settings file has no name for */
        if ((!mods && GetDlgCtrlID(h) < PREF_BIND && !ok_without_modifier(vk)) ||
            !name[0]) { /* a lone letter would hijack typing */
            MessageBeep(MB_OK);
            return 0;
        }
        f->mod = mods;
        f->vk = vk;
        hk_record(h, f, false);
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (wp == VK_ESCAPE && f->clearing_escape) {
            f->clearing_escape = false;
            return 0;
        }
        if (!f->rec)
            break;
        if (wp == VK_SNAPSHOT) { /* Print Screen only ever arrives as key-up */
            f->mod = held_mods();
            f->vk = VK_SNAPSHOT;
            hk_record(h, f, false);
        } else {
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_DEADCHAR:
    case WM_SYSDEADCHAR:
        if (f->rec || m == WM_CHAR)
            return 0;
        break;
    case HKM_SETKEY:
        f->mod = (UINT)wp;
        f->vk = (UINT)lp;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint_control(h, dc, draw_key_field);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void show_save_dir(void)
{
    lstrcpynW(S.shared_path, S.cfg.save_dir, MAX_PATH);
    if (!*S.shared_path)
        SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, S.shared_path);
    SetDlgItemTextW(S.page[PG_CAPTURE], IDC_SAVE_DIR, S.shared_path);
    SetDlgItemTextW(S.page[PG_RECORD], IDC_SAVE_LABEL, S.shared_path);
}
static void layout_record_page(HWND p)
{
    if (IsWindowVisible(p)) {
        S.page_width[PG_RECORD] = 0;
        layout_pages();
        RedrawWindow(p, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
}

static void show_record_quality(HWND p)
{
    bool video = S.cfg.rec_format != REC_FORMAT_GIF;
    int qids[] = {PREF_QUALITY_LABEL, PREF_QUALITY};
    for (int i = 0; i < COUNTOF(qids); i++)
        ShowWindow(GetDlgItem(p, qids[i]), video ? SW_SHOWNA : SW_HIDE);
    int ids[] = {PREF_RATE_LABEL, PREF_RATE, PREF_RATE_APPLY};
    for (int i = 0; i < COUNTOF(ids); i++)
        ShowWindow(GetDlgItem(p, ids[i]),
                   (video && S.cfg.recording.quality == REC_QUALITY_CUSTOM) ? SW_SHOWNA : SW_HIDE);
    layout_record_page(p);
}

static void show_record_fps(HWND p)
{
    SendDlgItemMessageW(p, PREF_FPS, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < rec_fps_count(S.cfg.rec_format); i++) {
        WCHAR rate[16];
        wsprintfW(rate, L"%d FPS", rec_frame_rates[i]);
        SendDlgItemMessageW(p, PREF_FPS, CB_ADDSTRING, 0, (LPARAM)rate);
    }
    int fps = rec_fps_for_format(S.cfg.rec_format, S.cfg.recording.fps);
    SendDlgItemMessageW(p, PREF_FPS, CB_SETCURSEL, rec_fps_index(fps), 0);
}

static void show_record_options(HWND p)
{
    CheckDlgButton(p, PREF_REC_BORDER, S.cfg.rec_border ? BST_CHECKED : BST_UNCHECKED);
    SetDlgItemInt(p, PREF_RATE, S.cfg.recording.kbps, FALSE);
    show_record_fps(p);
    SendDlgItemMessageW(p, PREF_QUALITY, CB_SETCURSEL, S.cfg.recording.quality, 0);
    show_record_quality(p);
}

static void show_gif_options(HWND p)
{
    WCHAR text[24];
    SendDlgItemMessageW(p, PREF_GIF_FPS, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < FPS_COUNT; i++) {
        wsprintfW(text, L"%d FPS", kFps[i]);
        SendDlgItemMessageW(p, PREF_GIF_FPS, CB_ADDSTRING, 0, (LPARAM)text);
    }
    SendDlgItemMessageW(p, PREF_GIF_FPS, CB_SETCURSEL, S.cfg.fps, 0);
    SendDlgItemMessageW(p, PREF_GIF_COLOURS, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < COLOURS_COUNT; i++) {
        wsprintfW(text, L"%d", kColours[i]);
        SendDlgItemMessageW(p, PREF_GIF_COLOURS, CB_ADDSTRING, 0, (LPARAM)text);
    }
    SendDlgItemMessageW(p, PREF_GIF_COLOURS, CB_SETCURSEL, S.cfg.colours, 0);
    CheckDlgButton(p, PREF_REC_CURSOR, S.cfg.rec_cursor ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(p, PREF_REC_CLICKS, S.cfg.rec_click_fx ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(p, PREF_REC_TRAIL, S.cfg.rec_trail ? BST_CHECKED : BST_UNCHECKED);
}

static void sync_record_preferences(const Config *fresh)
{
    bool format_changed = fresh->rec_format != S.cfg.rec_format;
    if (!format_changed && fresh->recording.fps == S.cfg.recording.fps)
        return;
    S.saved.rec_format = S.cfg.rec_format = fresh->rec_format;
    S.saved.recording.fps = S.cfg.recording.fps = fresh->recording.fps;
    HWND p = S.page[PG_RECORD];
    if (p) {
        SendDlgItemMessageW(p, PREF_REC_FORMAT, CB_SETCURSEL, fresh->rec_format, 0);
        show_record_fps(p);
        if (format_changed)
            show_record_quality(p);
    }
}

static void show_rec_dir(void)
{
    HWND p = S.page[PG_RECORD];
    if (!p)
        return;
    CheckDlgButton(p, PREF_CUSTOM, S.custom ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(p, PREF_FOLLOW, S.custom ? BST_UNCHECKED : BST_CHECKED);
    SetDlgItemTextW(p, IDC_REC_DIR, S.cfg.rec_dir[0] ? S.cfg.rec_dir : S.cfg.rec_previous);
    int ids[] = {IDC_REC_DIR, PREF_REC_APPLY, IDC_REC_PICK};
    for (int i = 0; i < COUNTOF(ids); i++)
        ShowWindow(GetDlgItem(p, ids[i]), S.custom ? SW_SHOW : SW_HIDE);
    layout_record_page(p);
}
/* the file names to choose from, each shown as the name it gives right now (without a program's name in front: the
 * longest would not fit the list) */
static void show_names(void)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    for (int i = 0; i < NAME_COUNT; i++) {
        WCHAR t[NAME_CAP];
        name_format(i, &now, NULL, t);
        SendDlgItemMessageW(S.page[PG_CAPTURE], IDC_NAME, CB_ADDSTRING, 0, (LPARAM)t);
    }
}

/* Windows' picker of a folder, or of a program; false when nothing was picked */
static bool pick_path(HWND owner, WCHAR *out, int cap, bool program)
{
    IFileOpenDialog *d = NULL;
    IShellItem *item = NULL;
    WCHAR *path = NULL;
    bool ok = false;
    if (FAILED(com_create(&CLSID_FileOpenDialog, &IID_IFileOpenDialog, (void **)&d)))
        return false;
    DWORD opt = 0;
    IFileOpenDialog_GetOptions(d, &opt);
    if (program) {
        COMDLG_FILTERSPEC f = {T(APPS_FILTER), L"*.exe"};
        IFileOpenDialog_SetFileTypes(d, 1, &f);
    } else {
        opt |= FOS_PICKFOLDERS;
    }
    IFileOpenDialog_SetOptions(d, opt | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(IFileOpenDialog_Show(d, owner)) && SUCCEEDED(IFileOpenDialog_GetResult(d, &item))) {
        if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) {
            ok = lstrlenW(path) < cap;
            if (ok)
                lstrcpyW(out, path);
            /* ole32 is here: com_create loaded it */
            void(WINAPI * release)(void *) = (void(WINAPI *)(void *))(void *)GetProcAddress(GetModuleHandleW(L"ole32.dll"), "CoTaskMemFree");
            if (release)
                release(path);
        }
        IShellItem_Release(item);
    }
    IFileOpenDialog_Release(d);
    return ok;
}

static void show_hotkey(int id)
{
    HWND page = S.page[PG_HOTKEYS];
    SendDlgItemMessageW(page, IDC_HK_FIELD1 + id - 1, HKM_SETKEY, S.cfg.mod[id], S.cfg.vk[id]);
}

static void show_hotkeys(void)
{
    for (int id = 1; id < HK_COUNT; id++)
        show_hotkey(id);
}

/* ---- shortcut list: short and plain, the few keys people actually use ------------- */

/* Pointer and navigation gestures stay available alongside the editable actions. */
typedef struct {
    int action;
    int translated_keys;
    const WCHAR *keys;
} Gesture;

static const Gesture gestures[] = {{S_SC_WINDOW, S_K_CLICK},
                                   {S_SC_COPY, S_K_ENTER_DBL},
                                   {S_SC_TOOLBAR_FOCUS, 0, L"Tab / Shift+Tab"},
                                   {S_SC_TOOLBAR_ACTIVATE, S_K_ENTER_SPACE},
                                   {S_SC_CANCEL, 0, L"Esc"},
                                   {S_SC_PIN_EDIT, S_K_SPACE},
                                   {S_SC_ZOOM, S_K_WHEEL},
                                   {S_SC_OPACITY, S_K_CTRL_WHEEL},
                                   {S_SC_CLOSE, S_K_DBL_ESC},
                                   {S_SC_GROW, S_K_WHEEL_CAP},
                                   {S_SC_NUDGE, S_K_ARROWS},
                                   {S_SC_NUDGE10, S_K_SHIFT_SAME}};

/* ---- update page: check, download, install (each step on a worker thread) ---------- */

static UpdateResult g_upd;
static bool g_relaunch; /* updated: reopen this window from the new exe */

static void upd_status(const WCHAR *t)
{
    SetDlgItemTextW(S.page[PG_UPDATE], IDC_U_STATUS, t);
}

/* Changing the profile or language rebuilds the pages that workers report to. */
static void sync_profile_controls(void)
{
    HWND page = S.page[PG_GENERAL];
    if (page) {
        BOOL ready = !S.busy && !S.ocr_busy;
        EnableWindow(GetDlgItem(page, IDC_LANG), ready);
        EnableWindow(GetDlgItem(page, PREF_CONFIG_DIR), ready);
    }
}

static void upd_buttons(bool check, bool install)
{
    sync_profile_controls();
    HWND u = S.page[PG_UPDATE], f = GetFocus();
    if ((!check && f == GetDlgItem(u, IDC_U_CHECK)) || (!install && f == GetDlgItem(u, IDC_U_INSTALL)))
        SendMessageW(S.dlg, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(u, IDC_U_AUTO), TRUE); /* keep Esc/Tab working */
    EnableWindow(GetDlgItem(u, IDC_U_CHECK), check);
    ShowWindow(GetDlgItem(u, IDC_U_INSTALL), install ? SW_SHOW : SW_HIDE);
    EnableWindow(GetDlgItem(u, IDC_U_INSTALL), install);
}

static bool upd_run(LPTHREAD_START_ROUTINE fn)
{
    HANDLE t = CreateThread(NULL, 0, fn, NULL, 0, NULL);
    if (!t)
        return false;
    CloseHandle(t);
    S.busy = true;
    sync_profile_controls();
    return true;
}

static DWORD WINAPI check_thread(void *p)
{
    (void)p;
    update_check(&g_upd);
    PostMessageW(S.dlg, WM_APP_UPD_CHECKED, (WPARAM)g_upd.state, 0);
    return 0;
}

static void upd_check(void)
{
    if (S.busy || SNIPLITE_PORTABLE)
        return;
    upd_buttons(false, false);
    upd_status(T(U_CHECKING));
    if (!upd_run(check_thread)) {
        upd_status(T(U_CHECK_FAILED));
        upd_buttons(true, false);
    }
}

static void upd_checked(int state)
{
    S.busy = false;
    WCHAR t[96];
    switch (state) {
    case UPD_NEWER:
        lstrcpynW(S.tag, g_upd.tag, COUNTOF(S.tag));
        wsprintfW(t, T(U_NEWER), S.tag);
        upd_status(t);
        upd_buttons(true, true);
        return;
    case UPD_LATEST:
        upd_status(T(U_LATEST));
        break;
    case UPD_NONE:
        upd_status(T(U_NONE));
        break;
    default:
        upd_status(T(U_NET_FAILED));
        break;
    }
    upd_buttons(true, false);
}

static void fetch_progress(int pct, void *ctx)
{
    static int last = -2;
    (void)ctx;
    if (pct != last) {
        last = pct;
        PostMessageW(S.dlg, WM_APP_UPD_PROGRESS, (WPARAM)pct, 0);
    }
}

static DWORD WINAPI fetch_thread(void *p)
{
    (void)p;
    bool ok = update_download(S.tag, S.setup, COUNTOF(S.setup), fetch_progress, NULL);
    PostMessageW(S.dlg, WM_APP_UPD_FETCHED, ok, 0);
    return 0;
}

/* The installer (/update) closes the background process, swaps the files (a running
 * exe like this one is moved aside) and starts sniplite again. */
static DWORD WINAPI install_thread(void *proc)
{
    DWORD code = 1;
    WaitForSingleObject((HANDLE)proc, 120000);
    if (!GetExitCodeProcess((HANDLE)proc, &code) || code == STILL_ACTIVE)
        code = 1;
    CloseHandle((HANDLE)proc);
    PostMessageW(S.dlg, WM_APP_UPD_DONE, code, 0);
    return 0;
}

/* Number of pins on screen; updating restarts sniplite, which closes them. */
static int daemon_pins(void)
{
    HWND d = ipc_find();
    int n = 0;
    if (d) {
        WCHAR *argv[2] = {L"status", L"--json"};
        Str r = {0};
        const WCHAR *p = ipc_call(d, 2, argv, &r) == 0 && r.p ? wcsstr(r.p, L"\"pins\":") : NULL;
        if (p)
            for (p += 7; *p >= L'0' && *p <= L'9' && n < 100000; p++)
                n = n * 10 + (*p - L'0');
        str_free(&r);
    }
    return n;
}

static void upd_install(void)
{
    if (SNIPLITE_PORTABLE || S.busy || !S.tag[0])
        return;
    if (daemon_pins() > 0 && !S.confirm_update) {
        S.confirm_update = true;
        SetDlgItemTextW(S.page[PG_UPDATE], IDC_U_INSTALL, T(OK_BTN));
        upd_status(T(U_CONFIRM));
        return;
    }
    S.confirm_update = false;
    SetDlgItemTextW(S.page[PG_UPDATE], IDC_U_INSTALL, T(U_INSTALL_BTN));
    upd_buttons(false, false);
    upd_status(T(U_DOWNLOADING));
    if (!upd_run(fetch_thread)) {
        upd_status(T(U_DOWNLOAD_FAILED));
        upd_buttons(true, true);
    }
}

static void upd_fetched(bool ok)
{
    if (SNIPLITE_PORTABLE)
        return;
    if (!ok) {
        S.busy = false;
        upd_status(T(U_DOWNLOAD_FAILED));
        upd_buttons(true, true);
        return;
    }
    upd_status(T(U_INSTALLING));
    PROCESS_INFORMATION pi;
    HANDLE t = NULL;
    S.installing = true;
    if (update_launch(S.setup, &pi)) {
        CloseHandle(pi.hThread);
        t = CreateThread(NULL, 0, install_thread, pi.hProcess, 0, NULL);
        if (t)
            CloseHandle(t);
        else
            CloseHandle(pi.hProcess);
    }
    if (!t) {
        S.busy = S.installing = false;
        DeleteFileW(S.setup);
        upd_status(T(U_INSTALL_FAILED));
        upd_buttons(true, true);
    }
}

static void upd_done(DWORD code)
{
    S.busy = S.installing = false;
    DeleteFileW(S.setup);
    if (code == 0) {
        g_relaunch = true;
        EndDialog(S.dlg, 0);
        return;
    }
    upd_status(T(U_INSTALL_FAILED));
    upd_buttons(true, true);
}

/* ---- text recognition page: the optional module, downloaded on a worker thread ------ */

static void ocr_show(void)
{
    sync_profile_controls();
    HWND o = S.page[PG_OCR], f = GetFocus();
    bool packed = !ocr_installed() && ocr_packed(); /* in the program itself, unpacked when first used */
    bool there = ocr_installed() || packed;
    WCHAR t[160];
    if (there)
        wsprintfW(t, T(O_STATE_OK), ocr_size_mb());
    else
        lstrcpynW(t, T(O_STATE_NONE), COUNTOF(t));
    if (lstrcmpW(S.ocr_state, t)) {
        lstrcpynW(S.ocr_state, t, COUNTOF(S.ocr_state));
        SetDlgItemTextW(o, IDC_O_STATE, t);
        S.page_width[PG_OCR] = 0;
        if (S.active_page == PG_OCR)
            layout_pages();
    }
    SetDlgItemTextW(o, IDC_O_INSTALL, S.ocr_busy ? T(O_CANCEL_BTN) : T(O_INSTALL_BTN));
    bool install = !SNIPLITE_PORTABLE && (S.ocr_busy ? !S.ocr_cancel : !there), remove = !SNIPLITE_PORTABLE && !S.ocr_busy && there && !packed;
    if (f && ((!install && f == GetDlgItem(o, IDC_O_INSTALL)) || (!remove && f == GetDlgItem(o, IDC_O_REMOVE))))
        SendMessageW(S.dlg, WM_NEXTDLGCTL, (WPARAM)S.nav[S.active_page], TRUE); /* keep Esc/Tab working */
    EnableWindow(GetDlgItem(o, IDC_O_INSTALL), install);
    EnableWindow(GetDlgItem(o, IDC_O_REMOVE), remove);
    ShowWindow(GetDlgItem(o, IDC_O_BAR), S.ocr_busy ? SW_SHOW : SW_HIDE);
}

static void ocr_progress(int pct, void *ctx)
{
    (void)ctx;
    PostMessageW(S.dlg, WM_APP_OCR_PROGRESS, (WPARAM)pct, 0);
}

static DWORD WINAPI ocr_thread(void *p)
{
    (void)p;
    int r = ocr_get(&S.ocr_cancel, ocr_progress, NULL);
    PostMessageW(S.dlg, WM_APP_OCR_DONE, (WPARAM)r, 0);
    return 0;
}

static void ocr_install(void)
{
    if (S.ocr_busy) { /* the button says Cancel now */
        InterlockedExchange(&S.ocr_cancel, 1);
        ocr_show();
        return;
    }
    if (SNIPLITE_PORTABLE || ocr_installed())
        return;
    S.ocr_cancel = 0;
    HANDLE t = CreateThread(NULL, 0, ocr_thread, NULL, 0, NULL);
    if (!t)
        return;
    CloseHandle(t);
    S.ocr_busy = true;
    SendDlgItemMessageW(S.page[PG_OCR], IDC_O_BAR, PBM_SETPOS, 0, 0);
    SetDlgItemTextW(S.page[PG_OCR], IDC_O_STATUS, T(U_DOWNLOADING));
    ocr_show();
}

static void ocr_done(int result)
{
    S.ocr_busy = false;
    S.ocr_cancel = 0;
    SetDlgItemTextW(S.page[PG_OCR], IDC_O_STATUS,
                    result == OCR_GET_NET ? T(U_DOWNLOAD_FAILED) : result == OCR_GET_CHECK ? T(O_CHECK_FAILED)
                    : result == OCR_GET_WRITE ? T(O_WRITE_FAILED) : L"");
    ocr_show();
    if (result == OCR_GET_OK)
        daemon_cmd(L"_reload", NULL); /* its toolbar gets the text buttons */
}

static bool ensure_ini(WCHAR *path)
{
    config_path(path, MAX_PATH);
    if (path[0] && (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES || config_create(&S.saved)))
        return true;
    PostMessageW(S.dlg, WM_APP_SAVE_FAILED, 0, 0);
    return false;
}

/* Translate the existing window and recreate its language-specific child controls. */
static void rebuild_general(void)
{
    hide_tip();
    /* Switch strings and fonts in the existing window. Cached pages will be rebuilt
     * in the new language as they are visited, with the current config intact. */
    SetFocus(S.nav[PG_GENERAL]);
    S.active_page = -1;
    for (int i = 0; i < PG_COUNT; i++) {
        if (S.page[i])
            DestroyWindow(S.page[i]);
        S.page[i] = NULL;
        S.page_width[i] = 0;
        SetWindowTextW(S.nav[i], g_tr[kTabLabels[i]]);
    }
    pref_fonts(S.dlg);
    SetWindowTextW(S.dlg, T(SETTINGS_TITLE));
    select_page(PG_GENERAL);
    SetFocus(GetDlgItem(S.page[PG_GENERAL], IDC_LANG));
}

static void set_language(int lang)
{
    if (apply_language(lang)) {
        lang_choose(lang);
        rebuild_general();
    }
}

static bool valid_dir(const WCHAR *path)
{
    if (!*path)
        return false;
    if (!((path[1] == L':' && path[2] == L'\\') || (path[0] == L'\\' && path[1] == L'\\')))
        return false;
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool key_conflict(int own, bool local, UINT mod, UINT vk)
{
    if (!vk)
        return false;
    for (int i = local ? 0 : 1; i < (local ? BK_COUNT : HK_COUNT); i++) {
        Binding other = local ? S.cfg.builtin[i] : (Binding){S.cfg.mod[i], S.cfg.vk[i]};
        if (i != own && other.mod == mod && other.vk == vk)
            return true;
    }
    return false;
}

enum { CONFIRM_ALWAYS, CONFIRM_ESC, CONFIRM_RIGHT, CONFIRM_OFF };

static void show_exit_mode(HWND page, const Config *cfg)
{
    int mode = cfg->exit_ask ? (cfg->exit_ask_right ? CONFIRM_ALWAYS : CONFIRM_ESC)
                             : (cfg->exit_ask_right ? CONFIRM_RIGHT : CONFIRM_OFF);
    SendDlgItemMessageW(page, IDC_EXIT_ASK, CB_SETCURSEL, mode, 0);
}

static void page_command(HWND page, int id, int code, HWND ctl)
{
    WCHAR path[MAX_PATH], arg[MAX_PATH + 16];
    if (ctl) {
        if (code == CBN_SELENDOK)
            sync_combo_face(ctl, true);
        else if (code == CBN_CLOSEUP || code == CBN_SELENDCANCEL ||
                 (code == CBN_SELCHANGE && !SendMessageW(ctl, CB_GETDROPPEDSTATE, 0, 0)))
            sync_combo_face(ctl, false);
    }
    if (id == IDC_LANG) {
        if (code == CBN_SELENDCANCEL)
            SendMessageW(ctl, CB_SETCURSEL, (WPARAM)(lang_choice() + 1), 0);
        else if (code == CBN_SELENDOK || (code == CBN_SELCHANGE && !SendMessageW(ctl, CB_GETDROPPEDSTATE, 0, 0)))
            PostMessageW(S.dlg, WM_APP_LANGUAGE, 0, (LPARAM)ctl);
        return;
    }
    if (id == IDC_EXIT_ASK) {
        if (code == CBN_SELENDOK || (code == CBN_SELCHANGE && !SendMessageW(ctl, CB_GETDROPPEDSTATE, 0, 0))) {
            int mode = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
            if (mode >= CONFIRM_ALWAYS && mode <= CONFIRM_OFF) {
                S.cfg.exit_ask = mode == CONFIRM_ALWAYS || mode == CONFIRM_ESC;
                S.cfg.exit_ask_right = mode == CONFIRM_ALWAYS || mode == CONFIRM_RIGHT;
                apply();
            }
        }
        return;
    }
    int *choice = id == IDC_THEME            ? &S.cfg.theme
                  : id == IDC_DETECT         ? &S.cfg.detect
                  : id == IDC_NAME           ? &S.cfg.name
                  : id == IDC_APP_TITLE      ? &S.cfg.app_title
                  : id == PREF_REC_FORMAT    ? &S.cfg.rec_format
                  : id == PREF_QUALITY       ? &S.cfg.recording.quality
                  : id == PREF_FPS           ? &S.cfg.recording.fps
                  : id == PREF_GIF_FPS       ? &S.cfg.fps
                  : id == PREF_GIF_COLOURS   ? &S.cfg.colours
                                             : NULL;
    if (choice) { /* a list of a setting's values, in their order */
        int i = (int)SendMessageW(ctl, CB_GETCURSEL, 0, 0);
        bool committed = code == CBN_SELENDOK || (code == CBN_SELCHANGE && !SendMessageW(ctl, CB_GETDROPPEDSTATE, 0, 0));
        if (committed && i >= 0) {
            if (id == PREF_FPS && i >= rec_fps_count(S.cfg.rec_format))
                return;
            int next = id == PREF_FPS ? rec_frame_rates[i] : i;
            if (id == PREF_GIF_FPS || id == PREF_GIF_COLOURS)
                next = i;
            if (*choice == next)
                return;
            bool was_custom = S.cfg.recording.quality == REC_QUALITY_CUSTOM;
            bool was_gif = S.cfg.rec_format == REC_FORMAT_GIF;
            *choice = next;
            if (id == PREF_REC_FORMAT)
                S.cfg.recording.fps = rec_fps_for_format(next, S.cfg.recording.fps);
            apply();
            if (id == PREF_REC_FORMAT && was_gif != (S.cfg.rec_format == REC_FORMAT_GIF))
                show_record_options(page);
            else if (id == PREF_QUALITY && was_custom != (S.cfg.recording.quality == REC_QUALITY_CUSTOM))
                show_record_quality(page);
            if (id == IDC_THEME) {
                pref_palette();
                RedrawWindow(S.dlg, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
            }
        }
        return;
    }
    bool local = id >= PREF_BIND && id < PREF_BIND + BK_COUNT;
    if (local || (id >= IDC_HK_FIELD1 && id < IDC_HK_FIELD1 + HK_COUNT - 1)) {
        int i = local ? id - PREF_BIND : id - IDC_HK_FIELD1 + 1;
        if (code == HKN_BEGIN)
            daemon_cmd(L"_hotkeys", L"off");
        if (code == HKN_DONE) {
            HkField *f = (HkField *)GetWindowLongPtrW(ctl, GWLP_USERDATA);
            UINT mod = local ? S.cfg.builtin[i].mod : S.cfg.mod[i], vk = local ? S.cfg.builtin[i].vk : S.cfg.vk[i];
            if (mod != f->mod || vk != f->vk) {
                if ((local && !binding_allowed(f->mod, f->vk)) || key_conflict(i, local, f->mod, f->vk)) {
                    show_tip(ctl, local && !binding_allowed(f->mod, f->vk) ? T(P_INVALID_KEY) : T(P_CONFLICT), true);
                    SendMessageW(ctl, HKM_SETKEY, mod, vk);
                } else {
                    if (local)
                        S.cfg.builtin[i] = (Binding){f->mod, f->vk};
                    else {
                        S.cfg.mod[i] = f->mod;
                        S.cfg.vk[i] = f->vk;
                    }
                    apply();
                }
            }
            S.reload_pending = false;
            daemon_cmd(L"_reload", NULL);
        }
        return;
    }
    if (code != BN_CLICKED)
        return;
    switch (id) {
    case PREF_REC_CURSOR:
        S.cfg.rec_cursor = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case PREF_REC_CLICKS:
        S.cfg.rec_click_fx = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case PREF_REC_TRAIL:
        S.cfg.rec_trail = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case PREF_REC_BORDER:
        S.cfg.rec_border = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case PREF_RATE_APPLY:
        GetDlgItemTextW(page, PREF_RATE, path, COUNTOF(path));
        if (!rec_parse_kbps(path, &S.cfg.recording.kbps))
            show_tip(GetDlgItem(page, PREF_RATE), T(P_RATE_RANGE), true);
        else if (apply())
            show_tip(ctl, T(P_SAVED), true);
        break;
    case PREF_RECORD_KEYS:
    case PREF_PICK_KEYS: {
        select_page(PG_HOTKEYS);
        HWND field = GetDlgItem(S.page[PG_HOTKEYS], IDC_HK_FIELD1 + (id == PREF_RECORD_KEYS ? HK_RECORD : HK_PICK) - 1);
        SetFocus(field);
        return;
    }
    case PREF_LIVE:
        S.cfg.picker_live = IsDlgButtonChecked(page, PREF_LIVE) == BST_CHECKED;
        apply();
        break;
    case PREF_PICK_FMT:
    case PREF_PICK_FMT + 60:
        S.cfg.color_hex = id == PREF_PICK_FMT;
        CheckDlgButton(page, PREF_PICK_FMT, S.cfg.color_hex);
        CheckDlgButton(page, PREF_PICK_FMT + 60, !S.cfg.color_hex);
        apply();
        break;
    case PREF_FOLLOW:
        if (*S.cfg.rec_dir)
            lstrcpyW(S.cfg.rec_previous, S.cfg.rec_dir);
        S.cfg.rec_dir[0] = 0;
        S.custom = false;
        apply();
        show_rec_dir();
        break;
    case PREF_CUSTOM:
        S.custom = true;
        if (valid_dir(S.cfg.rec_previous)) {
            lstrcpyW(S.cfg.rec_dir, S.cfg.rec_previous);
            apply();
        }
        show_rec_dir();
        SetFocus(GetDlgItem(page, IDC_REC_DIR));
        break;
    case PREF_SCREEN_APPLY:
    case PREF_REC_APPLY:
        GetDlgItemTextW(page, id == PREF_REC_APPLY ? IDC_REC_DIR : IDC_SAVE_DIR, path, MAX_PATH);
        if (!valid_dir(path) && !(id == PREF_SCREEN_APPLY && !*path)) {
            show_tip(ctl, T(P_PATH_INVALID), true);
            break;
        }
        if (id == PREF_REC_APPLY) {
            lstrcpyW(S.cfg.rec_dir, path);
            lstrcpyW(S.cfg.rec_previous, path);
        } else
            lstrcpyW(S.cfg.save_dir, path);
        if (apply())
            show_tip(ctl, T(P_SAVED), true);
        show_save_dir();
        show_rec_dir();
        break;
    case PREF_APPS_APPLY:
        GetDlgItemTextW(page, PREF_APPS_EDIT, S.cfg.block_apps, COUNTOF(S.cfg.block_apps));
        if (apply())
            show_tip(ctl, T(P_SAVED), true);
        break;
    case IDC_AUTOSTART: {
        bool on = IsDlgButtonChecked(page, IDC_AUTOSTART) == BST_CHECKED;
        if (!autostart_set(on)) {
            show_tip(ctl, on ? T(AUTOSTART_ADD_FAILED) : T(AUTOSTART_DEL_FAILED), true);
            CheckDlgButton(page, IDC_AUTOSTART, autostart_on() ? BST_CHECKED : BST_UNCHECKED);
        }
        break;
    }
    case PREF_ROTATE:
        S.cfg.rotate = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case PREF_REMEMBER_TOOLS:
        S.cfg.remember_tools = IsDlgButtonChecked(page, id) == BST_CHECKED;
        apply();
        break;
    case IDC_PIN_TOP:
        S.cfg.pin_top = IsDlgButtonChecked(page, IDC_PIN_TOP) == BST_CHECKED;
        apply();
        break;
    case IDC_PIN_TEXT:
        S.cfg.pin_text = IsDlgButtonChecked(page, IDC_PIN_TEXT) == BST_CHECKED;
        apply();
        break;
    case IDC_OPEN_CAPTURE:
        S.cfg.open_capture = IsDlgButtonChecked(page, IDC_OPEN_CAPTURE) == BST_CHECKED;
        apply();
        break;
    case IDC_TRAY:
        S.cfg.tray = IsDlgButtonChecked(page, IDC_TRAY) == BST_CHECKED;
        apply();
        break;
    case IDC_DXGI:
    case IDC_GDI:
        S.cfg.gdi = id == IDC_GDI;
        apply();
        break;
    case IDC_OPEN_INI:
        if (ensure_ini(path))
            ShellExecuteW(S.dlg, L"open", path, NULL, NULL, SW_SHOWNORMAL);
        break;
    case PREF_CONFIG_DIR:
        if (pick_path(S.dlg, path, COUNTOF(path), false) && !S.busy && !S.ocr_busy) {
            if (!ini_use_dir(path)) {
                show_tip(ctl, T(SETTINGS_SAVE_FAILED), true);
                break;
            }
            config_path(S.ini_path, COUNTOF(S.ini_path));
            config_load(&S.cfg);
            S.saved = S.cfg;
            S.custom = *S.cfg.rec_dir != 0;
            lang_init(NULL);
            pref_palette();
            rebuild_general();
            SetFocus(GetDlgItem(S.page[PG_GENERAL], PREF_CONFIG_DIR));
            daemon_cmd(L"_reload", NULL);
        }
        break;
    case IDC_OPEN_DIR: { /* Explorer by its full path: by name alone the current folder, the program's, comes first */
        WCHAR explorer[MAX_PATH + 16];
        UINT n = GetSystemWindowsDirectoryW(explorer, MAX_PATH);
        if (n && n < MAX_PATH && ensure_ini(path)) {
            wsprintfW(arg, L"/select,\"%s\"", path);
            lstrcatW(explorer, L"\\explorer.exe");
            ShellExecuteW(S.dlg, NULL, explorer, arg, NULL, SW_SHOWNORMAL);
        }
        break;
    }
    case IDC_PROJECT:
        ShellExecuteW(S.dlg, L"open", L"https://" UPDATE_HOST UPDATE_REPO, NULL, NULL, SW_SHOWNORMAL);
        break;
    case IDC_U_CHECK:
        upd_check();
        break;
    case IDC_U_INSTALL:
        upd_install();
        break;
    case IDC_O_INSTALL:
        ocr_install();
        break;
    case IDC_O_REMOVE:
        SetDlgItemTextW(page, IDC_O_STATUS, ocr_remove() ? L"" : T(O_WRITE_FAILED));
        ocr_show();
        daemon_cmd(L"_reload", NULL); /* its toolbar no longer has the text buttons */
        break;
    case IDC_U_AUTO:
        S.cfg.auto_update = IsDlgButtonChecked(page, IDC_U_AUTO) == BST_CHECKED;
        apply();
        break;
    case IDC_HK_FULLSCREEN:
        S.cfg.block_fullscreen = IsDlgButtonChecked(page, IDC_HK_FULLSCREEN) == BST_CHECKED;
        apply();
        break;
    case IDC_SAVE_PICK:
        if (pick_path(S.dlg, S.cfg.save_dir, COUNTOF(S.cfg.save_dir), false)) {
            show_save_dir();
            apply();
        }
        break;
    case IDC_REC_PICK:
        if (pick_path(S.dlg, S.cfg.rec_dir, COUNTOF(S.cfg.rec_dir), false)) {
            lstrcpyW(S.cfg.rec_previous, S.cfg.rec_dir);
            show_rec_dir();
            apply();
        }
        break;
    case IDC_ALSO_SAVE:
        S.cfg.also_save = IsDlgButtonChecked(page, IDC_ALSO_SAVE) == BST_CHECKED;
        apply();
        break;
    case IDC_APP_NAME:
        S.cfg.app_name = IsDlgButtonChecked(page, IDC_APP_NAME) == BST_CHECKED;
        EnableWindow(GetDlgItem(page, IDC_APP_TITLE), S.cfg.app_name); /* it keeps its choice */
        apply();
        break;
    case IDC_DEFAULTS: {
        Config d;
        config_defaults(&d);
        if (page == S.page[PG_GENERAL]) {
            S.cfg.tray = d.tray;
            CheckDlgButton(page, IDC_TRAY, d.tray ? BST_CHECKED : BST_UNCHECKED);
            S.cfg.open_capture = d.open_capture;
            CheckDlgButton(page, IDC_OPEN_CAPTURE, d.open_capture ? BST_CHECKED : BST_UNCHECKED);
            S.cfg.theme = d.theme;
            pref_palette();
            RedrawWindow(S.dlg, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            SendDlgItemMessageW(page, IDC_THEME, CB_SETCURSEL, (WPARAM)d.theme, 0);
            if (!SNIPLITE_PORTABLE && (autostart_on() || autostart_set(true))) /* on by default */
                CheckDlgButton(page, IDC_AUTOSTART, BST_CHECKED);
            if (lang_choice() != LG_AUTO && !S.busy && !S.ocr_busy) { /* as for the list of languages */
                set_language(LG_AUTO);
                return;
            }
        } else if (page == S.page[PG_CAPTURE]) {
            S.cfg.rotate = d.rotate;
            CheckDlgButton(page, PREF_ROTATE, d.rotate);
            S.cfg.remember_tools = d.remember_tools;
            CheckDlgButton(page, PREF_REMEMBER_TOOLS, d.remember_tools);
            S.cfg.gdi = d.gdi;
            CheckRadioButton(page, IDC_DXGI, IDC_GDI, d.gdi ? IDC_GDI : IDC_DXGI);
            S.cfg.detect = d.detect;
            SendDlgItemMessageW(page, IDC_DETECT, CB_SETCURSEL, (WPARAM)d.detect, 0);
            S.cfg.exit_ask_right = d.exit_ask_right;
            S.cfg.exit_ask = d.exit_ask;
            show_exit_mode(page, &d);
            S.cfg.save_dir[0] = 0;
            show_save_dir();

            S.cfg.name = d.name;
            SendDlgItemMessageW(page, IDC_NAME, CB_SETCURSEL, (WPARAM)d.name, 0);
            S.cfg.app_name = d.app_name;
            CheckDlgButton(page, IDC_APP_NAME, d.app_name ? BST_CHECKED : BST_UNCHECKED);
            S.cfg.app_title = d.app_title;
            SendDlgItemMessageW(page, IDC_APP_TITLE, CB_SETCURSEL, (WPARAM)d.app_title, 0);
            EnableWindow(GetDlgItem(page, IDC_APP_TITLE), d.app_name);
            S.cfg.also_save = d.also_save;
            CheckDlgButton(page, IDC_ALSO_SAVE, d.also_save ? BST_CHECKED : BST_UNCHECKED);
        } else if (page == S.page[PG_RECORD]) {
            S.cfg.fps = d.fps;
            S.cfg.colours = d.colours;
            S.cfg.rec_cursor = d.rec_cursor;
            S.cfg.rec_click_fx = d.rec_click_fx;
            S.cfg.rec_trail = d.rec_trail;
            show_gif_options(page);
            S.cfg.rec_format = d.rec_format;
            S.cfg.recording = d.recording;
            S.cfg.rec_border = d.rec_border;
            show_record_options(page);
            SendDlgItemMessageW(page, PREF_REC_FORMAT, CB_SETCURSEL, d.rec_format, 0);
            S.cfg.rec_dir[0] = 0;
            S.custom = false;
            show_rec_dir();
        } else if (page == S.page[PG_PICKER]) {
            S.cfg.picker_live = d.picker_live;
            CheckDlgButton(page, PREF_LIVE, d.picker_live);
            S.cfg.color_hex = d.color_hex;
            CheckDlgButton(page, PREF_PICK_FMT, d.color_hex);
            CheckDlgButton(page, PREF_PICK_FMT + 60, !d.color_hex);
        } else if (page == S.page[PG_PIN]) {
            S.cfg.pin_top = d.pin_top;
            S.cfg.pin_text = d.pin_text;
            CheckDlgButton(page, IDC_PIN_TOP, d.pin_top);
            CheckDlgButton(page, IDC_PIN_TEXT, d.pin_text);
        } else if (page == S.page[PG_HOTKEYS]) {
            memcpy(S.cfg.builtin, d.builtin, sizeof d.builtin);
            for (int i = 0; i < BK_COUNT; i++)
                SendDlgItemMessageW(page, PREF_BIND + i, HKM_SETKEY, d.builtin[i].mod, d.builtin[i].vk);
            SetDlgItemTextW(page, PREF_APPS_EDIT, L"");
            memcpy(S.cfg.mod, d.mod, sizeof d.mod);
            memcpy(S.cfg.vk, d.vk, sizeof d.vk);
            show_hotkeys();
            S.cfg.block_fullscreen = d.block_fullscreen;
            CheckDlgButton(page, IDC_HK_FULLSCREEN, d.block_fullscreen ? BST_CHECKED : BST_UNCHECKED);
            S.cfg.block_apps[0] = 0;
        } else if (page == S.page[PG_UPDATE] && !SNIPLITE_PORTABLE) {
            S.cfg.auto_update = d.auto_update;
            CheckDlgButton(page, IDC_U_AUTO, d.auto_update ? BST_CHECKED : BST_UNCHECKED);
        }
        apply();
        break;
    }
    }
}

static INT_PTR CALLBACK page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG:
        return FALSE;
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *item = (MEASUREITEMSTRUCT *)lp;
        if (item->CtlType == ODT_COMBOBOX) {
            item->itemHeight = dip(h, 26);
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON) {
            paint_control(item->hwndItem, item->hDC, draw_pref_button);
            return TRUE;
        }
        if (item->CtlType == ODT_COMBOBOX) {
            if ((item->itemState & ODS_COMBOBOXEDIT) && GetDlgItem(item->hwndItem, PREF_COMBO_COVER))
                InvalidateRect(GetDlgItem(item->hwndItem, PREF_COMBO_COVER), NULL, FALSE);
            else
                combo_row(item->hwndItem, item->hDC, item->rcItem, (int)item->itemID, item->itemState);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORDLG:
        return (INT_PTR)style.paper_brush;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, style.ink);
        SetBkColor((HDC)wp, style.high ? GetSysColor(COLOR_WINDOW) : style.field);
        return (INT_PTR)style.field_brush;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        SetTextColor((HDC)wp, style.ink);
        SetBkColor((HDC)wp, style.paper);
        return (INT_PTR)style.paper_brush;
    case WM_COMMAND:
        page_command(h, LOWORD(wp), HIWORD(wp), (HWND)lp);
        return TRUE;
    }
    return FALSE;
}

/* A single native tooltip serves all pages. Creating a top-level tooltip for
 * each tab synchronously stalls the UI thread during the first click. */
static bool ensure_tip(void)
{
    if (!pref_tip) {
        pref_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                   CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, S.dlg, NULL, S.inst, NULL);
        if (pref_tip) {
            TTTOOLINFOW tool = {sizeof tool, TTF_TRACK, S.dlg, 1};
            tool.lpszText = L"";
            SendMessageW(pref_tip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
            SendMessageW(pref_tip, TTM_SETMAXTIPWIDTH, 0, dip(S.dlg, 360));
        }
    }
    return pref_tip != NULL;
}
#define PREF_TIP_TIMER 8573
static void hide_tip(void)
{
    if (!tip_anchor)
        return;
    TTTOOLINFOW tool = {sizeof tool, TTF_TRACK, S.dlg, 1};
    SendMessageW(pref_tip, TTM_TRACKACTIVATE, FALSE, (LPARAM)&tool);
    KillTimer(S.dlg, PREF_TIP_TIMER);
    tip_anchor = NULL;
}
static void show_tip(HWND anchor, const WCHAR *msg, bool timed)
{
    RECT r;
    if (!anchor || !IsWindowVisible(anchor) || !GetWindowRect(anchor, &r) || !ensure_tip())
        return;
    hide_tip();
    TTTOOLINFOW tool = {sizeof tool, TTF_TRACK, S.dlg, 1};
    tool.lpszText = (WCHAR *)msg;
    SendMessageW(pref_tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&tool);
    int x = r.left;
    RECT window, text = {0, 0, dip(anchor, 360), 0};
    HDC dc = GetDC(pref_tip);
    if (dc) {
        HFONT font = (HFONT)SendMessageW(pref_tip, WM_GETFONT, 0, 0);
        HGDIOBJ old = SelectObject(dc, font ? (HGDIOBJ)font : GetStockObject(DEFAULT_GUI_FONT));
        DrawTextW(dc, msg, -1, &text, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, old);
        ReleaseDC(pref_tip, dc);
    }
    if (GetWindowRect(S.dlg, &window)) {
        int gap = dip(anchor, 12);
        x = MAXI(window.left + gap, MINI(x, window.right - text.right - 2 * gap));
    }
    SendMessageW(pref_tip, TTM_TRACKPOSITION, 0, MAKELPARAM(x, r.bottom + dip(anchor, 3)));
    SendMessageW(pref_tip, TTM_TRACKACTIVATE, TRUE, (LPARAM)&tool);
    tip_anchor = anchor;
    if (timed)
        SetTimer(S.dlg, PREF_TIP_TIMER, 6000, NULL);
}
static void add_pref_tip(HWND page, int field, WCHAR *text)
{
    HWND control = GetDlgItem(page, field);
    if (!control || !ensure_tip())
        return;
    TTTOOLINFOW tool = {sizeof tool, TTF_IDISHWND | TTF_SUBCLASS, page, (UINT_PTR)control};
    tool.lpszText = text;
    SendMessageW(pref_tip, TTM_ADDTOOLW, 0, (LPARAM)&tool);
}
static void move_page(void)
{
    HWND page = S.page[S.active_page];
    RECT r;
    GetWindowRect(page, &r);
    MapWindowPoints(NULL, S.viewport, (POINT *)&r, 2);
    if (r.left == -S.scroll[SB_HORZ] && r.top == -S.scroll[SB_VERT] && r.right - r.left == S.page_size.cx &&
        r.bottom - r.top == S.page_size.cy)
        return;
    SetWindowPos(page, NULL, -S.scroll[SB_HORZ], -S.scroll[SB_VERT], S.page_size.cx, S.page_size.cy,
                 SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOCOPYBITS);
}

static bool scroll_info(int axis, SCROLLINFO *info)
{
    *info = (SCROLLINFO){sizeof *info, SIF_ALL};
    return axis == SB_VERT && S.scroll_bar && S.active_page >= 0 && GetScrollInfo(S.scroll_bar, SB_CTL, info) &&
           info->nPage > 0 && info->nMax + 1 > (int)info->nPage;
}

static void redraw_scrollbar(void)
{
    HWND h = S.scroll_face && !style.high ? S.scroll_face : S.scroll_bar;
    if (h)
        InvalidateRect(h, NULL, FALSE);
}

static void scroll_to(int axis, const SCROLLINFO *info, int position)
{
    int at = CLAMPI(position, 0, info->nMax + 1 - (int)info->nPage);
    if (at != S.scroll[axis]) {
        hide_tip();
        S.scroll[axis] = at;
        SetScrollPos(S.scroll_bar, SB_CTL, at, FALSE);
        redraw_scrollbar();
        move_page();
    }
}

static int scroll_line(int axis)
{
    RECT step = {0, 0, 13, 8};
    MapDialogRect(S.page[S.active_page], &step);
    return MAXI(1, axis == SB_HORZ ? step.right : step.bottom);
}

static bool scroll_request(int axis, UINT command)
{
    SCROLLINFO info;
    if (!scroll_info(axis, &info))
        return false;
    int at = info.nPos;
    switch (command) {
    case SB_LINEUP: at -= scroll_line(axis); break;
    case SB_LINEDOWN: at += scroll_line(axis); break;
    case SB_PAGEUP: at -= (int)info.nPage; break;
    case SB_PAGEDOWN: at += (int)info.nPage; break;
    case SB_TOP: at = 0; break;
    case SB_BOTTOM: at = info.nMax; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: at = info.nTrackPos; break;
    default: return false;
    }
    scroll_to(axis, &info, at);
    return true;
}

static bool scroll_wheel(UINT message, WPARAM wp)
{
    bool horizontal = message == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT);
    int axis = horizontal ? SB_HORZ : SB_VERT;
    SCROLLINFO info;
    if (!scroll_info(axis, &info))
        return false;
    UINT lines = 3;
    SystemParametersInfoW(horizontal ? SPI_GETWHEELSCROLLCHARS : SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    int delta = GET_WHEEL_DELTA_WPARAM(wp);
    S.wheel[axis] += message == WM_MOUSEHWHEEL ? delta : -delta;
    int steps = S.wheel[axis] / WHEEL_DELTA;
    S.wheel[axis] %= WHEEL_DELTA;
    int step = lines >= info.nPage ? (int)info.nPage : (int)lines * scroll_line(axis);
    scroll_to(axis, &info, info.nPos + steps * step);
    return true;
}

static void reveal_control(HWND control)
{
    if (!S.viewport || S.active_page < 0 || !IsChild(S.page[S.active_page], control))
        return;
    RECT bounds, view;
    if (!GetWindowRect(control, &bounds) || !GetClientRect(S.viewport, &view))
        return;
    MapWindowPoints(NULL, S.viewport, (POINT *)&bounds, 2);
    const LONG first[] = {bounds.left, bounds.top}, last[] = {bounds.right, bounds.bottom}, size[] = {view.right, view.bottom};
    for (int axis = SB_HORZ; axis <= SB_VERT; axis++) {
        SCROLLINFO info;
        if (scroll_info(axis, &info)) {
            int delta = first[axis] < 0 || last[axis] - first[axis] > size[axis] ? first[axis]
                                                                              : MAXI(0, last[axis] - size[axis]);
            scroll_to(axis, &info, info.nPos + delta);
        }
    }
}

static LRESULT CALLBACK viewport_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_VSCROLL || m == WM_HSCROLL) {
        scroll_request(m == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp));
        return 0;
    }
    if ((m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) && scroll_wheel(m, wp))
        return 0;
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, style.paper_brush);
        return 1;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* The standard scrollbar draws directly to its DC inside its modal mouse loop.
 * Keep native input and accessibility, and clip that DC behind this visible face. */
static LRESULT CALLBACK scrollbar_face(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_ERASEBKGND)
        return TRUE;
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        RECT r;
        GetClientRect(h, &r);
        FillRect(dc, &r, style.paper_brush);
        SCROLLINFO info;
        SCROLLBARINFO thumb = {sizeof thumb};
        if (scroll_info(SB_VERT, &info)) {
            /* Native geometry is refreshed on paint. The bar is covered, so
             * ask it to update the same bounds used for mouse hit testing. */
            int saved = SaveDC(dc);
            if (saved) {
                IntersectClipRect(dc, 0, 0, 0, 0);
                SendMessageW(S.scroll_bar, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
                RestoreDC(dc, saved);
            }
            if (GetScrollBarInfo(S.scroll_bar, OBJID_CLIENT, &thumb) && thumb.xyThumbBottom > thumb.xyThumbTop) {
                int width = MAXI(2, dip(h, 3));
                RECT track = {(r.right - width) / 2, thumb.xyThumbTop, (r.right + width) / 2, thumb.xyThumbBottom};
                shape(dc, track, width, tone(style.paper, style.ink, 90));
            }
        }
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    return S.subclass_default(h, m, w, l);
}
static LRESULT CALLBACK scroll_control(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data)
{
    /* WM_TIMER is delivered after pending paints. A long list of native
     * children can otherwise consume an entire animation before the next tick. */
    if ((m == WM_PAINT || m == WM_NCPAINT) && style.wave && style.wave != h && !style.painting) {
        double t = now_ms();
        if (t - style.last_ink >= 16 && t - style.ripple.began < RIPPLE_MS && IsWindowVisible(style.wave)) {
            style.last_ink = t;
            RedrawWindow(style.wave, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
        }
    }
    /* These children have no frame or scrollbar. Letting DefWindowProc paint
     * an empty non-client area on every shortcut row stalls the next frame. */
    if (m == WM_NCPAINT && data)
        return 0;
    if ((m == WM_KEYDOWN || m == WM_GETDLGCODE) && wp == VK_RETURN) {
        int cid = GetDlgCtrlID(h);
        int submit = cid == IDC_REC_DIR      ? PREF_REC_APPLY
                     : cid == IDC_SAVE_DIR   ? PREF_SCREEN_APPLY
                     : cid == PREF_APPS_EDIT ? PREF_APPS_APPLY
                     : cid == PREF_RATE      ? PREF_RATE_APPLY
                                             : 0;
        if (submit) {
            if (m == WM_GETDLGCODE)
                return S.subclass_default(h, m, wp, lp) | DLGC_WANTMESSAGE;
            SendDlgItemMessageW(GetParent(h), submit, BM_CLICK, 0, 0);
            return 0;
        }
    }
    if (m == WM_SETFOCUS)
        reveal_control(h);
    if ((m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) && !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0) && scroll_wheel(m, wp))
        return 0;
    if (m == WM_KEYDOWN && (wp == VK_PRIOR || wp == VK_NEXT) &&
        !(SendMessageW(h, WM_GETDLGCODE, wp, 0) & (DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS)) &&
        scroll_request(SB_VERT, wp == VK_PRIOR ? SB_PAGEUP : SB_PAGEDOWN))
        return 0;
    return S.subclass_default(h, m, wp, lp);
}

#include "preferences_pages.inc"

static void populate_page(int i);
static int rail_width(HWND h, int width)
{
    return MINI(dip(h, 146), MAXI(dip(h, 84), width / 4));
}

static void layout_pages(void)
{
    if (!S.viewport || S.active_page < 0)
        return;
    RECT r;
    GetClientRect(S.dlg, &r);
    int w = r.right, ht = r.bottom, nav = rail_width(S.dlg, w);
    int row = MINI(dip(S.dlg, 39), MAXI(1, (ht - dip(S.dlg, 12)) / PG_COUNT));
    for (int i = 0; i < PG_COUNT; i++)
        SetWindowPos(S.nav[i], NULL, dip(S.dlg, 6), dip(S.dlg, 6) + i * row, nav - dip(S.dlg, 12), row,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    int body = MAXI(1, w - nav);
    int gutter = GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(S.dlg));
    SetWindowPos(S.viewport, NULL, nav, 0, MAXI(1, body - gutter), ht, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(S.scroll_bar, NULL, w - gutter, 0, gutter, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    if (S.scroll_face)
        SetWindowPos(S.scroll_face, HWND_TOP, w - gutter, 0, gutter, ht, SWP_NOACTIVATE);
    int i = S.active_page;
    /* Always reserve the scrollbar gutter. Switching pages leaves the columns in place. */
    if (S.last_width != w) {
        memset(S.page_width, 0, sizeof S.page_width);
        S.last_width = w;
    }
    int cols = MAXI(1, body - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(S.dlg)));
    if (S.page_width[i] != cols) {
        S.page_width[i] = cols;
        S.page_height[i] = compose_page(i, cols, false);
    }
    SCROLLINFO info = {sizeof info, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0,
                       MAXI(0, S.page_height[i] - 1), (UINT)MAXI(1, ht)};
    S.scroll[SB_VERT] = CLAMPI(S.scroll[SB_VERT], 0, MAXI(0, S.page_height[i] - ht));
    info.nPos = S.scroll[SB_VERT];
    SetScrollInfo(S.scroll_bar, SB_CTL, &info, FALSE);
    redraw_scrollbar();
    S.page_size = (SIZE){cols, MAXI(ht, S.page_height[i])};
    move_page();
}
static bool ensure_page(int i)
{
    if (!S.page[i]) {
        S.page[i] = lang_dialog_create(S.inst, IDD_PAGE_GENERAL, S.viewport, page_proc);
        if (!S.page[i])
            return false;
        RECT view;
        GetClientRect(S.dlg, &view);
        int width = view.right - rail_width(S.dlg, view.right) - GetSystemMetricsForDpi(SM_CXVSCROLL, GetDpiForWindow(S.dlg));
        S.page_width[i] = MAXI(1, width);
        S.page_height[i] = compose_page(i, S.page_width[i], true);
        populate_page(i);
    }
    return true;
}
static void select_page(int i)
{
    if (i < 0 || i >= PG_COUNT || !S.viewport)
        return;
    if (S.active_page == i && S.page[i])
        return;
    int old = S.active_page;
    hide_tip();
    if (pref_tip)
        SendMessageW(pref_tip, TTM_ACTIVATE, FALSE, 0);
    if (old >= 0)
        InvalidateRect(S.nav[old], NULL, FALSE);
    S.active_page = i;
    S.scroll[SB_VERT] = 0;
    S.wheel[SB_VERT] = 0;
    if (S.confirm_update) {
        S.confirm_update = false;
        upd_status(L"");
        SetDlgItemTextW(S.page[PG_UPDATE], IDC_U_INSTALL, T(U_INSTALL_BTN));
    }
    if (!ensure_page(i)) {
        S.active_page = old;
        if (pref_tip)
            SendMessageW(pref_tip, TTM_ACTIVATE, TRUE, 0);
        return;
    }
    if (i == PG_HOTKEYS)
        PostMessageW(S.dlg, WM_APP + 30, 0, 0);
    if (old >= 0 && S.page_width[i]) {
        RECT view;
        GetClientRect(S.viewport, &view);
        SCROLLINFO info = {sizeof info,
                           SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL,
                           0,
                           MAXI(0, S.page_height[i] - 1),
                           (UINT)view.bottom,
                           0};
        SetScrollInfo(S.scroll_bar, SB_CTL, &info, FALSE);
        redraw_scrollbar();
        S.page_size = (SIZE){S.page_width[i], MAXI(view.bottom, S.page_height[i])};
        move_page();
    } else
        layout_pages();
    if (i == PG_GENERAL)
        sync_profile_controls();
    /* Keep inactive pages allocated but hidden: they cannot paint, take focus,
     * or receive accessibility hit tests while another page is in front. */
    if (old >= 0) {
        HWND prior = S.page[old];
        if (IsChild(prior, GetFocus()))
            SetFocus(S.nav[i]);
        SetWindowPos(prior, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE |
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOSENDCHANGING);
    }
    HWND next = S.page[i];
    UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW | SWP_NOSENDCHANGING;
    if (!(GetWindowLongPtrW(next, GWL_STYLE) & WS_VISIBLE))
        flags |= SWP_SHOWWINDOW;
    SetWindowPos(next, HWND_TOP, 0, 0, 0, 0, flags);
    if (pref_tip)
        SendMessageW(pref_tip, TTM_ACTIVATE, TRUE, 0);
    RECT visible;
    GetClientRect(S.viewport, &visible);
    OffsetRect(&visible, S.scroll[SB_HORZ], S.scroll[SB_VERT]);
    RedrawWindow(next, &visible, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_NOFRAME);
    InvalidateRect(S.nav[i], NULL, FALSE);
}
static void fit_settings(HWND window)
{
    RECT rect;
    if (!GetWindowRect(window, &rect))
        return;
    POINT at = {rect.left, rect.top};
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {sizeof info};
    UINT dpi = GetDpiForWindow(window);
    if (!GetMonitorInfoW(monitor, &info) || !dpi || !S.natural_dpi)
        return;
    const RECT *work = &info.rcWork;
    int width = MulDiv(S.natural_window.cx, dpi, S.natural_dpi), height = MulDiv(S.natural_window.cy, dpi, S.natural_dpi);
    /* Give a required vertical scrollbar room when the work area allows it,
     * so it does not force a horizontal scrollbar. */
    if (S.viewport && height > work->bottom - work->top)
        width += GetSystemMetricsForDpi(SM_CXVSCROLL, dpi);
    int w = MINI(width, work->right - work->left);
    int h = MINI(height, work->bottom - work->top);
    at.x = CLAMPI(at.x, work->left, work->right - w);
    at.y = CLAMPI(at.y, work->top, work->bottom - h);
    if (w > 0 && h > 0 && (at.x != rect.left || at.y != rect.top || w != rect.right - rect.left || h != rect.bottom - rect.top))
        SetWindowPos(window, NULL, at.x, at.y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void populate_page(int i)
{
    HWND p = S.page[i];
    WCHAR t[128];
    switch (i) {
    case PG_GENERAL:
        add_pref_tip(p, IDC_INI_PATH, S.ini_path);
        wsprintfW(t, T(G_LANG_AUTO), lang_name(lang_system()));
        SendDlgItemMessageW(p, IDC_LANG, CB_ADDSTRING, 0, (LPARAM)t);
        for (int k = 0; k < LG_COUNT; k++)
            SendDlgItemMessageW(p, IDC_LANG, CB_ADDSTRING, 0, (LPARAM)lang_name(k));
        for (int k = 0; k <= THEME_DARK; k++)
            SendDlgItemMessageW(p, IDC_THEME, CB_ADDSTRING, 0, (LPARAM)g_tr[S_G_THEME_AUTO + k]);
        SendDlgItemMessageW(p, IDC_LANG, CB_SETCURSEL, lang_choice() + 1, 0);
        SendDlgItemMessageW(p, IDC_THEME, CB_SETCURSEL, S.cfg.theme, 0);
        CheckDlgButton(p, IDC_AUTOSTART, autostart_on());
        EnableWindow(GetDlgItem(p, IDC_AUTOSTART), !SNIPLITE_PORTABLE);
        CheckDlgButton(p, IDC_TRAY, S.cfg.tray);
        CheckDlgButton(p, IDC_OPEN_CAPTURE, S.cfg.open_capture);
        break;
    case PG_CAPTURE:
        CheckDlgButton(p, PREF_ROTATE, S.cfg.rotate);
        CheckDlgButton(p, PREF_REMEMBER_TOOLS, S.cfg.remember_tools);
        for (int k = 0; k <= DETECT_ELEMENTS; k++)
            SendDlgItemMessageW(p, IDC_DETECT, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_DETECT_CONTROLS + k]);
        SendDlgItemMessageW(p, IDC_DETECT, CB_SETCURSEL, S.cfg.detect, 0);
        for (int k = 0; k < 2; k++)
            SendDlgItemMessageW(p, IDC_APP_TITLE, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_APP_PROGRAM + k]);
        SendDlgItemMessageW(p, IDC_APP_TITLE, CB_SETCURSEL, S.cfg.app_title, 0);
        EnableWindow(GetDlgItem(p, IDC_APP_TITLE), S.cfg.app_name);
        CheckDlgButton(p, IDC_APP_NAME, S.cfg.app_name);
        CheckDlgButton(p, IDC_ALSO_SAVE, S.cfg.also_save);
        for (int k = CONFIRM_ALWAYS; k <= CONFIRM_OFF; k++)
            SendDlgItemMessageW(p, IDC_EXIT_ASK, CB_ADDSTRING, 0, (LPARAM)g_tr[S_C_ASK_ALWAYS + k]);
        show_exit_mode(p, &S.cfg);
        CheckRadioButton(p, IDC_DXGI, IDC_GDI, S.cfg.gdi ? IDC_GDI : IDC_DXGI);
        show_names();
        SendDlgItemMessageW(p, IDC_NAME, CB_SETCURSEL, S.cfg.name, 0);
        show_save_dir();
        add_pref_tip(p, IDC_DXGI, (WCHAR *)T(C_DXGI_TIP));
        add_pref_tip(p, IDC_GDI, (WCHAR *)T(C_GDI_TIP));
        break;
    case PG_PIN:
        CheckDlgButton(p, IDC_PIN_TOP, S.cfg.pin_top);
        CheckDlgButton(p, IDC_PIN_TEXT, S.cfg.pin_text);
        break;
    case PG_RECORD:
        add_pref_tip(p, IDC_SAVE_LABEL, S.shared_path);
        show_gif_options(p);
        SendDlgItemMessageW(p, PREF_REC_FORMAT, CB_ADDSTRING, 0, (LPARAM)L"MP4 (H.264)");
        SendDlgItemMessageW(p, PREF_REC_FORMAT, CB_ADDSTRING, 0, (LPARAM)L"WMV (WMV9)");
        SendDlgItemMessageW(p, PREF_REC_FORMAT, CB_ADDSTRING, 0, (LPARAM)L"GIF");
        SendDlgItemMessageW(p, PREF_REC_FORMAT, CB_SETCURSEL, S.cfg.rec_format, 0);
        const int quality[REC_QUALITY_COUNT] = {S_P_QUALITY_AUTO, S_P_QUALITY_SMALL, S_P_QUALITY_HIGH, S_P_QUALITY_CUSTOM};
        for (int i = 0; i < COUNTOF(quality); i++)
            SendDlgItemMessageW(p, PREF_QUALITY, CB_ADDSTRING, 0, (LPARAM)g_tr[quality[i]]);
        show_record_options(p);
        show_save_dir();
        show_rec_dir();
        break;
    case PG_PICKER:
        CheckDlgButton(p, PREF_LIVE, S.cfg.picker_live);
        CheckDlgButton(p, PREF_PICK_FMT, S.cfg.color_hex);
        CheckDlgButton(p, PREF_PICK_FMT + 60, !S.cfg.color_hex);
        break;
    case PG_HOTKEYS:
        show_hotkeys();
        for (int k = 0; k < BK_COUNT; k++)
            SendDlgItemMessageW(p, PREF_BIND + k, HKM_SETKEY, S.cfg.builtin[k].mod, S.cfg.builtin[k].vk);
        CheckDlgButton(p, IDC_HK_FULLSCREEN, S.cfg.block_fullscreen);
        SetDlgItemTextW(p, PREF_APPS_EDIT, S.cfg.block_apps);
        break;
    case PG_UPDATE:
        CheckDlgButton(p, IDC_U_AUTO, S.cfg.auto_update && !SNIPLITE_PORTABLE);
        EnableWindow(GetDlgItem(p, IDC_U_AUTO), !SNIPLITE_PORTABLE);
        EnableWindow(GetDlgItem(p, IDC_U_CHECK), !SNIPLITE_PORTABLE);
        ShowWindow(GetDlgItem(p, IDC_U_INSTALL), SW_HIDE);
        break;
    case PG_OCR:
        SendDlgItemMessageW(p, IDC_O_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        ocr_show();
        break;
    }
}
#define PREF_PREPARE_TIMER 8572
static INT_PTR CALLBACK main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_INITDIALOG: {
        S.dlg = h;
        S.active_page = -1;
        pref_palette();
        pref_fonts(h);
        RECT rect;
        GetWindowRect(h, &rect);
        S.natural_window = (SIZE){rect.right - rect.left, rect.bottom - rect.top};
        S.natural_dpi = GetDpiForWindow(h);
        fit_settings(h);
        S.viewport = CreateWindowExW(WS_EX_CONTROLPARENT, kViewport, NULL, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0,
                                     0, 0, 0, h, NULL, S.inst, NULL);
        S.scroll_bar = CreateWindowW(L"ScrollBar", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | SBS_VERT,
                                     0, 0, 0, 0, h, NULL, S.inst, NULL);
        if (S.scroll_bar && S.subclass) {
            HWND face = CreateWindowW(L"Static", NULL, WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 0, 0, h, NULL, S.inst, NULL);
            if (face && S.subclass(face, scrollbar_face, 2, 0)) {
                S.scroll_face = face;
                ShowWindow(face, style.high ? SW_HIDE : SW_SHOWNA);
            }
        }
        SetPropW(h, SETTINGS_MARK, (HANDLE)1);
        SetWindowTextW(h, T(SETTINGS_TITLE));
        SendMessageW(h, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconW(S.inst, MAKEINTRESOURCEW(IDI_APP)));
        S.custom = *S.cfg.rec_dir != 0;
        config_path(S.ini_path, COUNTOF(S.ini_path));
        for (int i = 0; i < PG_COUNT; i++) {
            HWND b = CreateWindowW(L"Button", g_tr[kTabLabels[i]], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   0, 0, 0, 0, h, (HMENU)(INT_PTR)(PREF_NAV + i), S.inst, NULL);
            S.nav[i] = b;
            if (S.subclass)
                S.subclass(b, pref_button_proc, 2, 0);
        }
        select_page(S.start_page);
        SetFocus(S.nav[S.start_page]);
        SetTimer(h, PREF_PREPARE_TIMER, 100, NULL);
        if (S.start_page == PG_UPDATE)
            upd_check();
        if (S.start_page == PG_OCR && S.ocr_auto)
            ocr_install();
        S.ocr_auto = false;
        return FALSE;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *item = (DRAWITEMSTRUCT *)lp;
        if (item->CtlType == ODT_BUTTON && item->CtlID >= PREF_NAV && item->CtlID < PREF_NAV + PG_COUNT) {
            paint_control(item->hwndItem, item->hDC, draw_pref_button);
            return TRUE;
        }
        break;
    }
    case WM_TIMER:
        if (wp == PREF_TIP_TIMER) {
            hide_tip();
            return TRUE;
        }
        if (wp == PREF_PREPARE_TIMER) {
            /* These two pages create the most native controls. Prepare one per
             * idle interval after the dialog opens, outside pointer feedback. */
            if (style.wave || GetCapture())
                return TRUE;
            if (!S.page[PG_CAPTURE] && ensure_page(PG_CAPTURE))
                return TRUE;
            KillTimer(h, PREF_PREPARE_TIMER);
            ensure_page(PG_HOTKEYS);
            return TRUE;
        }
        if (wp == PREF_WAVE_TIMER) {
            HWND target = style.wave;
            if (!target || now_ms() - style.ripple.began >= RIPPLE_MS) {
                KillTimer(h, PREF_WAVE_TIMER);
                style.wave = NULL;
            }
            if (target && IsWindowVisible(target))
                RedrawWindow(target, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOERASE);
            return TRUE;
        }
        break;
    case WM_CTLCOLORSCROLLBAR:
        return (INT_PTR)style.paper_brush;
    case WM_CTLCOLORDLG:
        return (INT_PTR)style.rail_brush;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, style.paper);
        SetTextColor((HDC)wp, style.ink);
        return (INT_PTR)style.paper_brush;
    case WM_DESTROY:
        if (S.reload_pending) {
            S.reload_pending = false;
            daemon_cmd(L"_reload", NULL);
        }
        RemovePropW(h, SETTINGS_MARK);
        S.viewport = NULL;
        S.scroll_face = NULL;
        tip_anchor = NULL;
        memset(S.page, 0, sizeof S.page);
        memset(S.page_width, 0, sizeof S.page_width);
        if (style.body)
            DeleteObject(style.body);
        if (style.heading)
            DeleteObject(style.heading);
        if (style.title)
            DeleteObject(style.title);
        pref_tip = NULL; /* Windows destroys the owned tooltip with this dialog. */
        if (style.button_dc) DeleteDC(style.button_dc);
        if (style.button_bitmap) DeleteObject(style.button_bitmap);
        style.button_dc = NULL;
        style.button_bitmap = NULL;
        style.button_bits = NULL;
        style.button_w = style.button_h = 0;
        mem_free(style.marks);
        style.marks = NULL;
        style.mark_size = 0;
        mem_free(style.glyphs);
        style.glyphs = NULL;
        if (style.field_brush)
            DeleteObject(style.field_brush);
        if (style.paper_brush)
            DeleteObject(style.paper_brush);
        if (style.rail_brush)
            DeleteObject(style.rail_brush);
        memset(&style, 0, sizeof style);
        return FALSE;
    case WM_VSCROLL:
        if ((HWND)lp == S.scroll_bar) {
            scroll_request(SB_VERT, LOWORD(wp));
            return TRUE;
        }
        break;
    case WM_SIZE:
        layout_pages();
        return FALSE;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        pref_palette();
        RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        return FALSE;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        PostMessageW(h, WM_APP_LAYOUT_PAGES, 0, 0);
        return FALSE;
    case WM_APP_LAYOUT_PAGES:
        hide_tip();
        fit_settings(h);
        pref_fonts(h);
        if (pref_tip)
            SendMessageW(pref_tip, TTM_SETMAXTIPWIDTH, 0, dip(h, 360));
        memset(S.page_width, 0, sizeof S.page_width);
        layout_pages();
        reveal_control(GetFocus());
        return TRUE;
    case WM_APP + 29:
        if (S.reload_pending) {
            S.reload_pending = false;
            daemon_cmd(L"_reload", NULL);
        }
        return TRUE;
    case WM_APP + 30:
        daemon_cmd(L"_hkstate", NULL);
        return TRUE;
    case WM_APP_UPD_CHECKED:
        upd_checked((int)wp);
        return TRUE;
    case WM_APP_UPD_PROGRESS: {
        WCHAR t[48];
        if ((int)wp >= 0)
            wsprintfW(t, T(U_DOWNLOAD_PCT), (int)wp);
        else
            lstrcpynW(t, T(U_DOWNLOADING), COUNTOF(t));
        upd_status(t);
        return TRUE;
    }
    case WM_APP_UPD_FETCHED:
        upd_fetched(wp != 0);
        return TRUE;
    case WM_APP_UPD_DONE:
        upd_done((DWORD)wp);
        return TRUE;
    case SETTINGS_WM_REC_PREFS: {
        Config fresh;
        if (config_load(&fresh))
            sync_record_preferences(&fresh);
        return TRUE;
    }
    case WM_ACTIVATE: /* Reconcile changes made while another window had focus. */
        if (LOWORD(wp) == WA_INACTIVE)
            hide_tip();
        if (LOWORD(wp) != WA_INACTIVE) {
            Config f;
            if (config_load(&f)) {
                sync_record_preferences(&f);
                S.saved.pin_top = S.cfg.pin_top = f.pin_top;
                S.saved.exit_ask = S.cfg.exit_ask = f.exit_ask;
                S.saved.exit_ask_right = S.cfg.exit_ask_right = f.exit_ask_right;
                S.saved.color_hex = S.cfg.color_hex = f.color_hex;
                CheckDlgButton(S.page[PG_PICKER], PREF_PICK_FMT, f.color_hex);
                CheckDlgButton(S.page[PG_PICKER], PREF_PICK_FMT + 60, !f.color_hex);
                CheckDlgButton(S.page[PG_PIN], IDC_PIN_TOP, f.pin_top ? BST_CHECKED : BST_UNCHECKED);
                show_exit_mode(S.page[PG_CAPTURE], &f);
            }
        }
        break;
    case WM_APP_SHOW_PAGE:
        if ((int)wp >= 0 && (int)wp < PG_COUNT) {
            select_page((int)wp);
            if ((int)wp == PG_UPDATE)
                upd_check();
            if ((int)wp == PG_OCR) {
                ocr_show(); /* it may have been installed or removed meanwhile */
                if (lp && !S.ocr_busy)
                    ocr_install();
            }
        }
        return TRUE;
    case WM_APP_OCR_PROGRESS: {
        WCHAR t[48];
        wsprintfW(t, T(U_DOWNLOAD_PCT), (int)wp);
        SetDlgItemTextW(S.page[PG_OCR], IDC_O_STATUS, t);
        SendDlgItemMessageW(S.page[PG_OCR], IDC_O_BAR, PBM_SETPOS, wp, 0);
        return TRUE;
    }
    case WM_APP_OCR_DONE:
        ocr_done((int)wp);
        return TRUE;
    case WM_APP_LANGUAGE: {
        HWND combo = GetDlgItem(S.page[PG_GENERAL], IDC_LANG);
        if (!combo || combo != (HWND)lp || SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0))
            return TRUE;
        int selected = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
        if (selected >= 0 && selected <= LG_COUNT && selected - 1 != lang_choice()) {
            if (S.busy || S.ocr_busy)
                SendMessageW(combo, CB_SETCURSEL, (WPARAM)(lang_choice() + 1), 0);
            else
                set_language(selected - 1); /* rebuilding destroys this combo and its list */
        }
        return TRUE;
    }
    case WM_APP_SAVE_FAILED:
        if (S.active_page >= 0) {
            int current = S.active_page;
            S.active_page = -1;
            DestroyWindow(S.page[current]);
            S.page[current] = NULL;
            S.page_width[current] = 0;
            S.custom = *S.cfg.rec_dir != 0;
            select_page(current);
        }
        if (S.active_page >= 0)
            show_tip(S.nav[S.active_page], T(SETTINGS_SAVE_FAILED), true);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) >= PREF_NAV && LOWORD(wp) < PREF_NAV + PG_COUNT && HIWORD(wp) == BN_CLICKED) {
            select_page(LOWORD(wp) - PREF_NAV);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL && !S.installing) /* not while the installer is swapping files */
            EndDialog(h, 0);
        return TRUE;
    case WM_CLOSE:
        if (!S.installing)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

static void helper_init(HINSTANCE inst)
{
    S.inst = inst;
    /* uxtheme.dll from System32: by name alone, unlike the other two, it is looked for in the program's folder first */
    HMODULE cc = LoadLibraryW(L"comctl32.dll");
    PFN_InitCommonControlsEx icc = cc ? (PFN_InitCommonControlsEx)(void *)GetProcAddress(cc, "InitCommonControlsEx") : NULL;
    if (icc) {
        INITCOMMONCONTROLSEX ic = {sizeof ic,
                                   ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
        icc(&ic);
    }
    if (cc) {
        S.subclass = (PFN_SetWindowSubclass)(void *)GetProcAddress(cc, "SetWindowSubclass");
        S.subclass_default = (PFN_DefSubclassProc)(void *)GetProcAddress(cc, "DefSubclassProc");
    }
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = hk_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_HAND);
    wc.lpszClassName = L"sniplite.hotkey";
    RegisterClassW(&wc);
    wc.lpfnWndProc = viewport_proc;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kViewport;
    RegisterClassW(&wc);
    for (int id = 1; id < HK_COUNT; id++)
        S.state[id] = 2;
    config_load(&S.cfg);
    S.saved = S.cfg;
}

int settings_main(HINSTANCE inst, const WCHAR *page)
{
    S.ocr_auto = page && arg_eq(page, L"ocr-install"); /* from the installer: download the module at once */
    S.start_page = !page                                ? PG_GENERAL
                   : arg_eq(page, L"update")            ? PG_UPDATE
                   : arg_eq(page, L"ocr") || S.ocr_auto ? PG_OCR
                   : arg_eq(page, L"about")             ? PG_ABOUT
                   : arg_eq(page, L"capture")           ? PG_CAPTURE
                   : arg_eq(page, L"hotkeys")           ? PG_HOTKEYS
                   : arg_eq(page, L"picker")            ? PG_PICKER
                   : arg_eq(page, L"record")            ? PG_RECORD
                   : arg_eq(page, L"pin")               ? PG_PIN
                                                        : PG_GENERAL;
    HWND open = ipc_find_dialog(SETTINGS_MARK);
    if (open) {
        if (page)
            PostMessageW(open, WM_APP_SHOW_PAGE, (WPARAM)S.start_page, S.ocr_auto);
        ShowWindow(open, SW_RESTORE);
        SetForegroundWindow(open);
        return 0;
    }
    helper_init(inst);
    lang_dialog_box(inst, IDD_SETTINGS, NULL, main_proc);
    if (S.busy && !S.installing && S.setup[0]) /* closed right after a download */
        DeleteFileW(S.setup);
    if (g_relaunch) { /* show the new version: ask the new sniplite to open this page */
        HWND d = NULL;
        for (int i = 0; i < 50 && !(d = ipc_find()); i++)
            Sleep(100);
        WCHAR *argv[2] = {L"settings", L"update"};
        Str r = {0};
        AllowSetForegroundWindow(ASFW_ANY);
        bool asked = d && ipc_call(d, 2, argv, &r) == 0;
        str_free(&r);
        WCHAR exe[MAX_PATH]; /* this program's name: the new one has it now */
        DWORD n = asked ? 0 : GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (n && n < MAX_PATH) {
            Str cmd = {0};
            str_add_quoted(&cmd, exe);
            str_add(&cmd, L" --settings update");
            STARTUPINFOW si = {sizeof si};
            PROCESS_INFORMATION pi;
            if (cmd.p && CreateProcessW(exe, cmd.p, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            str_free(&cmd);
        }
    }
    return 0;
}

int shortcuts_main(HINSTANCE inst)
{
    return settings_main(inst, L"hotkeys");
}
