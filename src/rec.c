/* Recording UI & CLI entry points:
 *   Ready (resizable hollow border + quick settings bar) ->
 *   Countdown (skippable) ->
 *   Live recording (click-through border + draggable themed control pill) ->
 *   Saving (atomic temp-file finalization & publish).
 * All UI windows set WDA_EXCLUDEFROMCAPTURE so they never appear in the recording. */
#include "common.h"
#include "config.h"
#include "draw.h"
#include "lang.h"
#include "ov_layout.inc"
#include "rec.h"
#include "settings.h"
#include <dwmapi.h>
#include <math.h>
#include <windowsx.h>

#define REC_FRAME_CLASS L"sniplite.rec.frame"
#define REC_CD_CLASS    L"sniplite.rec.cd"
#define REC_TIP_CLASS   L"sniplite.rec.tip"

#define REC_WM_DONE     (WM_APP + 22)

#define TMR_TICK        1
#define TMR_CD          2
#define TMR_WATCH       3

#define HK_READY_START  1
#define HK_READY_CANCEL 2
#define HK_LIVE_PAUSE   3

enum { ST_READY = 0, ST_COUNTDOWN, ST_RECORDING, ST_SAVING };

enum {
    RB_NONE = 0,
    /* Ready bar items */
    RB_FMT, RB_FPS, RB_AUDIO, RB_CURSOR, RB_CLICKFX, RB_COUNTDOWN, RB_START, RB_CANCEL,
    /* Live bar items */
    RB_L_CURSOR, RB_L_MUTE, RB_L_PAUSE, RB_L_DISCARD, RB_L_STOP,
};

typedef struct {
    int id;
    RECT rc;
} RecBtn;

extern const uint32_t kPalLight[], kPalDark[];
extern const uint32_t *ui_pal;

static struct {
    int state;
    RECT selection;   /* full selected area, retained when switching formats */
    RECT rc;          /* screen capture region for the selected format */
    RECT mon_rc;      /* monitor bounds */
    RECT work_rc;     /* monitor work area */
    float s;          /* DPI scale */
    int frame_t;      /* current hollow frame thickness */

    /* options */
    int format;
    int fps_mp4, fps_gif;
    int default_format;
    bool fmt_changed;
    RecOptions base_opts;
    int countdown, saved_cd;
    int audio;
    bool click_fx;
    bool show_border;
    volatile LONG opt_cursor;
    volatile LONG opt_mute;
    volatile LONG opt_discard;
    int active_audio;
    WCHAR audio_warning[96];

    /* paths, IPC & stats */
    WCHAR base_path[2 * MAX_PATH];
    WCHAR out_path[2 * MAX_PATH];
    WCHAR temp_path[2 * MAX_PATH + 48];
    HWND owner;
    RecOutput *output;
    uint64_t file_bytes;
    double size_at;

    /* windows */
    HWND frame, bar, cd, tip;
    Img bar_img, frame_img;
    HFONT font_ui, font_cd;
    RecBtn btns[12];
    int nbtn;
    int seps[4];
    int nsep;
    int hover, down;
    WCHAR tip_text[96];

    /* frame drag in Ready state */
    int drag_edges; /* EDGE_L/T/R/B or 15 = move */
    POINT drag_pt;
    RECT drag_rc0;

    /* countdown & worker */
    int cd_val;
    HANDLE stop_ev, pause_ev, changed_ev, worker_th;
    bool own_stop;
    bool started_set, paused, ok;
    double started_at, paused_at, paused_total;
} R;

static int px(float v) { return (int)lroundf(v * R.s); }

static int active_fps(void) { return R.format == REC_FORMAT_GIF ? R.fps_gif : R.fps_mp4; }

static const WCHAR *fmt_name(int fmt)
{
    return fmt == REC_FORMAT_WMV ? L"WMV" : fmt == REC_FORMAT_GIF ? L"GIF" : L"MP4";
}

static const WCHAR *fmt_ext(int fmt)
{
    return fmt == REC_FORMAT_WMV ? L".wmv" : fmt == REC_FORMAT_GIF ? L".gif" : L".mp4";
}

static bool path_ext_eq(const WCHAR *path, const WCHAR *ext)
{
    int n = lstrlenW(path);
    return n >= 4 && !lstrcmpiW(path + n - 4, ext);
}

static void rec_publish_state(int state)
{
    if (!R.bar)
        return;
    if (state == REC_IDLE)
        RemovePropW(R.bar, REC_STATE_PROP);
    else
        SetPropW(R.bar, REC_STATE_PROP, (HANDLE)(INT_PTR)state);
    if (R.owner)
        PostMessageW(R.owner, WM_APP_REC_CHANGED, 0, 0);
}

static void format_bytes_short(uint64_t b, WCHAR *out)
{
    if (b < 1024) {
        wsprintfW(out, L"%u B", (unsigned)b);
    } else if (b < 1024 * 1024) {
        wsprintfW(out, L"%u KB", (unsigned)((b + 512) / 1024));
    } else {
        unsigned mb10 = (unsigned)((b * 10 + 524288) / 1048576);
        wsprintfW(out, L"%u.%u MB", mb10 / 10, mb10 % 10);
    }
}

/* Build target path matching chosen container extension. Final collision resolution
 * happens atomically during rec_publish so files created mid-recording aren't overwritten. */
static void rec_make_out_path(void)
{
    lstrcpynW(R.out_path, R.base_path, COUNTOF(R.out_path));
    int n = lstrlenW(R.out_path);
    int stem = n;
    if (n > 4 && (path_ext_eq(R.out_path, L".mp4") || path_ext_eq(R.out_path, L".wmv") ||
                  path_ext_eq(R.out_path, L".gif")))
        stem = n - 4;
    if (stem + 5 >= COUNTOF(R.out_path))
        return;
    lstrcpynW(R.out_path + stem, fmt_ext(R.format), COUNTOF(R.out_path) - stem);
}

static bool recording_temp(const WCHAR *path, const WCHAR *ext, WCHAR *temporary, int cap)
{
    int length = lstrlenW(path);
    if (length < 1 || length > cap - 38)
        return false;
    for (unsigned int i = 0; i < 8; ++i) {
        wsprintfW(temporary, L"%s.part-%08x-%08x-%u%s", path, (unsigned)GetCurrentProcessId(),
                  (unsigned)GetTickCount(), i, ext);
        HANDLE file = CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            return true;
        }
        DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            break;
    }
    return false;
}

static bool name_taken(const WCHAR *path, DWORD error)
{
    return error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS ||
           (error == ERROR_ACCESS_DENIED && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES);
}

static bool rec_publish(const WCHAR *target, const WCHAR *temporary, RecOutput *output)
{
    const WCHAR *saved = target;
    if (!MoveFileExW(temporary, saved, MOVEFILE_WRITE_THROUGH)) {
        DWORD error = GetLastError();
        if (!output)
            return false;
        int n = lstrlenW(target);
        WCHAR next[COUNTOF(R.out_path)];
        if (n > 4 && n + 4 < COUNTOF(next) &&
            (path_ext_eq(target, L".wmv") || path_ext_eq(target, L".gif") || path_ext_eq(target, L".mp4"))) {
            memcpy(next, target, (size_t)(n - 4) * sizeof(WCHAR));
            for (int i = 2; i < 100 && name_taken(saved, error); ++i) {
                wsprintfW(next + n - 4, L"_%d%s", i, target + n - 4);
                saved = next;
                if (MoveFileExW(temporary, saved, MOVEFILE_WRITE_THROUGH)) {
                    lstrcpynW(output->path, saved, COUNTOF(output->path));
                    return true;
                }
                error = GetLastError();
            }
        }
        rec_log(L"keep", HRESULT_FROM_WIN32(error));
        if (GetFileAttributesW(temporary) == INVALID_FILE_ATTRIBUTES)
            return false;
        saved = temporary;
    }
    if (output)
        lstrcpynW(output->path, saved, COUNTOF(output->path));
    return true;
}

static void rec_bar_place(int bw, int bh, bool move_win);
static void rec_bar_layout(void);
static void rec_start_countdown_or_run(void);
static void rec_cancel_exit(void);
static void rec_stop_click(void);
static void rec_pause_toggle(void);
static void rec_discard_click(void);

/* ---- hover tooltip -------------------------------------------------------------- */

static LRESULT CALLBACK tip_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        uint32_t bg = ui_pal[P_TIP_BG], ed = ui_pal[P_TIP_EDGE], fg = ui_pal[P_TIP_TEXT];
        HBRUSH br = CreateSolidBrush(RGB(bg >> 16, bg >> 8 & 255, bg & 255));
        FillRect(dc, &rc, br);
        DeleteObject(br);
        HBRUSH ebr = CreateSolidBrush(RGB(ed >> 16, ed >> 8 & 255, ed & 255));
        FrameRect(dc, &rc, ebr);
        DeleteObject(ebr);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
        HGDIOBJ old = SelectObject(dc, R.font_ui);
        DrawTextW(dc, R.tip_text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void tip_hide(void)
{
    if (R.tip)
        ShowWindow(R.tip, SW_HIDE);
}

static void tip_show(const WCHAR *text, RECT btn_client)
{
    if (!text || !text[0] || !R.bar) {
        tip_hide();
        return;
    }
    lstrcpynW(R.tip_text, text, COUNTOF(R.tip_text));
    if (!R.tip) {
        R.tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                REC_TIP_CLASS, L"", WS_POPUP, 0, 0, 1, 1, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!R.tip)
            return;
        SetWindowDisplayAffinity(R.tip, 0x11);
        int round = 1; /* DWMWCP_DONOTROUND: sharp 1px border like screenshot tooltip */
        DwmSetWindowAttribute(R.tip, 33, &round, sizeof round);
    }
    HDC dc = GetDC(R.tip);
    HGDIOBJ old = SelectObject(dc, R.font_ui);
    SIZE sz = {0, 0};
    GetTextExtentPoint32W(dc, R.tip_text, lstrlenW(R.tip_text), &sz);
    SelectObject(dc, old);
    ReleaseDC(R.tip, dc);
    int tw = sz.cx + px(14), th = px(24);
    RECT br;
    GetWindowRect(R.bar, &br);
    int cx = br.left + (btn_client.left + btn_client.right) / 2;
    int tx = CLAMPI(cx - tw / 2, R.work_rc.left + px(4), MAXI(R.work_rc.left + px(4), R.work_rc.right - tw - px(4)));
    int ty = br.bottom + px(4);
    if (ty + th > R.work_rc.bottom - px(4))
        ty = br.top - th - px(4);
    SetWindowPos(R.tip, HWND_TOPMOST, tx, ty, tw, th, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(R.tip, NULL, FALSE);
}

/* ---- hollow region frame -------------------------------------------------------- */

static int frame_hit_edges(int cx, int cy, int fw, int fh)
{
    int corn = px(18);
    int e = 0;
    if (cx < R.frame_t + corn) e |= EDGE_L;
    else if (cx >= fw - R.frame_t - corn) e |= EDGE_R;
    if (cy < R.frame_t + corn) e |= EDGE_T;
    else if (cy >= fh - R.frame_t - corn) e |= EDGE_B;
    if ((e == EDGE_T) && cx >= fw / 3 && cx <= fw * 2 / 3)
        return EDGE_L | EDGE_T | EDGE_R | EDGE_B; /* move */
    return e ? e : (EDGE_L | EDGE_T | EDGE_R | EDGE_B);
}

static LPCWSTR edge_cursor_id(int e)
{
    if (e == (EDGE_L | EDGE_T | EDGE_R | EDGE_B)) return IDC_SIZEALL;
    if (e == (EDGE_L | EDGE_T) || e == (EDGE_R | EDGE_B)) return IDC_SIZENWSE;
    if (e == (EDGE_R | EDGE_T) || e == (EDGE_L | EDGE_B)) return IDC_SIZENESW;
    if (e & (EDGE_L | EDGE_R)) return IDC_SIZEWE;
    if (e & (EDGE_T | EDGE_B)) return IDC_SIZENS;
    return IDC_ARROW;
}

static void frame_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, hgt = rc.bottom;
    if (R.frame_img.w != w || R.frame_img.h != hgt) {
        img_destroy(&R.frame_img);
        img_create(&R.frame_img, w, hgt);
    }
    if (R.frame_img.px) {
        Surf s = surf_img(&R.frame_img, 0, 0);
        if (R.state == ST_READY) {
            d_fill(&s, rc, 0x1E1E22u);
            for (int i = 0; i < R.frame_t; i++)
                d_dash_frame(&s, rect_inflate(rc, -i), ACCENT, 0xFFFFFFu, MAXI(6, px(8)));
            int cl = MINI(px(16), MINI(w, hgt) / 4), t = R.frame_t;
            RECT corners[8] = {
                {0, 0, cl, t}, {0, 0, t, cl},
                {w - cl, 0, w, t}, {w - t, 0, w, cl},
                {0, hgt - t, cl, hgt}, {0, hgt - cl, t, hgt},
                {w - cl, hgt - t, w, hgt}, {w - t, hgt - cl, w, hgt},
            };
            for (int i = 0; i < 8; i++)
                d_fill(&s, corners[i], 0xFFFFFFu);
        } else if (R.state == ST_COUNTDOWN) {
            d_fill(&s, rc, ACCENT);
        } else if (R.paused) {
            d_fill(&s, rc, 0x2B2B2Fu);
            for (int i = 0; i < R.frame_t; i++)
                d_dash_frame(&s, rect_inflate(rc, -i), 0xF5A623u, 0x3A3A40u, MAXI(6, px(8)));
        } else {
            d_fill(&s, rc, 0xE5484Du);
        }
        BitBlt(dc, 0, 0, w, hgt, R.frame_img.dc, 0, 0, SRCCOPY);
    }
    EndPaint(h, &ps);
}

static bool rec_set_selection(RECT selection)
{
    R.selection = selection;
    RECT rc = rec_format_region(selection, R.format);
    if (rect_eq(&rc, &R.rc))
        return false;
    R.rc = rc;
    if (R.frame) {
        win_move_frame(R.frame, R.rc, R.frame_t);
        InvalidateRect(R.frame, NULL, FALSE);
    }
    return true;
}

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_PAINT:
        frame_paint(h);
        return 0;
    case WM_SETCURSOR:
        if (R.state == ST_READY && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            RECT cr;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            GetClientRect(h, &cr);
            int e = R.drag_edges ? R.drag_edges : frame_hit_edges(pt.x, pt.y, cr.right, cr.bottom);
            SetCursor(LoadCursorW(NULL, edge_cursor_id(e)));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (R.state == ST_READY) {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT cr;
            GetClientRect(h, &cr);
            R.drag_edges = frame_hit_edges(pt.x, pt.y, cr.right, cr.bottom);
            GetCursorPos(&R.drag_pt);
            R.drag_rc0 = R.selection;
            SetCapture(h);
            tip_hide();
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (R.state == ST_READY && R.drag_edges) {
            POINT pt;
            GetCursorPos(&pt);
            int dx = pt.x - R.drag_pt.x, dy = pt.y - R.drag_pt.y;
            RECT nr = R.drag_rc0;
            int min_sz = 32;
            if (R.drag_edges == (EDGE_L | EDGE_T | EDGE_R | EDGE_B)) {
                int w = nr.right - nr.left, hgt = nr.bottom - nr.top;
                nr.left = CLAMPI(nr.left + dx, R.mon_rc.left, R.mon_rc.right - w);
                nr.top = CLAMPI(nr.top + dy, R.mon_rc.top, R.mon_rc.bottom - hgt);
                nr.right = nr.left + w;
                nr.bottom = nr.top + hgt;
            } else {
                if (R.drag_edges & EDGE_L) nr.left = CLAMPI(nr.left + dx, R.mon_rc.left, nr.right - min_sz);
                if (R.drag_edges & EDGE_R) nr.right = CLAMPI(nr.right + dx, nr.left + min_sz, R.mon_rc.right);
                if (R.drag_edges & EDGE_T) nr.top = CLAMPI(nr.top + dy, R.mon_rc.top, nr.bottom - min_sz);
                if (R.drag_edges & EDGE_B) nr.bottom = CLAMPI(nr.bottom + dy, nr.top + min_sz, R.mon_rc.bottom);
            }
            if (rec_set_selection(nr)) {
                rec_bar_place(R.bar_img.w, R.bar_img.h, true);
                InvalidateRect(R.bar, NULL, FALSE);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
    case WM_CAPTURECHANGED:
        if (R.drag_edges) {
            R.drag_edges = 0;
            if (GetCapture() == h)
                ReleaseCapture();
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void frame_apply_live(bool live)
{
    if (!R.frame)
        return;
    LONG_PTR ex = GetWindowLongPtrW(R.frame, GWL_EXSTYLE);
    if (live)
        ex |= WS_EX_TRANSPARENT;
    else
        ex &= ~WS_EX_TRANSPARENT;
    SetWindowLongPtrW(R.frame, GWL_EXSTYLE, ex);
    R.frame_t = live ? MAXI(2, px(3)) : MAXI(5, px(6));
    win_move_frame(R.frame, R.rc, R.frame_t);
    bool visible = !live || R.show_border;
    ShowWindow(R.frame, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (visible)
        InvalidateRect(R.frame, NULL, FALSE);
}

/* ---- countdown badge ------------------------------------------------------------ */

static LRESULT CALLBACK cd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        Img im;
        if (img_create(&im, rc.right, rc.bottom)) {
            Surf s = surf_img(&im, 0, 0);
            d_fill(&s, rc, ui_pal[P_BG]);
            d_frame(&s, rc, MAXI(1, px(2)), ACCENT);
            WCHAR t[4] = {(WCHAR)(L'0' + CLAMPI(R.cd_val, 1, 9)), 0};
            HGDIOBJ old = SelectObject(im.dc, R.font_cd);
            SetBkMode(im.dc, TRANSPARENT);
            uint32_t fg = ui_pal[P_ICON];
            SetTextColor(im.dc, RGB(fg >> 16, fg >> 8 & 255, fg & 255));
            DrawTextW(im.dc, t, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(im.dc, old);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, im.dc, 0, 0, SRCCOPY);
            img_destroy(&im);
        }
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_LBUTTONUP) {
        PostMessageW(R.bar, WM_TIMER, TMR_CD, 1);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

/* ---- bar layout & themed Surf/d_icon painting ----------------------------------- */

const WCHAR *rec_audio_label(int mode)
{
    switch (mode) {
    case REC_AUD_SYS:  return T(REC_AUD_SYS);
    case REC_AUD_MIC:  return T(REC_AUD_MIC);
    case REC_AUD_BOTH: return T(REC_AUD_BOTH);
    default:           return T(REC_AUD_OFF);
    }
}

static const WCHAR *bar_btn_tip(int id)
{
    switch (id) {
    case RB_FMT:       return L"MP4 / WMV";
    case RB_FPS:       return L"FPS";
    case RB_AUDIO:     return rec_audio_label(R.audio);
    case RB_CURSOR:
    case RB_L_CURSOR:  return T(REC_CURSOR);
    case RB_CLICKFX:   return T(REC_CLICK_FX);
    case RB_COUNTDOWN: return T(REC_COUNTDOWN);
    case RB_START:     return T(REC_START);
    case RB_CANCEL:    return T(REC_CANCEL);
    case RB_L_MUTE:    return R.opt_mute ? T(REC_UNMUTE) : T(REC_MUTE);
    case RB_L_PAUSE:   return R.paused ? T(REC_RESUME) : T(REC_PAUSE);
    case RB_L_DISCARD: return T(REC_DISCARD);
    case RB_L_STOP:    return T(REC_STOP);
    default:           return L"";
    }
}

static void add_btn(int id, int x, int y, int w, int h)
{
    if (R.nbtn < COUNTOF(R.btns)) {
        R.btns[R.nbtn].id = id;
        SetRect(&R.btns[R.nbtn].rc, x, y, x + w, y + h);
        R.nbtn++;
    }
}

static void add_sep(int *x)
{
    int sep_w = px(9);
    if (R.nsep < COUNTOF(R.seps))
        R.seps[R.nsep++] = *x + sep_w / 2;
    *x += sep_w;
}

static int bar_hit(POINT p)
{
    for (int i = 0; i < R.nbtn; i++)
        if (PtInRect(&R.btns[i].rc, p))
            return R.btns[i].id;
    return RB_NONE;
}

static RECT bar_btn_rc(int id)
{
    for (int i = 0; i < R.nbtn; i++)
        if (R.btns[i].id == id)
            return R.btns[i].rc;
    return (RECT){0, 0, 0, 0};
}

static void rec_bar_place(int bw, int bh, bool move_win)
{
    int gap = R.frame_t + px(6);
    int wx = R.rc.right - bw;
    int wy = R.rc.bottom + gap;
    if (wy + bh > R.work_rc.bottom)
        wy = R.rc.top - gap - bh;
    if (wy < R.work_rc.top) {
        wx = R.work_rc.right - bw - px(14);
        wy = R.work_rc.bottom - bh - px(14);
    }
    wx = CLAMPI(wx, R.work_rc.left + px(4), MAXI(R.work_rc.left + px(4), R.work_rc.right - bw - px(4)));
    wy = CLAMPI(wy, R.work_rc.top + px(4), MAXI(R.work_rc.top + px(4), R.work_rc.bottom - bh - px(4)));
    if (move_win && R.bar)
        SetWindowPos(R.bar, HWND_TOPMOST, wx, wy, bw, bh, SWP_NOACTIVATE | SWP_NOZORDER);
}

static void rec_bar_layout(void)
{
    R.nbtn = 0;
    R.nsep = 0;
    int pad = px(4), bs = px(30), by = pad, bh = 2 * pad + bs;
    int x = pad + px(6);
    if (R.state == ST_READY) {
        x += px(76); /* size readout: e.g. 1920x1080 */
        add_sep(&x);
        add_btn(RB_FMT, x, by, px(42), bs); x += px(42);
        add_btn(RB_FPS, x, by, px(50), bs); x += px(50);
        if (R.format == REC_FORMAT_MP4) {
            add_btn(RB_AUDIO, x, by, px(76), bs); x += px(76);
        }
        add_sep(&x);
        add_btn(RB_CURSOR, x, by, bs, bs); x += bs;
        add_btn(RB_CLICKFX, x, by, bs, bs); x += bs;
        add_btn(RB_COUNTDOWN, x, by, bs, bs); x += bs;
        add_sep(&x);
        add_btn(RB_START, x, by, bs, bs); x += bs;
        add_btn(RB_CANCEL, x, by, bs, bs); x += bs;
        x += pad;
    } else {
        /* Live recording bar: [dot + time  fmt  size] | [cur] [mute?] [pause] | [discard] [stop] */
        x += px(188);
        add_sep(&x);
        add_btn(RB_L_CURSOR, x, by, bs, bs); x += bs;
        if (R.active_audio) {
            add_btn(RB_L_MUTE, x, by, bs, bs); x += bs;
        }
        add_btn(RB_L_PAUSE, x, by, bs, bs); x += bs;
        add_sep(&x);
        add_btn(RB_L_DISCARD, x, by, bs, bs); x += bs;
        add_btn(RB_L_STOP, x, by, bs, bs); x += bs;
        x += pad;
    }
    if (R.audio_warning[0])
        bh += px(22);
    int bw = x;
    if (R.bar_img.w != bw || R.bar_img.h != bh) {
        img_destroy(&R.bar_img);
        img_create(&R.bar_img, bw, bh);
    }
}

static void draw_label_in(HDC dc, HFONT font, RECT rc, const WCHAR *text, uint32_t col, UINT align)
{
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(col >> 16, col >> 8 & 255, col & 255));
    DrawTextW(dc, text, -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}

static void rec_time_str(WCHAR *out, int cap, bool with_paused)
{
    if (R.state == ST_SAVING) {
        lstrcpynW(out, T(REC_SAVING), cap);
        return;
    }
    double active_ms = 0.0;
    if (R.started_set) {
        double ref = R.paused ? R.paused_at : now_ms();
        active_ms = ref - R.started_at - R.paused_total;
        if (active_ms < 0.0)
            active_ms = 0.0;
    }
    int sec = (int)(active_ms / 1000.0);
    WCHAR tm[24];
    if (sec >= 3600)
        wsprintfW(tm, L"%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
    else
        wsprintfW(tm, L"%02d:%02d", sec / 60, sec % 60);
    if (with_paused && R.paused)
        wsprintfW(out, L"%s  %s", tm, T(REC_PAUSED));
    else
        lstrcpynW(out, tm, cap);
}

static void rec_bar_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC win = BeginPaint(h, &ps);
    if (!R.bar_img.px) {
        EndPaint(h, &ps);
        return;
    }
    RECT all = {0, 0, R.bar_img.w, R.bar_img.h};
    Surf s = surf_img(&R.bar_img, 0, 0);
    d_fill(&s, all, ui_pal[P_BG]);
    d_frame(&s, all, 1, ui_pal[P_EDGE]);

    int pad = px(4);
    if (R.audio_warning[0]) {
        RECT note = {pad + px(6), all.bottom - px(22), all.right - pad, all.bottom - pad};
        draw_label_in(R.bar_img.dc, R.font_ui, note, R.audio_warning, ui_pal[P_WARN], DT_LEFT);
    }
    int controls_bottom = R.btns[0].rc.bottom + pad;
    for (int i = 0; i < R.nsep; i++) {
        RECT sep = {R.seps[i], pad + px(6), R.seps[i] + 1, controls_bottom - pad - px(6)};
        d_fill(&s, sep, ui_pal[P_SEP]);
    }

    float isz = (float)px(18);
    if (R.state == ST_READY) {
        WCHAR sz_txt[32];
        wsprintfW(sz_txt, L"%d\x00D7%d", R.rc.right - R.rc.left, R.rc.bottom - R.rc.top);
        RECT sr = {pad + px(6), 0, pad + px(6) + px(76), all.bottom};
        draw_label_in(R.bar_img.dc, R.font_ui, sr, sz_txt, ui_pal[P_NOTE], DT_LEFT);

        for (int i = 0; i < R.nbtn; i++) {
            int id = R.btns[i].id;
            RECT b = R.btns[i].rc;
            bool disabled = (id == RB_AUDIO && R.format != REC_FORMAT_MP4) || (id == RB_CLICKFX && !R.opt_cursor);
            bool active = (id == RB_CURSOR && R.opt_cursor) ||
                          (id == RB_CLICKFX && R.opt_cursor && R.click_fx) ||
                          (id == RB_AUDIO && R.format == REC_FORMAT_MP4 && R.audio != REC_AUD_OFF) ||
                          (id == RB_COUNTDOWN && R.countdown > 0);
            if (active)
                d_fill(&s, rect_inflate(b, -px(2)), ui_pal[P_ON]);
            else if (!disabled && R.hover == id)
                d_fill(&s, rect_inflate(b, -px(2)), ui_pal[R.down == id ? P_DOWN : P_HOVER]);

            uint32_t fg = ui_pal[disabled ? P_ICON_OFF : (id == RB_START) ? P_OK : active ? P_ICON_ON : P_ICON];
            if (id == RB_START) {
                d_icon(&s, IC_PLAY, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            } else if (id == RB_FMT) {
                draw_label_in(R.bar_img.dc, R.font_ui, b, fmt_name(R.format), fg, DT_CENTER);
            } else if (id == RB_FPS) {
                WCHAR t[16];
                wsprintfW(t, L"%d fps", active_fps());
                draw_label_in(R.bar_img.dc, R.font_ui, b, t, fg, DT_CENTER);
            } else if (id == RB_AUDIO) {
                int ic = R.audio == REC_AUD_OFF ? IC_VOLUME_OFF : R.audio == REC_AUD_MIC ? IC_MIC : IC_VOLUME;
                float aisz = (float)px(15);
                d_icon(&s, ic, (float)(b.left + px(5)), (float)(b.top + b.bottom) * 0.5f - aisz * 0.5f, aisz, fg);
                RECT tr = {b.left + px(23), b.top, b.right - px(3), b.bottom};
                draw_label_in(R.bar_img.dc, R.font_ui, tr, rec_audio_label(R.audio), fg, DT_LEFT);
            } else if (id == RB_CURSOR) {
                d_icon(&s, IC_CURSOR, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            } else if (id == RB_CLICKFX) {
                float cx = (float)(b.left + b.right) * 0.5f, cy = (float)(b.top + b.bottom) * 0.5f;
                d_ellipse(&s, cx, cy, (float)px(7), (float)px(7), 1.5f * R.s, fg, 220);
                d_disc(&s, cx, cy, (float)px(3), fg, 255);
            } else if (id == RB_COUNTDOWN) {
                WCHAR t[12];
                wsprintfW(t, L"%ds", CLAMPI(R.countdown, 0, 9));
                draw_label_in(R.bar_img.dc, R.font_ui, b, t, fg, DT_CENTER);
            } else if (id == RB_CANCEL) {
                d_icon(&s, IC_CLOSE, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                       (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
            }
        }
    } else {
        float cy = (float)controls_bottom * 0.5f;
        bool lit = R.state == ST_SAVING || !R.started_set || ((GetTickCount64() / 500) & 1) == 0;
        uint32_t dot_col = R.state == ST_SAVING ? ui_pal[P_NOTE]
                           : R.paused           ? ui_pal[P_WARN]
                           : lit                ? 0xFF453Au
                                                : 0x6E2628u;
        d_disc(&s, (float)(pad + px(11)), cy, (float)px(4), dot_col, 255);

        int text_x = pad + px(22);
        int text_r = pad + px(6) + px(188);
        if (R.state == ST_SAVING || R.paused) {
            WCHAR tm[48];
            rec_time_str(tm, COUNTOF(tm), true);
            RECT tr = {text_x, 0, text_r, controls_bottom};
            draw_label_in(R.bar_img.dc, R.font_ui, tr, tm, ui_pal[R.state == ST_SAVING ? P_NOTE : P_WARN], DT_LEFT);
        } else {
            WCHAR tm[32], sz[24], sub[48];
            rec_time_str(tm, COUNTOF(tm), false);
            RECT tr = {text_x, 0, text_r, controls_bottom};
            draw_label_in(R.bar_img.dc, R.font_ui, tr, tm, ui_pal[P_ICON], DT_LEFT);
            HGDIOBJ old = SelectObject(R.bar_img.dc, R.font_ui);
            SIZE tsz = {0, 0};
            GetTextExtentPoint32W(R.bar_img.dc, tm, lstrlenW(tm), &tsz);
            SelectObject(R.bar_img.dc, old);
            format_bytes_short(R.file_bytes, sz);
            wsprintfW(sub, L"  %s  %s", fmt_name(R.format), sz);
            RECT subr = {text_x + tsz.cx, 0, text_r, controls_bottom};
            if (subr.left < subr.right)
                draw_label_in(R.bar_img.dc, R.font_ui, subr, sub, ui_pal[P_NOTE], DT_LEFT);
        }

        for (int i = 0; i < R.nbtn; i++) {
            int id = R.btns[i].id;
            RECT b = R.btns[i].rc;
            bool disabled = R.state == ST_SAVING;
            bool active = (id == RB_L_CURSOR && R.opt_cursor) ||
                          (id == RB_L_MUTE && !R.opt_mute) ||
                          (id == RB_L_PAUSE && R.paused);
            if (!disabled && active)
                d_fill(&s, rect_inflate(b, -px(2)), ui_pal[P_ON]);
            else if (!disabled && R.hover == id)
                d_fill(&s, rect_inflate(b, -px(2)), ui_pal[R.down == id ? P_DOWN : P_HOVER]);
            int ic = IC_STOP;
            if (id == RB_L_CURSOR) ic = IC_CURSOR;
            else if (id == RB_L_MUTE)
                ic = (R.active_audio == REC_AUD_SYS) ? (R.opt_mute ? IC_VOLUME_OFF : IC_VOLUME)
                                              : (R.opt_mute ? IC_MIC_OFF : IC_MIC);
            else if (id == RB_L_PAUSE) ic = R.paused ? IC_PLAY : IC_PAUSE;
            else if (id == RB_L_DISCARD) ic = IC_TRASH;
            uint32_t fg;
            if (disabled)
                fg = ui_pal[P_ICON_OFF];
            else if (id == RB_L_STOP)
                fg = ui_pal == kPalDark ? 0xFF6065u : 0xD93025u;
            else
                fg = ui_pal[active ? P_ICON_ON : P_ICON];
            d_icon(&s, ic, (float)(b.left + b.right) * 0.5f - isz * 0.5f,
                   (float)(b.top + b.bottom) * 0.5f - isz * 0.5f, isz, fg);
        }
    }
    BitBlt(win, 0, 0, all.right, all.bottom, R.bar_img.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}

/* ---- worker & state transitions ------------------------------------------------- */

static DWORD WINAPI rec_worker(void *arg)
{
    (void)arg;
    if (WaitForSingleObject(R.stop_ev, 0) == WAIT_OBJECT_0 ||
        InterlockedCompareExchange(&R.opt_discard, 0, 0) != 0 ||
        !recording_temp(R.out_path, fmt_ext(R.format), R.temp_path, COUNTOF(R.temp_path))) {
        PostMessageW(R.bar, REC_WM_DONE, FALSE, 0);
        return 0;
    }

    RecParams p;
    memset(&p, 0, sizeof p);
    p.region = R.rc;
    lstrcpynW(p.path, R.temp_path, COUNTOF(p.path));
    p.format = R.format;
    p.options = R.base_opts;
    p.options.fps = active_fps();
    p.audio = R.format == REC_FORMAT_MP4 ? R.audio : REC_AUD_OFF;
    p.click_fx = R.click_fx;
    p.cursor = &R.opt_cursor;
    p.mute = &R.opt_mute;

    unsigned written = 0;
    HRESULT close_hr = S_OK;
    HRESULT run_hr = rec_session_run(&p, R.stop_ev, R.pause_ev, R.changed_ev, 0, R.bar, R.output, &written, &close_hr);

    bool published = false;
    if (InterlockedCompareExchange(&R.opt_discard, 0, 0) == 0 && written && SUCCEEDED(close_hr)) {
        published = rec_publish(R.out_path, R.temp_path, R.output);
        if (!published)
            rec_log(L"publish", HRESULT_FROM_WIN32(GetLastError()));
    } else if (!DeleteFileW(R.temp_path)) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND)
            rec_log(L"discard", HRESULT_FROM_WIN32(error));
    }

    PostMessageW(R.bar, REC_WM_DONE, published && SUCCEEDED(run_hr), 0);
    return 0;
}

static void rec_hotkeys_ready(bool on)
{
    if (!R.bar)
        return;
    if (on) {
        RegisterHotKey(R.bar, HK_READY_START, 0, VK_RETURN);
        RegisterHotKey(R.bar, HK_READY_CANCEL, 0, VK_ESCAPE);
    } else {
        UnregisterHotKey(R.bar, HK_READY_START);
        UnregisterHotKey(R.bar, HK_READY_CANCEL);
    }
}

static void rec_hotkeys_live(bool on)
{
    if (!R.bar)
        return;
    if (on)
        RegisterHotKey(R.bar, HK_LIVE_PAUSE, MOD_CONTROL | MOD_SHIFT, 'P');
    else
        UnregisterHotKey(R.bar, HK_LIVE_PAUSE);
}

static void rec_begin_worker(void)
{
    if (R.cd) {
        DestroyWindow(R.cd);
        R.cd = NULL;
    }
    KillTimer(R.bar, TMR_CD);
    KillTimer(R.bar, TMR_WATCH);
    rec_hotkeys_ready(false);
    int previous_fps = R.base_opts.fps;
    /* A dedicated GIF capture may cap a video preference without changing the next video. */
    if (!R.fmt_changed && R.format != R.default_format)
        previous_fps = rec_fps_for_format(R.format, previous_fps);
    int fps = active_fps();
    if (config_set_rec(R.fmt_changed ? R.format : -1, fps != previous_fps ? fps : -1, R.countdown,
                       R.opt_cursor != 0, R.click_fx, R.audio)) {
        HWND prefs = ipc_find_dialog(SETTINGS_MARK);
        if (prefs)
            PostMessageW(prefs, SETTINGS_WM_REC_PREFS, 0, 0);
    }
    rec_make_out_path();

    R.state = ST_RECORDING;
    R.started_set = false;
    R.paused = false;
    InterlockedExchange(&R.opt_discard, 0);
    R.paused_total = 0.0;
    R.file_bytes = 0;
    R.active_audio = REC_AUD_OFF;
    R.hover = R.down = RB_NONE;
    frame_apply_live(true);
    rec_bar_layout();
    rec_bar_place(R.bar_img.w, R.bar_img.h, true);
    ShowWindow(R.bar, SW_SHOWNOACTIVATE);
    InvalidateRect(R.bar, NULL, FALSE);
    rec_hotkeys_live(true);
    SetTimer(R.bar, TMR_TICK, 200, NULL);

    R.worker_th = CreateThread(NULL, 0, rec_worker, NULL, 0, NULL);
    if (!R.worker_th) {
        R.ok = false;
        DestroyWindow(R.bar);
    }
}

static void rec_start_countdown_or_run(void)
{
    if (R.state != ST_READY)
        return;
    tip_hide();
    if (R.countdown <= 0) {
        rec_begin_worker();
        return;
    }
    R.state = ST_COUNTDOWN;
    R.cd_val = R.countdown;
    ShowWindow(R.bar, SW_HIDE);
    frame_apply_live(true);
    int sz = px(92);
    int cx = R.rc.left + (R.rc.right - R.rc.left - sz) / 2;
    int cy = R.rc.top + (R.rc.bottom - R.rc.top - sz) / 2;
    R.cd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, REC_CD_CLASS, L"", WS_POPUP,
                           cx, cy, sz, sz, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (R.cd) {
        SetWindowDisplayAffinity(R.cd, 0x11);
        SetLayeredWindowAttributes(R.cd, 0, 232, LWA_ALPHA);
        int round = 2;
        DwmSetWindowAttribute(R.cd, 33, &round, sizeof round);
        ShowWindow(R.cd, SW_SHOWNOACTIVATE);
        UpdateWindow(R.cd);
    }
    SetTimer(R.bar, TMR_CD, 1000, NULL);
}

static void rec_cancel_exit(void)
{
    InterlockedExchange(&R.opt_discard, 1);
    R.ok = false;
    DestroyWindow(R.bar);
}

static void rec_stop_click(void)
{
    if (R.state == ST_READY || R.state == ST_COUNTDOWN) {
        rec_cancel_exit();
        return;
    }
    if (R.state != ST_RECORDING)
        return;
    R.state = ST_SAVING;
    tip_hide();
    if (R.stop_ev)
        SetEvent(R.stop_ev);
    if (R.changed_ev)
        SetEvent(R.changed_ev);
    if (R.bar)
        InvalidateRect(R.bar, NULL, FALSE);
}

static void rec_discard_click(void)
{
    if (R.state != ST_RECORDING)
        return;
    InterlockedExchange(&R.opt_discard, 1);
    rec_stop_click();
}

static void rec_pause_toggle(void)
{
    if (R.state != ST_RECORDING || !R.started_set)
        return;
    double t = now_ms();
    if (R.paused) {
        R.paused_total += t - R.paused_at;
        R.paused = false;
        if (R.pause_ev)
            ResetEvent(R.pause_ev);
    } else {
        R.paused_at = t;
        R.paused = true;
        if (R.pause_ev)
            SetEvent(R.pause_ev);
    }
    if (R.changed_ev)
        SetEvent(R.changed_ev);
    rec_publish_state(R.paused ? REC_ON_PAUSE : REC_RUNNING);
    if (R.frame && R.show_border)
        InvalidateRect(R.frame, NULL, FALSE);
    if (R.bar)
        InvalidateRect(R.bar, NULL, FALSE);
}

static void rec_handle_click(int id)
{
    bool relayout = false;
    if (R.state == ST_SAVING)
        return;
    switch (id) {
    case RB_FMT:
        R.format = (R.format + 1) % (REC_FORMAT_WMV + 1);
        rec_set_selection(R.selection);
        R.fmt_changed = true;
        relayout = true;
        break;
    case RB_FPS: {
        int index = (rec_fps_index(active_fps()) + 1) % rec_fps_count(R.format);
        if (R.format == REC_FORMAT_GIF)
            R.fps_gif = rec_frame_rates[index];
        else
            R.fps_mp4 = rec_frame_rates[index];
        break;
    }
    case RB_AUDIO:
        if (R.format == REC_FORMAT_MP4)
            R.audio = (R.audio + 1) % REC_AUD_COUNT;
        break;
    case RB_CURSOR:
    case RB_L_CURSOR:
        InterlockedExchange(&R.opt_cursor, R.opt_cursor ? 0 : 1);
        break;
    case RB_CLICKFX:
        if (R.opt_cursor)
            R.click_fx = !R.click_fx;
        break;
    case RB_COUNTDOWN:
        R.countdown = R.countdown > 0 ? 0 : (R.saved_cd > 0 ? R.saved_cd : 3);
        break;
    case RB_START:
        rec_start_countdown_or_run();
        return;
    case RB_CANCEL:
        rec_cancel_exit();
        return;
    case RB_L_MUTE:
        InterlockedExchange(&R.opt_mute, R.opt_mute ? 0 : 1);
        break;
    case RB_L_PAUSE:
        rec_pause_toggle();
        return;
    case RB_L_DISCARD:
        rec_discard_click();
        return;
    case RB_L_STOP:
        rec_stop_click();
        return;
    default:
        return;
    }
    if (R.bar) {
        if (relayout) {
            rec_bar_layout();
            rec_bar_place(R.bar_img.w, R.bar_img.h, true);
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(R.bar, &pt);
            R.hover = bar_hit(pt);
        }
        InvalidateRect(R.bar, NULL, FALSE);
        if (R.hover != RB_NONE)
            tip_show(bar_btn_tip(R.hover), bar_btn_rc(R.hover));
        else
            tip_hide();
    }
}

static LRESULT CALLBACK bar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        SetWindowDisplayAffinity(h, 0x11);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(h, &p);
        return bar_hit(p) != RB_NONE ? HTCLIENT : HTCAPTION;
    }
    case WM_EXITSIZEMOVE: {
        RECT wr;
        if (GetWindowRect(h, &wr)) {
            int w = wr.right - wr.left, hgt = wr.bottom - wr.top;
            int x = CLAMPI(wr.left, R.work_rc.left + px(4), MAXI(R.work_rc.left + px(4), R.work_rc.right - w - px(4)));
            int y = CLAMPI(wr.top, R.work_rc.top + px(4), MAXI(R.work_rc.top + px(4), R.work_rc.bottom - hgt - px(4)));
            if (x != wr.left || y != wr.top)
                SetWindowPos(h, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_PAINT:
        rec_bar_paint(h);
        return 0;
    case WM_TIMER:
        if (wp == TMR_WATCH) {
            if ((R.state == ST_READY || R.state == ST_COUNTDOWN) && R.stop_ev &&
                WaitForSingleObject(R.stop_ev, 0) == WAIT_OBJECT_0)
                rec_cancel_exit();
        } else if (wp == TMR_CD) {
            if (lp == 1 || --R.cd_val <= 0)
                rec_begin_worker();
            else if (R.cd)
                InvalidateRect(R.cd, NULL, FALSE);
        } else if (wp == TMR_TICK) {
            double now = now_ms();
            if (R.state == ST_RECORDING && now - R.size_at >= 1000.0) {
                R.size_at = now;
                WIN32_FILE_ATTRIBUTE_DATA fad;
                if (R.temp_path[0] && GetFileAttributesExW(R.temp_path, GetFileExInfoStandard, &fad))
                    R.file_bytes = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
            }
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_HOTKEY:
        if (wp == HK_READY_START) {
            if (R.state == ST_READY)
                rec_start_countdown_or_run();
            else if (R.state == ST_COUNTDOWN)
                rec_begin_worker();
        } else if (wp == HK_READY_CANCEL) {
            if (R.state == ST_READY || R.state == ST_COUNTDOWN)
                rec_cancel_exit();
        } else if (wp == HK_LIVE_PAUSE) {
            rec_pause_toggle();
        }
        return 0;
    case WM_MOUSEMOVE: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = bar_hit(p);
        if (at != R.hover) {
            R.hover = at;
            InvalidateRect(h, NULL, FALSE);
            if (at != RB_NONE)
                tip_show(bar_btn_tip(at), bar_btn_rc(at));
            else
                tip_hide();
        }
        SetCursor(LoadCursorW(NULL, IDC_ARROW));
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE:
        if (R.hover != RB_NONE || (!GetCapture() && R.down != RB_NONE)) {
            R.hover = RB_NONE;
            if (GetCapture() != h)
                R.down = RB_NONE;
            tip_hide();
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        R.down = bar_hit(p);
        if (R.down != RB_NONE)
            SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int at = bar_hit(p), was = R.down;
        R.down = RB_NONE;
        if (GetCapture() == h)
            ReleaseCapture();
        InvalidateRect(h, NULL, FALSE);
        if (at != RB_NONE && at == was)
            rec_handle_click(at);
        return 0;
    }
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (R.down != RB_NONE) {
            R.down = RB_NONE;
            InvalidateRect(h, NULL, FALSE);
        }
        if (m == WM_CANCELMODE && GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_CLOSE:
        rec_stop_click();
        return 0;
    case REC_WM_STARTED:
    case REC_WM_AUDIO_LOST: {
        bool lost = m == REC_WM_AUDIO_LOST;
        if (!lost) {
            R.started_at = now_ms();
            R.started_set = true;
        }
        R.active_audio = lost ? (int)lp : (int)wp;
        if (R.format == REC_FORMAT_MP4 && R.active_audio != R.audio) {
            wsprintfW(R.audio_warning, lost ? T(REC_AUD_LOST) : T(REC_AUD_MISSING),
                      rec_audio_label(lost ? (int)wp : R.audio & ~R.active_audio),
                      rec_audio_label(R.active_audio));
            SetWindowTextW(h, R.audio_warning);
            NotifyWinEvent(EVENT_SYSTEM_ALERT, h, OBJID_WINDOW, CHILDID_SELF);
        }
        if (R.active_audio || R.audio_warning[0]) {
            rec_bar_layout();
            if (lost) {
                R.down = R.hover = RB_NONE;
                tip_hide();
                SetWindowPos(h, NULL, 0, 0, R.bar_img.w, R.bar_img.h, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
                SendMessageW(h, WM_EXITSIZEMOVE, 0, 0); /* keep a user-positioned bar in its work area */
            } else {
                rec_bar_place(R.bar_img.w, R.bar_img.h, true);
            }
        }
        if (!lost)
            rec_publish_state(REC_RUNNING);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case REC_WM_DONE:
        R.ok = wp != 0 && InterlockedCompareExchange(&R.opt_discard, 0, 0) == 0;
        DestroyWindow(h);
        return 0;
    case REC_WM_BORDER:
        if (R.show_border != (wp != 0)) {
            R.show_border = wp != 0;
            if (R.frame && R.state != ST_READY)
                ShowWindow(R.frame, R.show_border ? SW_SHOWNOACTIVATE : SW_HIDE);
        }
        return 0;
    case REC_WM_CONTROL:
        if (R.state == ST_RECORDING && R.started_set) {
            if (wp == REC_CTL_END)
                rec_stop_click();
            else if ((wp == REC_CTL_PAUSE && !R.paused) || (wp == REC_CTL_RESUME && R.paused))
                rec_pause_toggle();
        }
        return 0;
    case WM_DESTROY:
        rec_publish_state(REC_IDLE);
        KillTimer(h, TMR_TICK);
        KillTimer(h, TMR_CD);
        KillTimer(h, TMR_WATCH);
        rec_hotkeys_ready(false);
        rec_hotkeys_live(false);
        if (R.tip) { DestroyWindow(R.tip); R.tip = NULL; }
        if (R.cd) { DestroyWindow(R.cd); R.cd = NULL; }
        if (R.frame) { DestroyWindow(R.frame); R.frame = NULL; }
        PostQuitMessage(InterlockedCompareExchange(&R.opt_discard, 0, 0) != 0 ? EXIT_CANCELLED
                        : R.ok ? EXIT_OK : EXIT_FAIL);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

int rec_main(int argc, WCHAR **argv)
{
    RECT rc;
    if ((argc != 7 && argc != 9 && argc != 10 && argc != 13 && argc != 14) ||
        !rec_region(argv + 2, &rc) || !argv[6][0] || lstrlenW(argv[6]) >= COUNTOF(R.base_path))
        return EXIT_USAGE;

    memset(&R, 0, sizeof R);
    Config cfg;
    config_load(&cfg);
    ui_pal = theme_is_dark(cfg.theme) ? kPalDark : kPalLight;

    R.base_opts = cfg.recording;
    R.show_border = cfg.rec_border;
    if (argc >= 13) {
        if (!rec_int(argv[10], &R.base_opts.fps) || rec_fps_index(R.base_opts.fps) < 0 ||
            !rec_int(argv[11], &R.base_opts.quality) || R.base_opts.quality < 0 ||
            R.base_opts.quality >= REC_QUALITY_COUNT ||
            !rec_parse_kbps(argv[12], &R.base_opts.kbps))
            return EXIT_USAGE;
        if (argc == 14) {
            if (!arg_eq(argv[13], L"0") && !arg_eq(argv[13], L"1"))
                return EXIT_USAGE;
            R.show_border = argv[13][0] == L'1';
        }
    }

    if (path_ext_eq(argv[6], L".gif"))
        R.format = REC_FORMAT_GIF;
    else if (path_ext_eq(argv[6], L".wmv"))
        R.format = REC_FORMAT_WMV;
    else
        R.format = REC_FORMAT_MP4;
    R.fps_mp4 = R.base_opts.fps;
    R.fps_gif = rec_fps_for_format(REC_FORMAT_GIF, R.base_opts.fps);
    R.default_format = cfg.rec_format;
    R.countdown = cfg.rec_countdown;
    R.saved_cd = cfg.rec_countdown > 0 ? cfg.rec_countdown : 3;
    R.audio = cfg.rec_audio;
    R.click_fx = cfg.rec_click_fx;
    R.opt_cursor = cfg.rec_cursor ? 1 : 0;
    R.opt_mute = 0;

    if (argc >= 9) {
        int stop, result;
        if (!rec_int(argv[7], &stop) || !rec_int(argv[8], &result) || stop <= 0 || result <= 0)
            return EXIT_USAGE;
        if (argc >= 10) {
            int owner;
            if (!rec_int(argv[9], &owner))
                return EXIT_USAGE;
            R.owner = (HWND)(INT_PTR)owner;
        }
        HANDLE mapping = (HANDLE)(INT_PTR)result;
        R.output = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof *R.output);
        CloseHandle(mapping);
        if (!R.output)
            return EXIT_FAIL;
        R.stop_ev = (HANDLE)(INT_PTR)stop;
        R.own_stop = false;
    } else {
        R.stop_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
        R.own_stop = true;
    }
    R.pause_ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    R.changed_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!R.stop_ev || !R.pause_ev || !R.changed_ev) {
        if (R.output) UnmapViewOfFile(R.output);
        if (R.stop_ev && R.own_stop) CloseHandle(R.stop_ev);
        if (R.pause_ev) CloseHandle(R.pause_ev);
        if (R.changed_ev) CloseHandle(R.changed_ev);
        return EXIT_FAIL;
    }

    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONULL), &mi) ||
        !IntersectRect(&rc, &rc, &mi.rcMonitor) || rc.right - rc.left < 2 || rc.bottom - rc.top < 2) {
        if (R.output) UnmapViewOfFile(R.output);
        if (R.own_stop) CloseHandle(R.stop_ev);
        CloseHandle(R.pause_ev);
        CloseHandle(R.changed_ev);
        return EXIT_FAIL;
    }
    R.mon_rc = mi.rcMonitor;
    R.work_rc = mi.rcWork;
    rec_set_selection(rc);
    lstrcpynW(R.base_path, argv[6], COUNTOF(R.base_path));

    POINT centre = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    R.s = dpi_scale_at(centre);
    if (R.s < 1.f)
        R.s = 1.f;
    R.state = ST_READY;
    R.frame_t = MAXI(5, px(6));

    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = bar_proc;
    wc.lpszClassName = REC_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = frame_proc;
    wc.lpszClassName = REC_FRAME_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = cd_proc;
    wc.lpszClassName = REC_CD_CLASS;
    RegisterClassW(&wc);
    wc.lpfnWndProc = tip_proc;
    wc.lpszClassName = REC_TIP_CLASS;
    RegisterClassW(&wc);

    R.font_ui = CreateFontW(-px(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, T(FONT));
    R.font_cd = CreateFontW(-px(46), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, T(FONT));

    R.frame = win_make_frame(REC_FRAME_CLASS, R.rc, R.frame_t, WS_EX_LAYERED);
    rec_bar_layout();
    R.bar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, REC_CLASS, L"sniplite recording",
                            WS_POPUP, 0, 0, R.bar_img.w, R.bar_img.h, NULL, NULL, inst, NULL);
    int code = EXIT_FAIL;
    if (R.bar && R.bar_img.px) {
        int round = 1; /* DWMWCP_DONOTROUND: square corners matching screenshot toolbar */
        DwmSetWindowAttribute(R.bar, 33, &round, sizeof round);
        rec_bar_place(R.bar_img.w, R.bar_img.h, true);
        rec_hotkeys_ready(true);
        if (!R.own_stop)
            SetTimer(R.bar, TMR_WATCH, 200, NULL);

        if (R.frame) {
            ShowWindow(R.frame, SW_SHOWNOACTIVATE);
            UpdateWindow(R.frame);
        }
        ShowWindow(R.bar, SW_SHOWNOACTIVATE);
        UpdateWindow(R.bar);

        MSG msg;
        while (GetMessageW(&msg, NULL, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        code = (int)msg.wParam;
    } else if (R.frame) {
        DestroyWindow(R.frame);
        R.frame = NULL;
    }

    if (R.worker_th) {
        SetEvent(R.stop_ev);
        if (R.changed_ev)
            SetEvent(R.changed_ev);
        WaitForSingleObject(R.worker_th, INFINITE);
        CloseHandle(R.worker_th);
        R.worker_th = NULL;
    }
    img_destroy(&R.bar_img);
    img_destroy(&R.frame_img);
    if (R.font_ui) DeleteObject(R.font_ui);
    if (R.font_cd) DeleteObject(R.font_cd);
    if (R.output) UnmapViewOfFile(R.output);
    if (R.stop_ev) CloseHandle(R.stop_ev);
    CloseHandle(R.pause_ev);
    CloseHandle(R.changed_ev);
    return code;
}

int rec_test_main(int argc, WCHAR **argv)
{
    RECT rc;
    int sec;
    if (argc < 8 || !rec_region(argv + 2, &rc) || !rec_int(argv[6], &sec) || sec <= 0 || sec > INT32_MAX / 1000)
        return 2;
    Config cfg;
    config_load(&cfg);
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONULL), &mi) ||
        !IntersectRect(&rc, &rc, &mi.rcMonitor) || rc.right - rc.left < 2 || rc.bottom - rc.top < 2)
        return 1;
    volatile LONG cursor = 1, mute = 0;
    RecParams p;
    memset(&p, 0, sizeof p);
    lstrcpynW(p.path, argv[7], COUNTOF(p.path));
    p.format = path_ext_eq(argv[7], L".gif") ? REC_FORMAT_GIF
             : path_ext_eq(argv[7], L".wmv") ? REC_FORMAT_WMV : REC_FORMAT_MP4;
    p.region = rec_format_region(rc, p.format);
    p.options = cfg.recording;
    p.audio = REC_AUD_OFF;
    p.click_fx = false;
    p.cursor = &cursor;
    p.mute = &mute;

    unsigned written = 0;
    HRESULT close_hr = S_OK;
    HRESULT hr = rec_session_run(&p, NULL, NULL, NULL, sec * 1000, NULL, NULL, &written, &close_hr);
    if (SUCCEEDED(hr))
        hr = close_hr;
    if (FAILED(hr))
        DeleteFileW(p.path);
    rec_log(SUCCEEDED(hr) ? L"done" : L"run", hr);
    return SUCCEEDED(hr) ? 0 : 1;
}
