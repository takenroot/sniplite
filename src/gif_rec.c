/* rec.c: the GIF recorder: a region of the screen is read a few times a second
 * and written to a GIF file.
 *
 * The shape of scroll.c: the capture closes and its selection becomes the
 * region; a thin ring around the region shows where the recording is, and a
 * small panel beside it shows the time, the number of frames and the size of
 * the file; the panel can be dragged out of the way by its body. Ctrl+Enter
 * stops the recording and keeps the file, Esc stops it and throws it away,
 * Ctrl+Shift+P pauses and resumes.
 *
 * A frame is held in memory until the picture changes or the recording ends,
 * so a still screen adds no frames and its delay stays exact.
 *
 * The window helpers of scroll.c are written again here, small and plainly, so
 * that the file the author reads is only the new code. */
#include "common.h"
#include "config.h"
#include "draw.h"
#include "gif.h"
#include "image.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "shot.h"
#include "ov_layout.inc"
#include <dwmapi.h>
#include <math.h>
#include <shlobj.h>

#define REC_CLASS L"sniplite.rec"
#define MAX_FILE (256u << 20) /* the size of the file: the recording stops there */
#define MAX_PX 1280          /* a region that is bigger is scaled down to fit this */
#define MAX_PY 720
#define TIMER_GRAB 1
#define HK_CANCEL 1
#define HK_STOP 2
#define HK_PAUSE 3
#define REC_MAX_RIPPLE 8

extern uint8_t O[];            /* the capture's state (ov_layout.inc) */
extern const uint32_t *ui_pal; /* the bars' colors, by P_* (ov_base.S, main.c) */

typedef struct {
    HCURSOR handle;
    int hot_x, hot_y;
    Img image;
} RecCursor;

typedef struct {
    bool active, right;
    int x, y;
    double t0;
} RecRipple;

static struct {
    bool on;
    RECT rc;    /* the region on the screen */
    int w, h;   /* its size */
    int sw, sh; /* the size of the picture: the region, scaled down when it is big */
    int vw, vh; /* the screen, to know when it changes under the recording */
    float s;    /* the scale of the screen */
    HWND frame; /* the ring around the region: where the recording is */
    HWND panel;
    bool moving; /* the panel is being dragged */
    POINT grab;  /* where on the panel the drag took hold */
    Img shot;   /* the region, as it is read */
    Img small;  /* the region, scaled down */
    Img previous; /* the last captured picture, to skip unchanged frames */
    bool have_frame;
    double frame_start;
    bool paused;
    double paused_at, paused_total;
    bool cursor_on, clicks_on;
    RecCursor cur;
    RecRipple rip[REC_MAX_RIPPLE];
    bool btn_l, btn_r;
    Img bar;    /* the picture of the panel */
    Gif gif;
    HANDLE file;
    WCHAR path[MAX_PATH + 80];
    DWORD size; /* the bytes written */
    double start; /* when the recording began */
    int frames;
    int fps;
    int hover, down; /* the button of the panel under the mouse, pressed; -1 none */
    bool full;       /* the file is as big as it may be */
    bool first;      /* the first frame is read after the capture is off the screen */
    bool ours;       /* the file is ours: it is ours to delete */
    bool failed;     /* the writing failed: the file is kept, but it is not whole */
    bool quiet;      /* the program is closing: there is no time for a notice */
} R;

static void rec_end(bool save);
static LRESULT CALLBACK rec_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

static int px(float v) { return (int)lroundf(v * R.s); }

/* ---- the window ---- */

static HWND make(DWORD ex, int x, int y, int w, int h)
{
    HWND wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | ex, REC_CLASS, L"sniplite", WS_POPUP, x, y, w, h,
                               NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (wnd) {
        SetWindowDisplayAffinity(wnd, 0x11); /* WDA_EXCLUDEFROMCAPTURE: never part of what is read */
        if (ex & WS_EX_LAYERED)
            SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA);
    }
    return wnd;
}

/* The keyboard belongs to the program in front, so Esc and Ctrl+Enter come as
 * hotkeys. Ctrl keeps Enter free: a recording may well go with typing, and a
 * bare Enter in a dialog of the program behind must not end the file. */
static void hotkeys(bool on)
{
    if (on) {
        RegisterHotKey(R.panel, HK_CANCEL, 0, VK_ESCAPE);
        RegisterHotKey(R.panel, HK_STOP, MOD_CONTROL, VK_RETURN);
        RegisterHotKey(R.panel, HK_PAUSE, MOD_CONTROL | MOD_SHIFT, 'P');
    } else {
        UnregisterHotKey(R.panel, HK_CANCEL);
        UnregisterHotKey(R.panel, HK_STOP);
        UnregisterHotKey(R.panel, HK_PAUSE);
    }
}

/* the two buttons of the panel: pause/resume, then stop */
static void panel_buttons(RECT *pause, RECT *stop)
{
    int b = px(30), y = (R.bar.h - b) / 2;
    int x = R.bar.w - px(4) - b;
    *stop = (RECT){x, y, x + b, y + b};
    x -= b + px(2);
    *pause = (RECT){x, y, x + b, y + b};
}

/* the size of the file, in the unit that fits it */
static void size_text(WCHAR *out, int cap, DWORD n)
{
    if (n < 1024 * 1024)
        wsprintfW(out, L"%d KB", (int)(n / 1024));
    else
        wsprintfW(out, L"%d.%d MB", (int)(n / (1024 * 1024)), (int)(n % (1024 * 1024) / (1024 * 1024 / 10)));
}

/* the panel, into its picture: what it says and the button that stops it */
static void panel_draw(void)
{
    RECT rc = {0, 0, R.bar.w, R.bar.h};
    Surf s = surf_img(&R.bar, 0, 0);
    d_fill(&s, rc, ui_pal[P_BG]);
    d_frame(&s, rc, 1, ui_pal[P_EDGE]);
    RECT pause, stop;
    panel_buttons(&pause, &stop);
    RECT boxes[2] = {pause, stop};
    for (int i = 0; i < 2; i++) {
        if (R.hover == i || R.down == i)
            d_fill(&s, rect_inflate(boxes[i], -px(2)), ui_pal[R.down == i ? P_DOWN : P_HOVER]);
        d_icon(&s, i == 0 ? (R.paused ? IC_PLAY : IC_PAUSE) : IC_OK,
               (float)(boxes[i].left + px(5)), (float)(boxes[i].top + px(5)), (float)px(20),
               ui_pal[i == 0 ? P_ICON : P_ACCENT]);
    }

    WCHAR size[32], t[160];
    size_text(size, COUNTOF(size), R.size);
    int secs = (int)(((R.paused ? R.paused_at : now_ms()) - R.start - R.paused_total) / 1000.0);
    if (R.full)
        lstrcpynW(t, T(REC_FULL), COUNTOF(t));
    else
        wsprintfW(t, L"%s %d:%02d    %s %d    %s %s", T(REC_TIME), secs / 60, secs % 60, T(REC_FRAMES), R.frames, T(REC_SIZE),
                  size);
    HFONT f = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH, T(FONT));
    HGDIOBJ old = SelectObject(R.bar.dc, f);
    SetBkMode(R.bar.dc, TRANSPARENT);
    uint32_t note = R.full ? ui_pal[P_WARN] : ui_pal[P_NOTE];
    SetTextColor(R.bar.dc, RGB(note >> 16, note >> 8 & 255, note & 255));
    RECT tr = {px(10), 0, pause.left - px(6), rc.bottom};
    DrawTextW(R.bar.dc, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(R.bar.dc, old);
    DeleteObject(f);
}

static void panel_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    panel_draw();
    BitBlt(dc, 0, 0, R.bar.w, R.bar.h, R.bar.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}

/* the button of the panel under the mouse */
static int panel_hit(LPARAM lp)
{
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    RECT pause, stop;
    panel_buttons(&pause, &stop);
    if (PtInRect(&stop, p)) return 0;
    if (PtInRect(&pause, p)) return 1;
    return -1;
}

/* ---- the picture ---- */

/* the region, read from the screen */
static void grab(void)
{
    HDC scr = GetDC(NULL);
    BitBlt(R.shot.dc, 0, 0, R.w, R.h, scr, R.rc.left, R.rc.top, SRCCOPY | CAPTUREBLT);
    ReleaseDC(NULL, scr);
}

static void cursor_load(HCURSOR cursor)
{
    RecCursor *c = &R.cur;
    img_destroy(&c->image);
    c->handle = cursor;
    ICONINFO icon = {0};
    if (!GetIconInfo(cursor, &icon))
        return;
    BITMAP bm = {0};
    bool ok = GetObjectW(icon.hbmColor ? icon.hbmColor : icon.hbmMask, sizeof bm, &bm) != 0;
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
    int w = bm.bmWidth, h = icon.hbmColor ? bm.bmHeight : bm.bmHeight / 2;
    if (!ok || w < 1 || h < 1 || w > 256 || h > 256)
        return;
    UINT dpi = (UINT)(96.f * R.s + 0.5f);
    int tw = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    if (tw < 8 || tw > 256)
        tw = w;
    int th = MAXI(1, h * tw / w);
    if (img_create(&c->image, tw, th)) {
        c->hot_x = (int)((int64_t)icon.xHotspot * tw / w);
        c->hot_y = (int)((int64_t)icon.yHotspot * th / h);
    }
}

static void effects_update(double now)
{
    bool dl = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool dr = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (R.clicks_on && ((dl && !R.btn_l) || (dr && !R.btn_r))) {
        POINT pt;
        if (GetCursorPos(&pt)) {
            for (int pass = 0; pass < 2; pass++) {
                if ((pass == 0 && !(dl && !R.btn_l)) || (pass == 1 && !(dr && !R.btn_r)))
                    continue;
                int slot = 0;
                double oldest = 1e30;
                for (int i = 0; i < REC_MAX_RIPPLE; i++) {
                    if (!R.rip[i].active) {
                        slot = i;
                        break;
                    }
                    if (R.rip[i].t0 < oldest) {
                        oldest = R.rip[i].t0;
                        slot = i;
                    }
                }
                R.rip[slot] = (RecRipple){true, pass == 1, pt.x - R.rc.left, pt.y - R.rc.top, now};
            }
        }
    }
    R.btn_l = dl;
    R.btn_r = dr;
    for (int i = 0; i < REC_MAX_RIPPLE; i++)
        R.rip[i].active = R.rip[i].active && R.clicks_on && now >= R.rip[i].t0 && now - R.rip[i].t0 < 360.0;
}

static void effects_draw(double now)
{
    if (R.cursor_on) {
        CURSORINFO ci = {sizeof ci};
        if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
            if (ci.hCursor != R.cur.handle)
                cursor_load(ci.hCursor);
            RecCursor *c = &R.cur;
            int cx = ci.ptScreenPos.x - R.rc.left - c->hot_x;
            int cy = ci.ptScreenPos.y - R.rc.top - c->hot_y;
            int left = MAXI(cx, 0), right = MINI(cx + c->image.w, R.w);
            int top = MAXI(cy, 0), bottom = MINI(cy + c->image.h, R.h);
            if (c->image.px && left < right && top < bottom) {
                size_t bytes = (size_t)(right - left) * sizeof *R.shot.px;
                for (int y = top; y < bottom; y++)
                    memcpy(c->image.px + (size_t)(y - cy) * c->image.w + left - cx,
                           R.shot.px + (size_t)y * R.w + left, bytes);
                if (DrawIconEx(c->image.dc, 0, 0, ci.hCursor, c->image.w, c->image.h, 0, NULL, DI_NORMAL)) {
                    GdiFlush();
                    for (int y = top; y < bottom; y++)
                        memcpy(R.shot.px + (size_t)y * R.w + left,
                               c->image.px + (size_t)(y - cy) * c->image.w + left - cx, bytes);
                }
            }
        }
    }
    Surf s = surf_img(&R.shot, 0, 0);
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        RecRipple *rp = &R.rip[i];
        if (!rp->active)
            continue;
        float t = (float)((now - rp->t0) / 360.0);
        float ease = 1.f - (1.f - t) * (1.f - t);
        float rad = (6.f + 22.f * ease) * R.s;
        int alpha = CLAMPI((int)((1.f - t) * 225.f), 0, 255);
        uint32_t col = rp->right ? 0xFF8C24u : 0x1A8CFFu;
        d_disc(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, col, alpha / 4);
        d_ellipse(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, rad, 2.2f * R.s, col, alpha);
    }
}

/* The region, scaled down to the size of the picture: every pixel of the
 * picture is the average of the pixels it stands for. The nearest of them
 * would drop some rows and keep others when the ratio is not a whole number,
 * and a line of text that lands on a dropped row vanishes for that frame and
 * comes back for the next: the recording shimmers.
 *
 * The check of this function is in tools/gifref/check.py: it takes the code
 * from here, so that the check is of the code that runs. */
static void scale_pixels(const uint32_t *src, int w, int h, uint32_t *dst, int sw, int sh)
{
    for (int y = 0; y < sh; y++) {
        int y0 = y * h / sh, y1 = (y + 1) * h / sh;
        for (int x = 0; x < sw; x++) {
            int x0 = x * w / sw, x1 = (x + 1) * w / sw;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint32_t *row = src + (size_t)yy * w;
                for (int xx = x0; xx < x1; xx++) {
                    uint32_t v = row[xx];
                    r += v >> 16 & 255, g += v >> 8 & 255, b += v & 255, n++;
                }
            }
            if (n)
                dst[(size_t)y * sw + x] = (r / n << 16) | (g / n << 8) | b / n;
        }
    }
}

/* ---- the recording ---- */

static bool flush_frame(int delay_cs)
{
    delay_cs = CLAMPI(delay_cs, 1, 65535);
    if (!gif_patch_delay(&R.gif, delay_cs)) {
        R.failed = true;
        return false;
    }
    DWORD written = 0;
    if (!WriteFile(R.file, R.gif.buf, (DWORD)R.gif.n, &written, NULL) || written != (DWORD)R.gif.n) {
        R.failed = true;
        return false;
    }
    R.size += written;
    return true;
}

static void toggle_pause(void)
{
    double now = now_ms();
    if (!R.paused) {
        R.paused = true;
        R.paused_at = now;
    } else {
        R.paused = false;
        R.paused_total += now - R.paused_at;
        R.frame_start += now - R.paused_at;
    }
    InvalidateRect(R.panel, NULL, FALSE);
}

static void tick(void)
{
    if (R.paused)
        return;
    if (ov_active()) { /* a capture began: this one is over */
        rec_end(false);
        return;
    }
    if (GetSystemMetrics(SM_CXVIRTUALSCREEN) != R.vw || GetSystemMetrics(SM_CYVIRTUALSCREEN) != R.vh) {
        rec_end(false); /* the screen changed under the recording */
        return;
    }
    double now = now_ms();
    grab();
    effects_update(now);
    effects_draw(now);
    if (R.sw != R.w || R.sh != R.h)
        scale_pixels(R.shot.px, R.w, R.h, R.small.px, R.sw, R.sh);
    const uint32_t *pixels = R.sw == R.w ? R.shot.px : R.small.px;
    size_t bytes = (size_t)R.sw * R.sh * sizeof *pixels;
    if (R.have_frame && memcmp(pixels, R.previous.px, bytes) == 0) {
        InvalidateRect(R.panel, NULL, FALSE);
        return;
    }
    if (R.have_frame) {
        int delay = (int)((now - R.frame_start) / 10.0 + 0.5);
        while (delay > 60000) {
            if (!flush_frame(60000) || !gif_frame(&R.gif, R.previous.px, R.sw, 60000)) {
                rec_end(true);
                return;
            }
            delay -= 60000;
        }
        if (!flush_frame(delay)) {
            rec_end(true);
            return;
        }
    }
    memcpy(R.previous.px, pixels, bytes);
    if (!gif_frame(&R.gif, pixels, R.sw, 1)) {
        rec_end(false);
        return;
    }
    R.have_frame = true;
    R.frame_start = now;
    R.frames++;
    if (R.first) { /* the capture is off the screen now: the frames come every tick */
        R.first = false;
        SetTimer(R.panel, TIMER_GRAB, 1000 / R.fps, NULL);
    }
    if (R.size > MAX_FILE) { /* the file is as big as it may be: no more frames */
        R.full = true;
        KillTimer(R.panel, TIMER_GRAB);
    }
    InvalidateRect(R.panel, NULL, FALSE);
}

/* The recording is over. The file is kept, or it is thrown away: what is left
 * of it is deleted, so that nothing is left behind. */
static void rec_end(bool save)
{
    if (!R.on)
        return;
    R.on = false;
    if (R.panel) {
        KillTimer(R.panel, TIMER_GRAB);
        hotkeys(false);
    }
    if (save && R.file) {
        if (R.have_frame) {
            double end = R.paused ? R.paused_at : now_ms();
            flush_frame((int)((end - R.frame_start) / 10.0 + 0.5));
        }
        gif_end(&R.gif);
        DWORD written = 0;
        WriteFile(R.file, R.gif.buf, (DWORD)R.gif.n, &written, NULL);
    }
    if (R.file)
        CloseHandle(R.file);
    if (!save && R.ours)
        DeleteFileW(R.path);
    if (R.frame)
        DestroyWindow(R.frame);
    if (R.panel)
        DestroyWindow(R.panel);
    WCHAR path[MAX_PATH + 80];
    lstrcpynW(path, R.path, COUNTOF(path));
    POINT at = {R.rc.left, R.rc.top};
    bool failed = R.failed, quiet = R.quiet;
    img_destroy(&R.shot);
    img_destroy(&R.small);
    img_destroy(&R.previous);
    img_destroy(&R.cur.image);
    img_destroy(&R.bar);
    gif_free(&R.gif);
    memset(&R, 0, sizeof R);
    if (save && path[0] && !quiet)
        notice_corner(failed ? T(OV_SAVE_FAILED) : T(QUICK_SAVED), path, at, failed ? 4000 : 2000);
}

/* The folder of the settings, or the desktop when there is none */
static void save_dir(const Config *c, WCHAR *out, int cap)
{
    lstrcpynW(out, c->save_dir, cap);
    if (out[0])
        return;
    typedef HRESULT(WINAPI *PFN_SHGetFolderPathW)(HWND, int, HANDLE, DWORD, LPWSTR);
    HMODULE sh = LoadLibraryW(L"shell32.dll");
    PFN_SHGetFolderPathW get = sh ? (PFN_SHGetFolderPathW)(void *)GetProcAddress(sh, "SHGetFolderPathW") : NULL;
    if (get && SUCCEEDED(get(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, out)))
        return;
    out[0] = 0;
}

/* The file: the name the other saves use, in the folder the settings name.
 * The name is made here, so that two recordings in the same second do not
 * write over each other. */
static bool open_file(const Config *c)
{
    WCHAR dir[MAX_PATH];
    save_dir(c, dir, MAX_PATH);
    if (!dir[0])
        return false;
    SYSTEMTIME now;
    GetLocalTime(&now);
    WCHAR name[NAME_CAP];
    name_format(c->name, &now, NULL, name);
    int n = wsprintfW(R.path, L"%s\\%s", dir, name); /* the end of the name */
    lstrcpyW(R.path + n, L".gif");
    CreateDirectoryW(dir, NULL); /* a chosen folder that is gone comes back */
    for (int k = 2; k < 100; k++) { /* CREATE_NEW: two recordings never take the same name */
        R.file = CreateFileW(R.path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (R.file != INVALID_HANDLE_VALUE) {
            R.ours = true;
            return true;
        }
        if (GetLastError() != ERROR_FILE_EXISTS)
            break;
        wsprintfW(R.path + n, L"_%d.gif", k);
    }
    R.file = NULL;
    R.path[0] = 0; /* the file is not ours: it is not ours to delete */
    POINT at = {0, 0};
    GetCursorPos(&at);
    notice_corner(T(OV_SAVE_FAILED), dir, at, 4000);
    return false;
}

/* The capture is gone and its selection is the region that is recorded. */
void rec_begin(void)
{
    rec_end(false);
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    RECT rc = {sh->vx + sel->left, sh->vy + sel->top, sh->vx + sel->right, sh->vy + sel->bottom};
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 32 || h < 32)
        return;
    POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    R.rc = rc, R.s = dpi_scale_at(mid);
    R.hover = R.down = -1;
    R.w = w, R.h = h;
    /* a region that is bigger than the picture is scaled down to fit it */
    R.sw = w, R.sh = h;
    if (w > MAX_PX || h > MAX_PY) {
        float f = w * (float)MAX_PY > (float)MAX_PX * h ? (float)MAX_PX / w : (float)MAX_PY / h;
        R.sw = MAXI(1, (int)lroundf(w * f));
        R.sh = MAXI(1, (int)lroundf(h * f));
    }
    R.first = true;
    R.vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    R.vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    Config c;
    config_load(&c);
    R.fps = kFps[c.fps];
    R.cursor_on = c.rec_cursor;
    R.clicks_on = c.rec_click_fx;
    R.on = true;
    if (!gif_begin(&R.gif, R.sw, R.sh, kColours[c.colours]) || !img_create(&R.shot, w, h)) {
        rec_end(false);
        return;
    }
    if ((R.sw != w || R.sh != h) && !img_create(&R.small, R.sw, R.sh)) {
        rec_end(false);
        return;
    }
    if (!img_create(&R.previous, R.sw, R.sh)) {
        rec_end(false);
        return;
    }
    if (!open_file(&c)) {
        rec_end(false);
        return;
    }
    R.start = now_ms();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = rec_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = REC_CLASS;
    RegisterClassW(&wc);

    /* the panel: beside the region, else in the corner of the monitor */
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT *mon = &mi.rcMonitor;
    int pw = px(340), ph = px(34), gap = px(6);

    /* the frame: a ring just outside the region, so that what is being
     * recorded is seen (the shape of scroll.c's) */
    int t = MAXI(px(2), 2);
    if (c.rec_border)
        R.frame = make(WS_EX_LAYERED | WS_EX_TRANSPARENT, rc.left - t, rc.top - t, w + 2 * t, h + 2 * t);
    if (R.frame) {
        HRGN ring = CreateRectRgn(0, 0, w + 2 * t, h + 2 * t), hole = CreateRectRgn(t, t, t + w, t + h);
        CombineRgn(ring, ring, hole, RGN_DIFF);
        DeleteObject(hole);
        SetWindowRgn(R.frame, ring, FALSE);
        ShowWindow(R.frame, SW_SHOWNOACTIVATE);
    }

    int bx = CLAMPI(rc.left, mon->left, MAXI(mon->left, mon->right - pw));
    int by = rc.bottom + gap;
    if (by + ph > mon->bottom)
        by = rc.top - gap - ph >= mon->top ? rc.top - gap - ph : mon->bottom - ph;
    R.panel = make(0, bx, by, pw, ph);
    if (!R.panel || !img_create(&R.bar, pw, ph)) {
        rec_end(false);
        return;
    }
    int round = 2; /* DWMWCP_ROUND, Windows 11; ignored before */
    DwmSetWindowAttribute(R.panel, 33, &round, sizeof round);
    hotkeys(true);
    SetTimer(R.panel, TIMER_GRAB, 150, NULL); /* the first frame: once the capture is off the screen */
    ShowWindow(R.panel, SW_SHOWNOACTIVATE);
}

/* The program is closing: the recording ends, and the file is kept and
 * finished, so that a viewer can play it. */
void rec_cancel(void)
{
    R.quiet = true;
    rec_end(true);
}

static LRESULT CALLBACK rec_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE; /* the keyboard stays with the program in front */
    if (h == R.frame && m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH accent = CreateSolidBrush(RGB(ACCENT >> 16, ACCENT >> 8 & 255, ACCENT & 255));
        FillRect(dc, &ps.rcPaint, accent);
        DeleteObject(accent);
        EndPaint(h, &ps);
        return 0;
    }
    if (!R.on || h != R.panel)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT:
        panel_paint(h);
        return 0;
    case WM_TIMER:
        tick();
        return 0;
    case WM_HOTKEY:
        if (wp == HK_STOP)
            rec_end(true);
        else if (wp == HK_CANCEL)
            rec_end(false);
        else if (wp == HK_PAUSE)
            toggle_pause();
        return 0;
    case WM_MOUSEMOVE: {
        if (R.moving) { /* the panel is dragged by its body */
            POINT p;
            GetCursorPos(&p);
            SetWindowPos(h, NULL, p.x - R.grab.x, p.y - R.grab.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        int at = panel_hit(lp);
        if (at != R.hover) {
            R.hover = at;
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
        TrackMouseEvent(&tme);
        return 0;
    }
    case WM_MOUSELEAVE:
        R.hover = R.down = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        R.down = panel_hit(lp);
        if (R.down < 0) { /* not the button: the panel is moved from here */
            RECT wr;
            GetWindowRect(h, &wr);
            POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
            R.grab.x = p.x, R.grab.y = p.y;
            ClientToScreen(h, &R.grab);
            R.grab.x -= wr.left, R.grab.y -= wr.top;
            R.moving = true;
            SetCapture(h);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CAPTURECHANGED:
        R.moving = false;
        return 0;
    case WM_LBUTTONUP: {
        if (R.moving) {
            R.moving = false;
            ReleaseCapture();
            return 0;
        }
        int at = panel_hit(lp), was = R.down;
        R.down = -1;
        InvalidateRect(h, NULL, FALSE);
        if (at >= 0 && at == was) {
            if (at == 0) rec_end(true);
            else toggle_pause();
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}
