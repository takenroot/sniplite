#include "ripple.h"
/* Preferences owns one palette, one active ink animation and no idle timer. */
enum {
    PREF_NAV = 3100,
    PREF_TITLE = 3120,
    PREF_FOLLOW = 3122,
    PREF_CUSTOM,
    PREF_REC_APPLY,
    PREF_SCREEN_APPLY,
    PREF_PICK_FMT,
    PREF_APPS_EDIT,
    PREF_APPS_APPLY,
    PREF_LIVE,
    PREF_RECORD_KEYS,
    PREF_PICK_KEYS,
    PREF_REC_FORMAT = 3133,
    PREF_CONFIG_DIR,
    PREF_FPS,
    PREF_QUALITY_LABEL,
    PREF_QUALITY,
    PREF_RATE_LABEL,
    PREF_RATE,
    PREF_RATE_APPLY,
    PREF_REC_BORDER,
    PREF_REC_CURSOR,
    PREF_REC_CLICKS,
    PREF_REC_TRAIL,
    PREF_GIF_FPS,
    PREF_GIF_COLOURS,
    PREF_ROTATE,
    PREF_REMEMBER_TOOLS,
    PREF_BIND = 3200,
    PREF_HELP = 6000
};
static struct {
    COLORREF paper, rail, ink, muted, field, selected;
    HBRUSH paper_brush, rail_brush, field_brush;
    BYTE *glyphs;
    int glyph_size, mark_size;
    BYTE *marks;
    HDC button_dc;
    HBITMAP button_bitmap;
    DWORD *button_bits;
    int button_w, button_h;
    bool painting;
    HFONT title, heading, body;
    HWND wave, hover;
    Ripple ripple;
    double last_ink;
    bool motion, high;
} style;

static int dip(HWND h, int value)
{
    return MulDiv(value, GetDpiForWindow(h), 96);
}
static int button_text_inset(HWND h, bool check)
{
    return 2 * dip(h, 1) + dip(h, 10) + dip(h, check ? 2 : 8) + (check ? dip(h, 16) + dip(h, 8) : 0);
}
static COLORREF tone(COLORREF a, COLORREF b, int alpha)
{
    return RGB((GetRValue(a) * (255 - alpha) + GetRValue(b) * alpha) / 255,
               (GetGValue(a) * (255 - alpha) + GetGValue(b) * alpha) / 255,
               (GetBValue(a) * (255 - alpha) + GetBValue(b) * alpha) / 255);
}
static void pref_palette(void)
{
    HIGHCONTRASTW hc = {sizeof hc};
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0);
    style.high = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    if (S.scroll_face)
        ShowWindow(S.scroll_face, style.high ? SW_HIDE : SW_SHOWNA);
    style.motion = ripple_motion();
    bool dark = S.cfg.theme == THEME_DARK;
    if (S.cfg.theme == THEME_AUTO) {
        typedef LSTATUS(WINAPI * GetValue)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
        GetValue get = (GetValue)(void *)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "RegGetValueW");
        DWORD light = 1, n = sizeof light;
        if (get && !get(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &n))
            dark = !light;
    }
    style.paper = style.high ? GetSysColor(COLOR_WINDOW) : dark ? RGB(34, 35, 35) : RGB(255, 255, 255);
    style.rail = style.high ? GetSysColor(COLOR_BTNFACE) : dark ? RGB(27, 28, 28) : RGB(244, 245, 244);
    style.ink = style.high ? GetSysColor(COLOR_WINDOWTEXT) : dark ? RGB(238, 239, 238) : RGB(32, 34, 33);
    style.muted = style.high ? GetSysColor(COLOR_GRAYTEXT) : tone(style.paper, style.ink, 171);
    style.field = tone(style.paper, style.ink, 16);
    style.selected = style.high ? GetSysColor(COLOR_HIGHLIGHT) : tone(style.rail, style.ink, 25);
    if (style.paper_brush)
        DeleteObject(style.paper_brush);
    if (style.rail_brush)
        DeleteObject(style.rail_brush);
    if (style.field_brush)
        DeleteObject(style.field_brush);
    style.field_brush = CreateSolidBrush(style.high ? GetSysColor(COLOR_WINDOW) : style.field);
    style.paper_brush = CreateSolidBrush(style.paper);
    style.rail_brush = CreateSolidBrush(style.rail);
    BOOL use_dark = dark && !style.high;
    DwmSetWindowAttribute(S.dlg, 20, &use_dark, sizeof use_dark);
}
static void pref_fonts(HWND h)
{
    HFONT base = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
    LOGFONTW lf = {0};
    if (base)
        GetObjectW(base, sizeof lf, &lf);
    lstrcpynW(lf.lfFaceName, T(FONT), LF_FACESIZE);
    lf.lfHeight = -dip(h, 14);
    lf.lfWeight = FW_NORMAL;
    if (style.body)
        DeleteObject(style.body);
    style.body = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD;
    if (style.heading)
        DeleteObject(style.heading);
    style.heading = CreateFontIndirectW(&lf);
    lf.lfHeight = -dip(h, 23);
    if (style.title)
        DeleteObject(style.title);
    style.title = CreateFontIndirectW(&lf);
}
static void shape(HDC dc, RECT r, int radius, COLORREF color)
{
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN)), brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, radius, radius);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}
static void start_wave(HWND h, int x, int y)
{
    if (!style.motion || !IsWindowEnabled(h))
        return;
    HWND old = style.wave;
    style.wave = h;
    style.ripple.point = (POINT){x, y};
    style.last_ink = style.ripple.began = now_ms();
    if (old && old != h)
        InvalidateRect(old, NULL, FALSE);
    if (!SetTimer(S.dlg, PREF_WAVE_TIMER, USER_TIMER_MINIMUM, NULL))
        style.wave = NULL;
    InvalidateRect(h, NULL, FALSE);
}
static void ink_wave(HWND h, HDC dc, RECT box, COLORREF bg)
{
    if (h != style.wave)
        return;
    style.last_ink = now_ms();
    double progress = (style.last_ink - style.ripple.began) / RIPPLE_MS;
    if (progress < 0.0 || progress >= 1.0)
        return;
    double left = 1.0 - progress;
    int alpha = (int)(36.0 * left + .5);
    int dx = MAXI(style.ripple.point.x - box.left, box.right - style.ripple.point.x);
    int dy = MAXI(style.ripple.point.y - box.top, box.bottom - style.ripple.point.y);
    int radius = 1 + (int)(sqrt((double)dx * dx + (double)dy * dy) * (1.0 - left * left));
    ripple_ellipse(dc, box, dip(h, 2), dip(h, 10), style.ripple.point, radius, tone(bg, style.ink, alpha));
}
/* Draw the navigation and help symbols on the same 24-unit grid. Cache coverage rather
 * than color so light, dark, hover and high contrast share the same shapes. */
enum { GLYPH_HELP = PG_COUNT, GLYPH_COUNT };
static void glyph_line(HDC dc, int x, int y, int x2, int y2)
{
    MoveToEx(dc, 10 * x, 10 * y, NULL);
    LineTo(dc, 10 * x2, 10 * y2);
}
static void glyph_path(HDC dc, const POINT *path, int count)
{
    POINT out[16];
    for (int i = 0; i < count; i++)
        out[i] = (POINT){path[i].x * 10, path[i].y * 10};
    Polyline(dc, out, count);
}
#define GLYPH_PATH(...)                                                                                                \
    do {                                                                                                               \
        const POINT points[] = {__VA_ARGS__};                                                                          \
        glyph_path(dc, points, COUNTOF(points));                                                                       \
    } while (0)
static void glyph_draw(HDC dc, int page)
{
    switch (page) {
    case PG_GENERAL: /* Three knobs, with gaps beneath their grips. */
        glyph_line(dc, 3, 5, 8, 5);
        glyph_line(dc, 12, 5, 21, 5);
        Ellipse(dc, 80, 30, 120, 70);
        glyph_line(dc, 3, 12, 14, 12);
        glyph_line(dc, 18, 12, 21, 12);
        Ellipse(dc, 140, 100, 180, 140);
        glyph_line(dc, 3, 19, 6, 19);
        glyph_line(dc, 10, 19, 21, 19);
        Ellipse(dc, 60, 170, 100, 210);
        break;
    case PG_CAPTURE:
        GLYPH_PATH({3, 9}, {3, 4}, {8, 4});
        GLYPH_PATH({16, 4}, {21, 4}, {21, 9});
        GLYPH_PATH({21, 15}, {21, 20}, {16, 20});
        GLYPH_PATH({8, 20}, {3, 20}, {3, 15});
        break;
    case PG_PIN:
        GLYPH_PATH({7, 4}, {17, 4}, {16, 6}, {16, 10}, {19, 13}, {19, 15},
                   {5, 15}, {5, 13}, {8, 10}, {8, 6}, {7, 4});
        glyph_line(dc, 12, 15, 12, 21);
        break;
    case PG_RECORD:
        RoundRect(dc, 25, 60, 150, 182, 30, 30);
        GLYPH_PATH({15, 10}, {21, 7}, {21, 17}, {15, 14});
        break;
    case PG_PICKER:
        GLYPH_PATH({4, 16}, {13, 7}, {17, 11}, {8, 20}, {3, 21}, {4, 16});
        GLYPH_PATH({12, 5}, {19, 12});
        GLYPH_PATH({14, 7}, {17, 4}, {19, 3}, {21, 5}, {20, 7}, {17, 10});
        break;
    case PG_OCR:
        GLYPH_PATH({3, 8}, {3, 4}, {7, 4});
        GLYPH_PATH({17, 4}, {21, 4}, {21, 8});
        GLYPH_PATH({3, 16}, {3, 20}, {7, 20});
        GLYPH_PATH({17, 20}, {21, 20}, {21, 16});
        glyph_line(dc, 8, 9, 16, 9);
        glyph_line(dc, 12, 9, 12, 16);
        break;
    case PG_HOTKEYS:
        RoundRect(dc, 20, 55, 220, 187, 32, 32);
        for (int x = 6; x <= 18; x += 4)
            glyph_line(dc, x, 10, x + 1, 10);
        glyph_line(dc, 6, 14, 7, 14);
        glyph_line(dc, 10, 14, 17, 14);
        break;
    case PG_UPDATE:
        MoveToEx(dc, 199, 100, NULL);
        {
            const POINT curve[] = {{186, 54}, {146, 31}, {103, 42},  {62, 51},   {36, 87},   {39, 130},
                                   {44, 179}, {79, 207}, {123, 207}, {149, 207}, {170, 196}, {185, 179}};
            PolyBezierTo(dc, curve, COUNTOF(curve));
        }
        GLYPH_PATH({15, 10}, {20, 10}, {20, 5});
        break;
    case PG_ABOUT:
        Ellipse(dc, 31, 31, 210, 210);
        glyph_line(dc, 12, 11, 12, 17);
        glyph_line(dc, 12, 7, 12, 8);
        break;
    case GLYPH_HELP: {
        Ellipse(dc, 26, 26, 215, 215);
        MoveToEx(dc, 86, 100, NULL);
        const POINT hook[] = {{88, 78}, {103, 70}, {122, 70}, {144, 70}, {155, 82}, {155, 98},
                              {155, 119}, {121, 124}, {121, 146}};
        PolyBezierTo(dc, hook, COUNTOF(hook));
        MoveToEx(dc, 121, 170, NULL);
        LineTo(dc, 121, 173);
        break;
    }
    }
}
#undef GLYPH_PATH

static bool glyph_cache(HDC target, int size)
{
    if (style.glyphs && style.glyph_size == size)
        return true;
    const int hi = size * 4;
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), hi, -hi, 1, 32, BI_RGB}};
    DWORD *bits = NULL;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    LOGBRUSH lb = {BS_SOLID, RGB(255, 255, 255), 0};
    HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, 17, &lb, 0, NULL);
    BYTE *m = mem_alloc((size_t)size * size * (GLYPH_COUNT + sizeof(DWORD)) + 3);
    bool ok = dc && bmp && bits && pen && m;
    if (ok) {
        HGDIOBJ ob = SelectObject(dc, bmp), op = SelectObject(dc, pen),
                br = SelectObject(dc, GetStockObject(NULL_BRUSH));
        SetMapMode(dc, MM_ANISOTROPIC);
        SetWindowExtEx(dc, 240, 240, NULL);
        SetViewportExtEx(dc, hi, hi, NULL);
        for (int k = 0; k < GLYPH_COUNT; k++) {
            memset(bits, 0, (size_t)hi * hi * sizeof *bits);
            glyph_draw(dc, k);
            GdiFlush();
            for (int y = 0; y < size; y++)
                for (int x = 0; x < size; x++) {
                    unsigned sum = 0;
                    for (int j = 0; j < 4; j++)
                        for (int i = 0; i < 4; i++)
                            sum += bits[(y * 4 + j) * hi + x * 4 + i] & 255;
                    m[(k * size + y) * size + x] = (BYTE)((sum + 8) / 16);
                }
        }
        SelectObject(dc, br);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        mem_free(style.glyphs);
        style.glyphs = m;
        style.glyph_size = size;
    } else
        mem_free(m);
    if (pen)
        DeleteObject(pen);
    if (bmp)
        DeleteObject(bmp);
    if (dc)
        DeleteDC(dc);
    return ok;
}
static void pref_icon(HDC dc, int glyph, RECT box, COLORREF fg, COLORREF bg)
{
    int width = box.right - box.left, size = MINI(width, 48);
    if (size < 1 || !glyph_cache(dc, size))
        return;
    DWORD *pixels = (DWORD *)(((uintptr_t)(style.glyphs + GLYPH_COUNT * size * size) + 3) & ~(uintptr_t)3);
    const BYTE *mask = style.glyphs + glyph * size * size;
    int top = (box.top + box.bottom - width) / 2;
    if (dc == style.button_dc && box.left >= 0 && top >= 0 &&
        box.left + width <= style.button_w && top + width <= style.button_h) {
        /* Blend coverage onto this frame, including the ripple underneath the icon. */
        GdiFlush();
        DWORD ink = RGB(GetBValue(fg), GetGValue(fg), GetRValue(fg));
        for (int y = 0; y < width; ++y) {
            DWORD *dst = style.button_bits + (size_t)(top + y) * style.button_w + box.left;
            for (int x = 0; x < width; ++x) {
                BYTE a = mask[(y * size / width) * size + x * size / width];
                if (a)
                    dst[x] = tone(dst[x], ink, a);
            }
        }
        return;
    }
    for (int i = 0; i < size * size; i++) {
        COLORREF c = tone(bg, fg, mask[i]);
        pixels[i] = (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
    }
    BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB}};
    StretchDIBits(dc, box.left, (box.top + box.bottom - width) / 2, width, width, 0, 0, size, size, pixels, &bi,
                  DIB_RGB_COLORS, SRCCOPY);
}
/* Two coverage channels per state. Supersampling runs once per DPI and the same
 * masks are composited over each button's actual, already painted background. */
static bool inside_check_segment(float x, float y, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float t = CLAMPI(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
    dx = x - (ax + t * dx);
    dy = y - (ay + t * dy);
    return dx * dx + dy * dy <= .85f * .85f;
}

static bool mark_cache(int size)
{
    if (style.marks && size == style.mark_size)
        return true;
    BYTE *m = mem_alloc((size_t)size * size * 8);
    if (!m)
        return false;
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            int counts[8] = {0};
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {
                    float sx = (4 * x + i + .5f) * 4 / size, sy = (4 * y + j + .5f) * 4 / size;
                    float dx = fabsf(sx - 8.f), dy = fabsf(sy - 8.f), r2 = dx * dx + dy * dy;
                    dx = MAXI(dx - 4.4f, 0.f);
                    dy = MAXI(dy - 4.4f, 0.f);
                    float corner = dx * dx + dy * dy;
                    bool square = corner <= 3.1f * 3.1f;
                    counts[0] += square && corner > 1.85f * 1.85f;
                    counts[2] += square;
                    counts[3] += inside_check_segment(sx, sy, 4.1f, 8.1f, 6.9f, 10.8f) ||
                                 inside_check_segment(sx, sy, 6.9f, 10.8f, 12.1f, 5.2f);
                    bool ring = r2 <= 7.5f * 7.5f && r2 > 6.2f * 6.2f;
                    counts[4] += ring;
                    counts[6] += ring || r2 <= 3.65f * 3.65f;
                }
            for (int k = 0; k < 8; ++k)
                m[(k * size + y) * size + x] = (BYTE)((counts[k] * 255 + 8) / 16);
        }
    mem_free(style.marks);
    style.marks = m;
    style.mark_size = size;
    return true;
}

static void selection_mark(HDC dc, RECT box, bool radio, bool checked, COLORREF fg, COLORREF bg)
{
    int width = box.right - box.left, size = MINI(width, 96);
    if (size < 1 || !mark_cache(size))
        return;
    const BYTE *edge = style.marks + ((radio ? 4 : 0) + (checked ? 2 : 0)) * size * size;
    const BYTE *tick = edge + size * size;
    bool buffered = dc == style.button_dc && box.left >= 0 && box.top >= 0 &&
                    box.right <= style.button_w && box.bottom <= style.button_h;
    if (buffered)
        GdiFlush();
    COLORREF stroke = checked ? fg : style.muted;
    for (int y = 0; y < width; ++y)
        for (int x = 0; x < width; ++x) {
            int i = (y * size / width) * size + x * size / width;
            if (!edge[i])
                continue;
            DWORD *pixel = buffered ? style.button_bits + (size_t)(box.top + y) * style.button_w + box.left + x : NULL;
            COLORREF under = pixel ? RGB(GetBValue(*pixel), GetGValue(*pixel), GetRValue(*pixel)) : bg;
            COLORREF color = tone(tone(under, stroke, edge[i]), bg, tick[i]);
            if (pixel)
                *pixel = RGB(GetBValue(color), GetGValue(color), GetRValue(color));
            else
                SetPixelV(dc, box.left + x, box.top + y, color);
        }
}

static void draw_pref_button(HWND h, HDC dc)
{
    int id = GetDlgCtrlID(h);
    bool nav = id >= PREF_NAV && id < PREF_NAV + PG_COUNT;
    bool sel = nav && id == PREF_NAV + S.active_page;
    DWORD type = (DWORD)GetWindowLongPtrW(h, GWL_STYLE) & BS_TYPEMASK;
    bool check = type == BS_AUTOCHECKBOX || type == BS_AUTORADIOBUTTON;
    bool checked = check && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool enabled = IsWindowEnabled(h);
    RECT r;
    GetClientRect(h, &r);
    FillRect(dc, &r, nav ? style.rail_brush : style.paper_brush);
    if (id >= PREF_HELP && id < PREF_HELP + S_COUNT) {
        bool focus = GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
        bool hot = style.hover == h || focus;
        COLORREF bg = hot ? style.selected : style.paper;
        COLORREF fg = hot ? (style.high ? GetSysColor(COLOR_HIGHLIGHTTEXT) : style.ink)
                          : (style.high ? style.ink : style.muted);
        RECT face = r;
        InflateRect(&face, -dip(h, 1), -dip(h, 1));
        if (hot)
            shape(dc, face, face.bottom - face.top, bg);
        ink_wave(h, dc, face, bg);
        int side = dip(h, 19), x = (r.right - side) / 2;
        RECT glyph = {x, 0, x + side, r.bottom};
        pref_icon(dc, GLYPH_HELP, glyph, fg, bg);
        if (focus)
            DrawFocusRect(dc, &r);
        return;
    }
    COLORREF fg = enabled ? style.ink : style.muted, bg = nav ? style.rail : check ? style.paper : style.field;
    if (sel) {
        bg = style.selected;
        if (style.high)
            fg = GetSysColor(COLOR_HIGHLIGHTTEXT);
    } else if (h == style.hover && enabled)
        bg = tone(bg, fg, 14);
    RECT face = r;
    InflateRect(&face, -dip(h, 1), -dip(h, 1));
    shape(dc, face, dip(h, 12), bg);
    HFONT font = sel ? style.heading : style.body;
    HGDIOBJ orig = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    WCHAR text[512];
    GetWindowTextW(h, text, COUNTOF(text));
    RECT txt = face;
    int left = dip(h, 10);
    ink_wave(h, dc, face, bg);
    if (nav && r.right >= dip(h, 106)) {
        RECT glyph = {left, face.top, left + dip(h, 19), face.bottom};
        pref_icon(dc, id - PREF_NAV, glyph, fg, bg);
        left += dip(h, 27);
    }
    if (check) {
        int side = dip(h, 16), top = (r.bottom - side) / 2;
        RECT mark = {left, top, left + side, top + side};
        selection_mark(dc, mark, type == BS_AUTORADIOBUTTON, checked, fg, bg);
        left += side + dip(h, 8);
    }
    txt.left += left;
    txt.right -= dip(h, check ? 2 : 8);
    UINT flags = DT_NOPREFIX | DT_WORDBREAK | (nav || check ? DT_LEFT : DT_CENTER);
    RECT tm = txt;
    DrawTextW(dc, text, -1, &tm, flags | DT_CALCRECT);
    txt.top += MAXI(0, (txt.bottom - txt.top - (tm.bottom - tm.top)) / 2);
    DrawTextW(dc, text, -1, &txt, flags);
    if (GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&face, -2, -2);
        DrawFocusRect(dc, &face);
    }
    SelectObject(dc, orig);
}
/* A reusable surface keeps the clear, ink, icon and label in one displayed frame. */
static void paint_control(HWND h, HDC target, void (*draw)(HWND, HDC))
{
    RECT r;
    GetClientRect(h, &r);
    if (!target || r.right <= 0 || r.bottom <= 0)
        return;
    if (!style.button_dc)
        style.button_dc = CreateCompatibleDC(target);
    if (!style.painting && style.button_dc && (r.right > style.button_w || r.bottom > style.button_h)) {
        int w = MAXI(r.right, style.button_w), ht = MAXI(r.bottom, style.button_h);
        BITMAPINFO bi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -ht, 1, 32, BI_RGB}};
        DWORD *bits = NULL;
        HBITMAP bmp = CreateDIBSection(target, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        if (bmp) {
            SelectObject(style.button_dc, bmp);
            if (style.button_bitmap)
                DeleteObject(style.button_bitmap);
            style.button_bitmap = bmp;
            style.button_bits = bits;
            style.button_w = w;
            style.button_h = ht;
        }
    }
    if (style.painting || r.right > style.button_w || r.bottom > style.button_h) {
        draw(h, target);
        return;
    }
    style.painting = true;
    draw(h, style.button_dc);
    BitBlt(target, 0, 0, r.right, r.bottom, style.button_dc, 0, 0, SRCCOPY);
    style.painting = false;
}

static LRESULT CALLBACK pref_button_proc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        paint_control(h, dc, draw_pref_button);
        if (m == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_ERASEBKGND)
        return 1;
    int cid = GetDlgCtrlID(h);
    if (cid >= PREF_HELP && cid < PREF_HELP + S_COUNT) {
        if ((m == WM_MOUSEMOVE && style.hover != h) || m == WM_SETFOCUS || m == BM_CLICK ||
            (m == WM_KEYDOWN && (w == VK_SPACE || w == VK_RETURN)))
            show_tip(h, g_tr[cid - PREF_HELP], false);
        if (tip_anchor == h && (m == WM_KILLFOCUS || m == WM_NCDESTROY ||
            (m == WM_MOUSELEAVE && GetFocus() != h)))
            hide_tip();
        if (m == WM_GETDLGCODE && w == VK_ESCAPE && tip_anchor == h)
            return DLGC_WANTMESSAGE;
        if (m == WM_KEYDOWN && w == VK_ESCAPE && tip_anchor == h) {
            hide_tip();
            return 0;
        }
    }
    if (cid >= PREF_NAV && cid < PREF_NAV + PG_COUNT) {
        if (m == WM_GETDLGCODE && (w == VK_UP || w == VK_DOWN || w == VK_HOME || w == VK_END))
            return DLGC_WANTMESSAGE;
        if (m == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN || w == VK_HOME || w == VK_END)) {
            int page = w == VK_HOME  ? 0
                       : w == VK_END ? PG_COUNT - 1
                                     : (cid - PREF_NAV + PG_COUNT + (w == VK_DOWN ? 1 : -1)) % PG_COUNT;
            HWND next = S.nav[page];
            SetFocus(next);
            SendMessageW(S.dlg, WM_COMMAND, MAKEWPARAM(PREF_NAV + page, BN_CLICKED), (LPARAM)next);
            return 0;
        }
    }
    if (m == BM_CLICK && h != style.wave && GetFocus() == h) {
        RECT r;
        GetClientRect(h, &r);
        start_wave(h, r.right / 2, r.bottom / 2);
    }
    if (m == WM_LBUTTONDOWN)
        start_wave(h, GET_X_LPARAM(l), GET_Y_LPARAM(l));
    if (m == WM_KEYDOWN && (w == VK_SPACE || w == VK_RETURN) && !(l & (1L << 30))) {
        RECT r;
        GetClientRect(h, &r);
        start_wave(h, r.right / 2, r.bottom / 2);
    }
    if (m == WM_MOUSEMOVE && style.hover != h) {
        HWND old = style.hover;
        style.hover = h;
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        if (old)
            InvalidateRect(old, NULL, FALSE);
        InvalidateRect(h, NULL, FALSE);
    }
    if (m == WM_MOUSELEAVE && style.hover == h) {
        style.hover = NULL;
        InvalidateRect(h, NULL, FALSE);
    }
    if (m == WM_NCDESTROY) {
        if (style.wave == h)
            style.wave = NULL;
        if (style.hover == h)
            style.hover = NULL;
    }
    LRESULT result = S.subclass_default(h, m, w, l);
    if (m == BM_SETCHECK || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ENABLE || m == WM_SETTEXT ||
        m == WM_UPDATEUISTATE)
        InvalidateRect(h, NULL, FALSE);
    return result;
}

/* Keep the native combo's selection, keyboard navigation, list and accessible
 * role. Only its face and list rows use the application's palette. */
static void combo_row(HWND h, HDC dc, RECT r, int index, UINT state)
{
    bool selected = !!(state & ODS_SELECTED), enabled = IsWindowEnabled(h);
    COLORREF bg = selected ? style.selected : style.paper;
    COLORREF fg = !enabled ? style.muted : selected && style.high ? GetSysColor(COLOR_HIGHLIGHTTEXT) : style.ink;
    SetDCBrushColor(dc, bg);
    FillRect(dc, &r, GetStockObject(DC_BRUSH));
    int len = (int)SendMessageW(h, CB_GETLBTEXTLEN, index, 0);
    WCHAR txt[256];
    if (len < 0 || len >= COUNTOF(txt))
        return;
    SendMessageW(h, CB_GETLBTEXT, index, (LPARAM)txt);
    HGDIOBJ old = SelectObject(dc, style.body);
    r.left += dip(h, 8);
    r.right -= dip(h, 6);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    DrawTextW(dc, txt, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
}
#define PREF_COMBO_COVER 1
static void sync_combo_face(HWND h, bool force_read)
{
    if (!IsWindow(h))
        return;
    HWND cover = GetDlgItem(h, PREF_COMBO_COVER);
    if (cover && (force_read || !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0))) {
        int cur = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
        SetWindowLongPtrW(cover, GWLP_USERDATA, (LONG_PTR)(cur + 1));
    }
    InvalidateRect(cover ? cover : h, NULL, FALSE);
}
static void combo_face(HWND h, HDC dc)
{
    RECT r;
    GetClientRect(h, &r);
    FillRect(dc, &r, style.paper_brush);
    bool enabled = IsWindowEnabled(h);
    COLORREF bg = style.high ? GetSysColor(COLOR_WINDOW) : style.field;
    COLORREF fg = enabled ? style.ink : style.muted;
    shape(dc, r, dip(h, 9), bg);
    WCHAR txt[256] = {0};
    HWND cover = GetDlgItem(h, PREF_COMBO_COVER);
    int cur = -1;
    if (cover && SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)) {
        LONG_PTR saved = GetWindowLongPtrW(cover, GWLP_USERDATA);
        cur = saved > 0 ? (int)(saved - 1) : (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
    } else {
        cur = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
        if (cover)
            SetWindowLongPtrW(cover, GWLP_USERDATA, (LONG_PTR)(cur + 1));
    }
    if (cur >= 0) {
        int len = (int)SendMessageW(h, CB_GETLBTEXTLEN, (WPARAM)cur, 0);
        if (len >= 0 && len < COUNTOF(txt))
            SendMessageW(h, CB_GETLBTEXT, (WPARAM)cur, (LPARAM)txt);
    }
    HGDIOBJ old = SelectObject(dc, style.body);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    RECT label = r;
    label.left += dip(h, 9);
    label.right -= dip(h, 25);
    DrawTextW(dc, txt, -1, &label, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    int x = r.right - dip(h, 14), y = (r.top + r.bottom) / 2, d = MAXI(3, dip(h, 4));
    HPEN pen = CreatePen(PS_SOLID, MAXI(1, dip(h, 1)), fg);
    HGDIOBJ p = SelectObject(dc, pen);
    MoveToEx(dc, x - d, y - d / 2, NULL);
    LineTo(dc, x, y + d / 2);
    LineTo(dc, x + d + 1, y - d / 2 - 1);
    SelectObject(dc, p);
    DeleteObject(pen);
    SelectObject(dc, old);
    if (GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&r, -dip(h, 3), -dip(h, 3));
        DrawFocusRect(dc, &r);
    }
}
/* The native combo draws its depressed face directly to a DC when its popup
 * releases capture. A transparent-to-input child owns the displayed pixels,
 * including during those synchronous draws. The combo still owns all input. */
static LRESULT CALLBACK combo_cover_proc(HWND cover, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_PAINT || m == WM_PRINTCLIENT || (m == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = m == WM_PAINT ? BeginPaint(cover, &ps) : (HDC)w;
        paint_control(GetParent(cover), dc, combo_face);
        if (m == WM_PAINT)
            EndPaint(cover, &ps);
        return 0;
    }
    return S.subclass_default(cover, m, w, l);
}
static void fit_combo_cover(HWND h, HWND cover)
{
    RECT r;
    if (GetClientRect(h, &r))
        SetWindowPos(cover, HWND_TOP, 0, 0, r.right, r.bottom, SWP_NOACTIVATE);
}
static LRESULT CALLBACK pref_combo_proc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
{
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT || (msg == WM_PRINT && (l & PRF_CLIENT))) {
        PAINTSTRUCT ps;
        HDC dc = msg == WM_PAINT ? BeginPaint(h, &ps) : (HDC)w;
        paint_control(h, dc, combo_face);
        if (msg == WM_PAINT)
            EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND)
        return 1;
    LRESULT result = S.subclass_default(h, msg, w, l);
    HWND cover = IsWindow(h) ? GetDlgItem(h, PREF_COMBO_COVER) : NULL;
    if (msg == WM_SIZE && cover)
        fit_combo_cover(h, cover);
    if (msg == CB_SETCURSEL || msg == CB_RESETCONTENT || msg == CB_DELETESTRING)
        sync_combo_face(h, true);
    else if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE || msg == CB_SHOWDROPDOWN ||
             msg == WM_UPDATEUISTATE || msg == WM_SETFONT ||
             ((msg == WM_COMMAND || msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR ||
               msg == WM_MOUSEWHEEL || msg == WM_MOUSELEAVE || msg == WM_CAPTURECHANGED || msg == WM_LBUTTONUP) &&
              !SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0)))
        sync_combo_face(h, false);
    return result;
}
