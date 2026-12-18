/* The long screenshot: the selection keeps growing while the user scrolls.
 *
 * The capture window is gone; a thin frame marks the region, a small bar below it
 * has the buttons, and a strip beside it shows what has been put together so far.
 * The user can scroll the page with the wheel or keyboard. Automatic scrolling
 * uses the wheel while the captured window still has the focus.
 *
 * Several times a second the region is read from the screen. A frame that differs
 * from the one before is placed on the canvas (the long picture so far) by its rows:
 *
 *   Every row of pixels gets one hash per vertical strip (STRIPS of them, the margins
 *   left out: a scroll bar moves at its own speed). Each row of the frame whose hash
 *   is rare among the canvas rows near the last position votes for the position that
 *   would put it on the canvas row with the same hash. Rows of plain background are
 *   everywhere and vote for nothing. Neither does anything that looks as it did in
 *   the frame before: what stays in place while the page moves (a side bar, a header)
 *   knows nothing about where the page went. The position with the most votes wins
 *   if it is clear of the runner-up; otherwise the frame is left out and the bar says
 *   to scroll back a little, until a frame fits again.
 *
 *   A new frame can extend either end of the canvas. Join it inside the overlap so
 *   fixed headers, footers, and transient link previews are not repeated at each step.
 */
#pragma GCC optimize("O2")
#include "common.h"
#include "config.h"
#include "draw.h"
#include "image.h"
#include "image_edit.h"
#include "lang.h"
#include "ocr.h"
#include "overlay.h"
#include "pin.h"
#include "hdr.h"
#include "ov_layout.inc"
#include <dwmapi.h>
#include <math.h>
#include <stddef.h>

#define LONG_CLASS L"sniplite.long"
#define STRIPS 8
#define GRAY_COLS 32
#define MAX_ROWS 32000        /* of the long picture */
#define MAX_PIXELS 40000000   /* and of its size: 160 MB */
#define TICK_MS 30
#define TICK_QUIET_MS 120     /* while nothing changes */
#define TIMER_GRAB 1
#define TIMER_AUTO 2
#define AUTO_STEP_MS 1100     /* a wheel step, then time for the page to settle */
#define HK_CANCEL 1
#define HK_DONE 2
#define HK_SAVE 3

typedef struct {
    uint32_t key; /* a row's hash; 0: free */
    int32_t n;    /* canvas rows that have it */
    int32_t row[3];
} Slot;

enum { BT_OCR, BT_OCRCOPY, BT_EDIT, BT_PIN, BT_SAVE, BT_CLOSE, BT_OK, BT_COUNT };
#define BT_AUTO 100      /* the status side of the bar: click to pause or resume */
static const int kIcon[BT_COUNT] = {IC_OCR, IC_OCRCOPY, IC_PEN, IC_PIN, IC_SAVE, IC_CLOSE, IC_OK};
static const int kActionText[BT_COUNT] = {S_TIP_OCR, S_TIP_OCRCOPY, S_LONG_EDIT, S_TIP_PIN, S_TIP_SAVE, S_TIP_QUIT, S_TIP_COPY};
static const int kActionOrder[BT_COUNT] = {BT_OK, BT_SAVE, BT_PIN, BT_EDIT, BT_OCR, BT_OCRCOPY, BT_CLOSE};

extern uint8_t O[]; /* the capture's state (ov_layout.inc) */
extern const uint32_t *ui_pal; /* the bars' colors, by P_* (ov_base.S, main.c) */

static struct {
    bool on, first, lost, full;
    bool reading; /* the text panel shows the picture's text: nothing is added meanwhile */
    bool saving;  /* a modal dialog may dispatch queued window messages */
    RECT rc; /* the region on the screen */
    int w, h;
    float s;
    HWND frame, bar, view;
    Img shot;         /* the frame just read */
    bool grab_failed;
    uint32_t *canvas, *pixel_reserve, *hash_reserve;
    int rows, max_rows, first_row; /* first_row is relative to the original viewport, even when negative */
    int pos;          /* the canvas row at the top of the last frame that fitted */
    uint32_t *chash;  /* STRIPS hashes per canvas row */
    uint32_t *fhash, *phash; /* per row of this frame, of the one before */
    uint8_t *gray_cur, *gray_prev; /* GRAY_COLS luminance samples per row */
    bool moved_since_step;
    int x0, sw;       /* the strips: first column, width */
    Slot *table;
    int tsize;
    int *vote;
    int quiet;        /* ticks without a change */
    uint32_t *thumb;  /* scaled scanlines, cached only for the visible preview */
    int *thumb_tags;
    int tw, tcap;
    Img barimg;
    RECT status, button[BT_COUNT];
    int icon;
    HFONT bar_font;
    const WCHAR *bar_face;
    int hover, down;  /* the bar's button under the mouse, pressed; -1 none */
    bool tracking, enter_key, esc_key, save_key;
    Binding save;
    bool auto_on, auto_paused, auto_done, auto_manual; /* the page is scrolled for the user */
    int auto_rows;    /* rows when the last wheel step was sent */
    int auto_delta;   /* rows the last wheel step moved the page */
    int auto_miss;    /* steps that brought nothing new */
    bool auto_sent;
    bool auto_moved;  /* a step of this run brought new rows: steps that bring none mean the end */
    HWND target;
    DWORD target_pid;
    bool cursor_saved; /* the wheel needs the cursor over the page: it was moved once */
    POINT cursor_at;
    uint64_t settle;  /* no grab before this tick: the page is still moving */
} L;
static unsigned begun; /* long screenshots so far: one that waited for a dialog can tell whether it is still the one */

static int px(float v) { return (int)lroundf(v * L.s); }

/* ---- rows ---- */

static inline uint32_t strip_hash(const uint32_t *p, int n)
{
    uint64_t a = 0x9E3779B97F4A7C15ull, b = 0xC2B2AE3D27D4EB4Full, v;
    int i = 0;
    for (; i + 4 <= n; i += 4) { /* two chains: the multiplies overlap */
        memcpy(&v, p + i, 8);
        a = (a ^ v) * 0xFF51AFD7ED558CCDull;
        memcpy(&v, p + i + 2, 8);
        b = (b ^ v) * 0xC4CEB9FE1A85EC53ull;
    }
    for (; i < n; i++)
        a = (a ^ p[i]) * 0xFF51AFD7ED558CCDull;
    a = (a ^ (b >> 32 | b << 32)) * 0x9E3779B97F4A7C15ull;
    uint32_t h = (uint32_t)(a >> 32);
    return h + !h; /* 0 marks a free slot */
}

static void hash_frame(void)
{
    for (int y = 0; y < L.h; y++) {
        const uint32_t *row = L.shot.px + (size_t)y * L.w + L.x0;
        uint32_t *out = L.fhash + (size_t)y * STRIPS;
        for (int s = 0; s < STRIPS; s++)
            out[s] = strip_hash(row + s * L.sw, L.sw);
    }
}

static inline Slot *slot_of(uint32_t key)
{
    unsigned mask = (unsigned)L.tsize - 1, i = key & mask;
    while (L.table[i].key && L.table[i].key != key)
        i = (i + 1) & mask;
    return &L.table[i];
}

/* Where on the canvas this frame's top row is; false when it cannot be told. */
static bool place(int *at)
{
    int h = L.h, base = L.pos - h, nbin = 2 * h + 1;
    int lo = MAXI(L.pos - h, 0), hi = MINI(L.pos + 2 * h, L.rows);
    memset(L.vote, 0, (size_t)nbin * sizeof(int));
    for (int s = 0; s < STRIPS; s++) {
        int y = 0;
        while (y < h && L.fhash[(size_t)y * STRIPS + s] == L.phash[(size_t)y * STRIPS + s])
            y++;
        if (y == h)
            continue; /* a stationary strip casts no votes */
        memset(L.table, 0, (size_t)L.tsize * sizeof(Slot));
        for (int r = lo; r < hi; r++) {
            uint32_t key = L.chash[(size_t)r * STRIPS + s];
            Slot *e = slot_of(key);
            e->key = key;
            if (e->n < 3)
                e->row[e->n] = r;
            e->n++;
        }
        for (; y < h; y++) {
            uint32_t key = L.fhash[(size_t)y * STRIPS + s];
            if (key == L.phash[(size_t)y * STRIPS + s])
                continue; /* as in the frame before: it did not move, so it says nothing about where */
            const Slot *e = slot_of(key);
            if (!e->key || e->n > 3)
                continue; /* not on the canvas here, or everywhere on it */
            for (int j = 0; j < e->n; j++) {
                unsigned bin = (unsigned)(e->row[j] - y - base);
                if (bin < (unsigned)nbin)
                    L.vote[bin]++;
            }
        }
    }
    int min_move = L.auto_on && L.auto_delta ? MAXI(8, L.auto_delta / 3) : 0;
    int best = -1, most = 0, next = 0, fbest = -1, fmost = 0, fnext = 0, need = MAXI(16, h / 8);
    for (int i = 0; i < nbin; i++) {
        if (L.vote[i] > most) {
            next = most;
            best = i;
            most = L.vote[i];
        } else if (L.vote[i] > next) {
            next = L.vote[i];
        }
        int ati = base + i;
        if (L.auto_on && ati > L.pos && ati - L.pos >= min_move) {
            if (L.vote[i] > fmost) {
                fnext = fmost;
                fbest = i;
                fmost = L.vote[i];
            } else if (L.vote[i] > fnext) {
                fnext = L.vote[i];
            }
        }
    }
    bool upward = best >= 0 && base + best < L.pos && most >= need && most >= 2 * next;
    if (L.auto_on && !upward) {
        best = fbest, most = fmost, next = fnext;
    }
    bool clear = most >= need && most >= 2 * next;
    /* A page that repeats (the same bands, the same table rows) can leave a second
     * position close behind. Going down, the page can only have moved forward: take
     * the best one there. */
    if (L.auto_on && most >= MAXI(16, need / 2) && most > next && best >= 0 && base + best > L.pos)
        clear = true;
    /* A narrow text column or wide margins can produce fewer than h/8 votes;
     * a decisive winner is still a valid placement. */
    if (!clear && best >= 0 && most >= 12 && most >= 4 * next)
        clear = true;
    if (clear) {
        *at = base + best;
        return true;
    }
    /* What changed is on the canvas nowhere near (something on the page changed where it
     * stands, or the page went too far). Still in place if the frame looks like the
     * canvas does there. */
    int same = 0, all = 0;
    for (int y = MAXI(0, -L.pos); y < h && L.pos + y < L.rows; y++) {
        const uint32_t *f = L.fhash + (size_t)y * STRIPS, *c = L.chash + (size_t)(L.pos + y) * STRIPS;
        for (int s = 0; s < STRIPS; s++)
            same += f[s] == c[s];
        all += STRIPS;
    }
    *at = L.pos;
    /* Blank margins and fixed chrome match at the old position even after a
     * large jump. Only treat the frame as unmoved when nearly all rows agree. */
    return all && same * 8 >= all * 7;
}

static inline uint8_t lum_of(uint32_t c)
{
    return (uint8_t)(((c >> 16 & 255) * 77 + (c >> 8 & 255) * 150 + (c & 255) * 29) >> 8);
}

static void gray_frame(uint8_t *out)
{
    int span = STRIPS * L.sw;
    for (int y = 0; y < L.h; y++) {
        const uint32_t *row = L.shot.px + (size_t)y * L.w + L.x0;
        for (int c = 0; c < GRAY_COLS; c++)
            out[(size_t)y * GRAY_COLS + c] = lum_of(row[(int)((int64_t)c * span / GRAY_COLS)]);
    }
}

/* When rare-row voting is inconclusive (narrow text, wide margins, or a tiny
 * smooth-scroll step), match the overlap directly by luminance SAD. */
static bool sad_place(int *at)
{
    if (!L.gray_cur || !L.gray_prev)
        return false;
    int h = L.h, max_d = h / 4;
    long best = -1, second = -1, zero = -1;
    int best_d = 0;
    for (int d = -max_d; d <= max_d; d++) {
        int y0 = MAXI(0, -d), y1 = MINI(h, h - d);
        if (y1 - y0 < h / 4)
            continue;
        long sad = 0;
        for (int y = y0; y < y1; y++) {
            const uint8_t *a = L.gray_cur + (size_t)(y + d) * GRAY_COLS;
            const uint8_t *b = L.gray_prev + (size_t)y * GRAY_COLS;
            for (int c = 0; c < GRAY_COLS; c++)
                sad += abs((int)a[c] - (int)b[c]);
        }
        if (d == 0)
            zero = sad;
        if (best < 0 || sad < best) {
            second = best;
            best = sad;
            best_d = d;
        } else if (sad > best && (second < 0 || sad < second)) {
            second = sad;
        }
    }
    if (best_d != 0 && zero > 0 && best * 2 + 12 < zero && second > 0 && best * 5 <= second * 3) {
        *at = L.pos + best_d;
        return true;
    }
    return false;
}

/* Preview rows are anchored to the original document coordinates, so prepending
 * pixels leaves already sampled interior rows valid. */
static int floor_ratio(int v, int scale, int divisor)
{
    int product = v * scale;
    return product >= 0 ? product / divisor : -((-product + divisor - 1) / divisor);
}

static void store_rows(int start, int from, int count)
{
    memcpy(L.canvas + (size_t)start * L.w, L.shot.px + (size_t)from * L.w, (size_t)count * L.w * 4);
    memcpy(L.chash + (size_t)start * STRIPS, L.fhash + (size_t)from * STRIPS, (size_t)count * STRIPS * 4);
    if (!L.thumb_tags)
        return;
    int lo = floor_ratio(L.first_row + start, L.tw, L.w);
    int hi = floor_ratio(L.first_row + start + count - 1, L.tw, L.w);
    for (int i = 0; i < L.tcap; ++i)
        if (L.thumb_tags[i] >= lo - 1 && L.thumb_tags[i] <= hi + 1)
            L.thumb_tags[i] = INT_MIN;
}

/* 64-bit virtual address space leaves headroom on either side. Only the new
 * rows are committed. Neither an upward step nor a reversal copies the canvas. */
static bool grow_rows(int count, bool above)
{
    uint32_t *pixels = above ? L.canvas - (size_t)count * L.w : L.canvas + (size_t)L.rows * L.w;
    uint32_t *hashes = above ? L.chash - (size_t)count * STRIPS : L.chash + (size_t)L.rows * STRIPS;
    if (!VirtualAlloc(pixels, (size_t)count * L.w * 4, MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc(hashes, (size_t)count * STRIPS * 4, MEM_COMMIT, PAGE_READWRITE))
        return false;
    if (above) {
        L.canvas = pixels;
        L.chash = hashes;
        L.first_row -= count;
        L.pos += count;
    }
    L.rows += count;
    L.full = L.rows == L.max_rows;
    return true;
}

static bool grab(void)
{
    return shot_grab_live(&L.shot, L.rc.left, L.rc.top, SRCCOPY | CAPTUREBLT);
}

/* The region must still show the window being captured: a foreign window over
 * its center would otherwise be scrolled and stitched into the canvas. */
static bool region_occluded(void)
{
    if (!L.target)
        return false; /* no known target: capture whatever is there */
    POINT mid = {L.rc.left + (L.rc.right - L.rc.left) / 2, L.rc.top + (L.rc.bottom - L.rc.top) / 2};
    HWND w = WindowFromPoint(mid);
    if (!w)
        return false;
    DWORD pid = 0;
    if (GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId())
        return false; /* our frame, bar or preview */
    return GetAncestor(w, GA_ROOT) != L.target;
}

/* ---- the windows ---- */

static void bar_text(WCHAR *t, int cap, uint32_t *color)
{
    *color = ui_pal[P_NOTE];
    if (L.lost) {
        lstrcpynW(t, T(LONG_LOST), cap);
        *color = ui_pal[P_WARN];
    } else if (L.full) {
        lstrcpynW(t, T(LONG_FULL), cap);
    } else if (L.auto_on) {
        lstrcpynW(t, T(LONG_AUTO), cap);
    } else if (L.auto_done) {
        lstrcpynW(t, T(LONG_AUTO_END), cap);
    } else if (L.auto_manual) {
        lstrcpynW(t, T(LONG_AUTO_MANUAL), cap);
    } else if (L.auto_paused) {
        lstrcpynW(t, T(LONG_AUTO_PAUSED), cap);
    } else if (L.rows <= L.h) {
        lstrcpynW(t, T(LONG_HINT), cap);
    } else {
        wsprintfW(t, L"%d \x00D7 %d", L.w, L.rows);
    }
}

/* The work area is in physical pixels. Keep full-size targets and move the
 * status to its own line first; wrap the commands before shrinking them. */
static bool bar_layout(RECT work, bool text_tools, int *width, int *height)
{
    int available_w = work.right - work.left, available_h = work.bottom - work.top;
    int pad = MAXI(1, MINI(px(4), MINI(available_w, available_h) / 8));
    int inner_w = available_w - 2 * pad, inner_h = available_h - 2 * pad;
    int status_w = px(240), status_h = px(22), gap = px(2), button = px(30);
    int count = text_tools ? BT_COUNT : BT_COUNT - 2;
    if (inner_w <= 0 || inner_h <= 0)
        return false;

    int cols = count, x, y;
    if (status_w + count * button <= inner_w && button <= inner_h) {
        *width = 2 * pad + status_w + count * button;
        *height = 2 * pad + button;
        L.status = (RECT){pad, pad, pad + status_w, pad + button};
        x = L.status.right;
        y = pad;
    } else {
        button = MINI(button, MINI(inner_w, inner_h - status_h - gap));
        int rows = 0;
        for (; button > 0; --button) {
            cols = MINI(count, inner_w / button);
            rows = (count + cols - 1) / cols;
            if (status_h + gap + rows * button <= inner_h)
                break;
        }
        if (button <= 0)
            return false;
        /* Give long translated labels room without reducing the button targets. */
        if (inner_w < px(160) && px(36) + gap + rows * button <= inner_h)
            status_h = px(36);
        *width = 2 * pad + MINI(inner_w, MAXI(status_w, cols * button));
        *height = 2 * pad + status_h + gap + rows * button;
        L.status = (RECT){pad, pad, *width - pad, pad + status_h};
        x = pad;
        y = L.status.bottom + gap;
    }
    L.icon = MAXI(1, MINI(px(20), button - 4));
    for (int i = 0, shown = 0; i < BT_COUNT; ++i) {
        int id = kActionOrder[i];
        if (!text_tools && (id == BT_OCR || id == BT_OCRCOPY))
            continue;
        int left = x + (shown % cols) * button, top = y + (shown / cols) * button;
        L.button[id] = (RECT){left, top, left + button, top + button};
        ++shown;
    }
    return true;
}

static void bar_caption(WCHAR *text, int cap, uint32_t *color)
{
    if (L.hover < 0 || L.hover >= BT_COUNT) {
        bar_text(text, cap, color);
        return;
    }
    const WCHAR *label = g_tr[kActionText[L.hover]], *end = label;
    while (*end && !(end[0] == L' ' && end[1] == L' '))
        end++;
    int used = MINI((int)(end - label), cap - 1);
    lstrcpynW(text, label, used + 1);
    if (L.hover == BT_OK && L.enter_key)
        lstrcpynW(text + used, L"  Enter", cap - used);
    else if (L.hover == BT_CLOSE && L.esc_key)
        lstrcpynW(text + used, L"  Esc", cap - used);
    else if (L.hover == BT_SAVE && L.save_key && cap - used > 2) {
        WCHAR name[48];
        hotkey_format(L.save.mod, L.save.vk, name);
        lstrcpynW(text + used, L"  ", cap - used);
        lstrcpynW(text + used + 2, name, cap - used - 2);
    }
    *color = ui_pal[P_ICON];
}

static HFONT bar_font(void)
{
    const WCHAR *face = T(FONT);
    if (L.bar_face != face) {
        HFONT font = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        if (font) {
            if (L.bar_font)
                DeleteObject(L.bar_font);
            L.bar_font = font;
        }
        L.bar_face = face;
    }
    return L.bar_font ? L.bar_font : GetStockObject(DEFAULT_GUI_FONT);
}

/* the bar, into its picture: what the picture is now, and the buttons */
static void bar_draw(void)
{
    RECT rc = {0, 0, L.barimg.w, L.barimg.h};
    Surf s = surf_img(&L.barimg, 0, 0);
    d_fill(&s, rc, ui_pal[P_BG]);
    d_frame(&s, rc, px(1), ui_pal[P_ICON_OFF]);
    if (L.target && L.hover == BT_AUTO)
        d_fill(&s, rect_inflate(L.status, -px(2)), ui_pal[L.down == BT_AUTO ? P_DOWN : P_HOVER]);
    for (int i = 0; i < BT_COUNT; i++) {
        RECT b = L.button[i];
        if (IsRectEmpty(&b))
            continue;
        bool enabled = i == BT_CLOSE || (!L.first && L.rows != 0);
        if (enabled && (i == L.hover || i == BT_OK || (i == BT_OCR && L.reading))) {
            int palette = i == L.down ? P_DOWN : i == L.hover ? P_HOVER : P_ON;
            int inset = MINI(px(2), (b.right - b.left - 1) / 2);
            d_fill(&s, rect_inflate(b, -inset), ui_pal[palette]);
        }
        float x = (b.left + b.right - L.icon) * .5f, y = (b.top + b.bottom - L.icon) * .5f;
        d_icon(&s, kIcon[i], x, y, (float)L.icon, ui_pal[!enabled ? P_ICON_OFF : i == BT_OK ? P_OK : P_ICON]);
    }
    WCHAR t[96];
    uint32_t color;
    bar_caption(t, COUNTOF(t), &color);
    HGDIOBJ old = SelectObject(L.barimg.dc, bar_font());
    SetBkMode(L.barimg.dc, TRANSPARENT);
    SetTextColor(L.barimg.dc, RGB(color >> 16, color >> 8 & 255, color & 255));
    RECT tr = L.status;
    tr.left += px(6);
    tr.right -= px(2);
    UINT flags = DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS;
    if (tr.bottom - tr.top > px(30)) {
        RECT measure = tr;
        flags |= DT_WORDBREAK | DT_EDITCONTROL;
        DrawTextW(L.barimg.dc, t, -1, &measure, flags | DT_CALCRECT);
        tr.top += MAXI(0, (tr.bottom - measure.bottom) / 2);
    } else {
        flags |= DT_VCENTER | DT_SINGLELINE;
    }
    DrawTextW(L.barimg.dc, t, -1, &tr, flags);
    SelectObject(L.barimg.dc, old);
}

static void bar_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    bar_draw();
    BitBlt(dc, 0, 0, L.barimg.w, L.barimg.h, L.barimg.dc, 0, 0, SRCCOPY);
    EndPaint(h, &ps);
}

/* the strip: the end of the long picture so far, and a mark where the page is now */
static void view_draw(HDC dc, RECT rc)
{
    int first = -floor_ratio(-L.first_row, L.tw, L.w);
    int end = floor_ratio(L.first_row + L.rows, L.tw, L.w);
    int shown = MINI(end - first, L.tcap);
    int center = floor_ratio(L.first_row + L.pos + L.h / 2, L.tw, L.w);
    int from = CLAMPI(center - shown / 2, first, end - shown);
    if (shown > 0) {
        for (int k = from; k < from + shown; ++k) {
            int slot = (k % L.tcap + L.tcap) % L.tcap;
            if (L.thumb_tags[slot] == k)
                continue;
            int ya = floor_ratio(k, L.w, L.tw) - L.first_row;
            int yb = floor_ratio(k + 1, L.w, L.tw) - L.first_row;
            uint32_t *dst = L.thumb + (size_t)slot * L.tw;
            for (int x = 0; x < L.tw; x++) {
                int xa = x * L.w / L.tw, xb = (x + 1) * L.w / L.tw;
                unsigned r = 0, g = 0, b = 0, n = (unsigned)((xb - xa) * (yb - ya));
                for (int y = ya; y < yb; ++y) {
                    const uint32_t *row = L.canvas + (size_t)y * L.w;
                    for (int i = xa; i < xb; ++i) {
                        uint32_t v = row[i];
                        b += v & 255; g += (v >> 8) & 255; r += (v >> 16) & 255;
                    }
                }
                dst[x] = (r / n) << 16 | (g / n) << 8 | b / n;
            }
            L.thumb_tags[slot] = k;
        }
        int slot = (from % L.tcap + L.tcap) % L.tcap;
        for (int y = 0; y < shown; slot = 0) {
            int lines = MINI(shown - y, L.tcap - slot);
            BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), L.tw, -lines, 1, 32, BI_RGB}, {{0}}};
            SetDIBitsToDevice(dc, 0, y, L.tw, lines, 0, 0, 0, lines, L.thumb + (size_t)slot * L.tw, &bi, DIB_RGB_COLORS);
            y += lines;
        }
    }
    RECT rest = {0, shown, rc.right, rc.bottom};
    HBRUSH dark = CreateSolidBrush(RGB(40, 40, 40)), accent = CreateSolidBrush(RGB(ACCENT >> 16, ACCENT >> 8 & 255, ACCENT & 255));
    FillRect(dc, &rest, dark);
    if (!L.lost && shown > 0) {
        RECT now = {0, floor_ratio(L.first_row + L.pos, L.tw, L.w) - from, rc.right, floor_ratio(L.first_row + L.pos + L.h, L.tw, L.w) - from};
        now.top = MAXI(now.top, 0), now.bottom = MINI(now.bottom, MAXI(shown, 1));
        if (now.bottom > now.top) {
            FrameRect(dc, &now, accent);
            now = rect_inflate(now, -1);
            if (now.bottom > now.top)
                FrameRect(dc, &now, accent);
        }
    }
    DeleteObject(dark);
    DeleteObject(accent);
}

static void view_paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    view_draw(dc, rc);
    EndPaint(h, &ps);
}

static void auto_stop(bool done, bool manual);

/* Join within the overlap, away from either viewport edge. Fixed full-width
 * headers and footers further restrict which rows both frames saw cleanly. */
static bool extend_frame(int at)
{
    bool above = at < 0;
    int delta = above ? -at : at + L.h - L.rows;
    if (delta <= 0 || L.full)
        return true;
    int overlap = L.h - delta, top = 0, bottom = 0;
    if (overlap <= 0)
        return false;
    while (top < overlap && !memcmp(L.fhash + (size_t)top * STRIPS, L.phash + (size_t)top * STRIPS, STRIPS * 4))
        ++top;
    while (bottom < overlap - top) {
        size_t i = (size_t)(L.h - 1 - bottom) * STRIPS;
        if (memcmp(L.fhash + i, L.phash + i, STRIPS * 4))
            break;
        ++bottom;
    }
    if (top + bottom >= overlap)
        return false;
    /* Keep the older observation through most of the overlap. Refresh its
     * trailing edge, where a browser's link status can cover part of a row. */
    int margin = MINI(64, MAXI(1, L.h / 8));
    int seam = above ? MINI(overlap / 2, margin) : MAXI(overlap / 2, overlap - margin);
    seam = CLAMPI(seam, top, overlap - bottom);
    int add = MINI(delta, L.max_rows - L.rows);
    int old_rows = L.rows;
    if (!grow_rows(add, above))
        return false;
    if (above)
        store_rows(0, delta - add, add + seam);
    else
        store_rows(old_rows - overlap + seam, seam, overlap - seam + add);
    return true;
}

static bool stitch_frame(void)
{
    hash_frame();
    if (L.first) {
        if (!grow_rows(L.h, false))
            return false;
        store_rows(0, 0, L.h);
        L.first = false;
    } else if (!memcmp(L.fhash, L.phash, (size_t)L.h * STRIPS * 4)) {
        return false;
    } else {
        int at, old_pos = L.pos, origin = L.first_row;
        L.moved_since_step = true;
        bool found = place(&at);
        if (!found || (at == old_pos && memcmp(L.fhash, L.phash, (size_t)L.h * STRIPS * 4) != 0)) {
            int sat = old_pos;
            if (sad_place(&sat)) {
                at = sat;
                found = true;
            }
        }
        L.lost = !found;
        if (!L.lost && at != old_pos) {
            if (L.auto_on && at < old_pos)
                auto_stop(false, true);
            if (extend_frame(at)) {
                if (L.auto_on && at > old_pos)
                    L.auto_delta = at - old_pos;
                L.pos = CLAMPI(at + origin - L.first_row, 0, L.rows - L.h);
            } else {
                L.lost = true;
            }
        }
    }
    uint32_t *old = L.phash;
    L.phash = L.fhash;
    L.fhash = old;
    if (L.gray_cur && L.gray_prev) {
        gray_frame(L.gray_cur);
        uint8_t *g = L.gray_prev;
        L.gray_prev = L.gray_cur;
        L.gray_cur = g;
    }
    return true;
}

static void stitch_free(void)
{
    if (L.pixel_reserve)
        VirtualFree(L.pixel_reserve, 0, MEM_RELEASE);
    if (L.hash_reserve)
        VirtualFree(L.hash_reserve, 0, MEM_RELEASE);
    L.pixel_reserve = L.hash_reserve = NULL;
    img_destroy(&L.shot);
    mem_free(L.fhash);
    mem_free(L.phash);
    mem_free(L.gray_cur);
    mem_free(L.gray_prev);
    mem_free(L.table);
    mem_free(L.vote);
    L.canvas = NULL;
    L.chash = L.fhash = L.phash = NULL;
    L.table = NULL;
    L.vote = NULL;
    L.gray_cur = L.gray_prev = NULL;
}

/* a region w by h: everything the stitching needs, the canvas empty */
static bool stitch_start(int w, int h)
{
    if (w < 32 || h < 32)
        return false;
    int max_rows = MINI(MAX_ROWS, MAX_PIXELS / w);
    if (h > max_rows)
        return false;
    L.w = w, L.h = h;
    L.first = true, L.lost = L.full = false;
    L.rows = L.pos = L.first_row = 0;
    L.max_rows = max_rows;
    L.x0 = w / 16, L.sw = MAXI((w - 2 * L.x0) / STRIPS, 1);
    for (L.tsize = 1024; L.tsize < 6 * h; L.tsize *= 2)
        ;
    size_t headroom = (size_t)(max_rows - h);
    L.pixel_reserve = VirtualAlloc(NULL, (headroom + max_rows) * w * 4, MEM_RESERVE, PAGE_READWRITE);
    L.hash_reserve = VirtualAlloc(NULL, (headroom + max_rows) * STRIPS * 4, MEM_RESERVE, PAGE_READWRITE);
    L.canvas = L.pixel_reserve ? L.pixel_reserve + headroom * w : NULL;
    L.chash = L.hash_reserve ? L.hash_reserve + headroom * STRIPS : NULL;
    L.fhash = mem_alloc((size_t)h * STRIPS * sizeof(uint32_t));
    L.phash = mem_alloc((size_t)h * STRIPS * sizeof(uint32_t));
    L.gray_cur = mem_alloc((size_t)h * GRAY_COLS);
    L.gray_prev = mem_alloc((size_t)h * GRAY_COLS);
    L.table = mem_alloc((size_t)L.tsize * sizeof(Slot));
    L.vote = mem_alloc((size_t)(2 * h + 1) * sizeof(int));
    return L.canvas && L.chash && L.fhash && L.phash && L.gray_cur && L.gray_prev && L.table && L.vote && img_create(&L.shot, w, h);
}

static void long_end(bool opening_editor);
static void long_done(int button, int source);
static void hotkeys(bool on);

/* the text panel is gone: the keys and the scrolling are the long screenshot's again */
static void reading_end(void)
{
    L.reading = false;
    hotkeys(true);
    if (L.auto_on)
        SetTimer(L.bar, TIMER_AUTO, AUTO_STEP_MS, NULL);
    SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
    InvalidateRect(L.bar, NULL, FALSE);
}

static void tick(void)
{
    if (ov_active()) { /* a capture began: this one is over */
        long_end(false);
        return;
    }
    if (L.reading) { /* until the text panel is closed */
        if (ocr_picture_shown())
            return;
        reading_end();
    }
    if (L.settle && GetTickCount64() < L.settle)
        return; /* the page is still easing into its new place */
    L.settle = 0;
    bool was_first = L.first, was_lost = L.lost;
    int rows = L.rows, pos = L.pos;
    L.grab_failed = !grab();
    bool occluded = !L.grab_failed && region_occluded();
    if (occluded) {
        if (L.auto_on)
            auto_stop(false, false);
        if (!L.lost) {
            L.lost = true;
            InvalidateRect(L.bar, NULL, FALSE);
            if (L.view)
                InvalidateRect(L.view, NULL, FALSE);
        }
    }
    if (L.grab_failed || occluded || !stitch_frame()) {
        if (++L.quiet == 12 && !L.auto_on)
            SetTimer(L.bar, TIMER_GRAB, TICK_QUIET_MS, NULL);
        return;
    }
    if (L.quiet >= 12 || was_first || L.auto_on)
        SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
    L.quiet = 0;
    if (L.view && (rows != L.rows || pos != L.pos || was_lost != L.lost))
        InvalidateRect(L.view, NULL, FALSE);
    if (rows != L.rows || was_lost != L.lost)
        InvalidateRect(L.bar, NULL, FALSE);
    WCHAR dbg[MAX_PATH];
    DWORD dn = GetEnvironmentVariableW(L"SNIPLITE_LONG_DEBUG", dbg, COUNTOF(dbg));
    if (dn && dn < COUNTOF(dbg)) {
        HANDLE f = CreateFileW(dbg, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            char line[160];
            int n = wsprintfA(line, "rows=%d pos=%d lost=%d moved=%d auto=%d\r\n",
                              L.rows, L.pos, L.lost, L.moved_since_step, L.auto_on);
            DWORD wr; WriteFile(f, line, n, &wr, NULL); CloseHandle(f);
        }
    }
}

static int bar_hit(LPARAM lp)
{
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = 0; i < BT_COUNT; i++) {
        if (PtInRect(&L.button[i], p))
            return i;
    }
    if (PtInRect(&L.status, p))
        return BT_AUTO;
    return -1;
}

/* ---- automatic scrolling ---- */

static POINT region_center(void)
{
    return (POINT){L.rc.left + L.w / 2, L.rc.top + L.h / 2};
}

static HWND window_at(POINT point)
{
    return GetAncestor(WindowFromPoint(point), GA_ROOT);
}

static bool target_ready(POINT center)
{
    DWORD pid = 0;
    return L.target && window_at(center) == L.target &&
           GetAncestor(GetForegroundWindow(), GA_ROOT) == L.target &&
           GetWindowThreadProcessId(L.target, &pid) && pid == L.target_pid;
}

static void restore_cursor(void)
{
    if (!L.cursor_saved)
        return;
    POINT c, center = region_center();
    if (GetCursorPos(&c) && c.x == center.x && c.y == center.y && target_ready(center))
        SetCursorPos(L.cursor_at.x, L.cursor_at.y);
    L.cursor_saved = false;
}

static void auto_stop(bool done, bool manual)
{
    restore_cursor();
    L.auto_on = false;
    L.auto_done = done;
    L.auto_manual = manual;
    L.auto_paused = !done && !manual;
    if (L.bar) {
        KillTimer(L.bar, TIMER_AUTO);
        SetTimer(L.bar, TIMER_GRAB, TICK_QUIET_MS, NULL);
        InvalidateRect(L.bar, NULL, FALSE);
    }
}

static void auto_toggle(void)
{
    if (L.auto_on) {
        auto_stop(false, false);
        return;
    }
    if (!L.target)
        return;
    L.auto_on = true;
    L.auto_paused = L.auto_done = L.auto_manual = false;
    L.auto_miss = 0;
    L.auto_delta = 0;
    L.auto_sent = L.auto_moved = false;
    L.auto_rows = L.rows;
    SetTimer(L.bar, TIMER_AUTO, 250, NULL);
    SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
    InvalidateRect(L.bar, NULL, FALSE);
}

/* Move the pointer at most once, only to the window whose pixels are being captured. */
static bool auto_wheel(void)
{
    POINT center = region_center(), c;
    if (!target_ready(center) || !GetCursorPos(&c))
        return false;
    if (!PtInRect(&L.rc, c) || window_at(c) != L.target) {
        if (L.auto_sent || L.cursor_saved || !SetCursorPos(center.x, center.y))
            return false;
        L.cursor_at = c;
        L.cursor_saved = true;
        if (!GetCursorPos(&c) || c.x != center.x || c.y != center.y || !target_ready(center))
            return false;
    }
    /* Small steps: consecutive frames need enough rows in common to stitch them. */
    int notches = CLAMPI(L.h / 500, 1, 2);
    INPUT in = {0};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    in.mi.mouseData = (DWORD)(-WHEEL_DELTA * notches);
    return SendInput(1, &in, sizeof in) == 1; /* refused: another desktop has the input, or a program above us */
}

static void auto_step(void)
{
    if (!L.on || !L.auto_on || L.reading)
        return;
    if (L.full) {
        auto_stop(false, false);
        return;
    }
    if (L.first || L.grab_failed) {
        SetTimer(L.bar, TIMER_AUTO, 250, NULL);
        return;
    }
    if (L.lost) { /* the frame no longer fits: let the user bring it back by hand */
        auto_stop(false, false);
        return;
    }
    if (L.auto_sent) {
        if (L.rows == L.auto_rows) {
            /* Only a motionless screen means the bottom of the page; a moving
             * screen whose rows did not grow is a stitch miss, not the end. */
            if (!L.moved_since_step) {
                if (++L.auto_miss >= 3) {
                    auto_stop(L.auto_moved, !L.auto_moved);
                    return;
                }
            } else {
                L.auto_miss = 0;
                if (L.lost) {
                    auto_stop(false, false);
                    return;
                }
            }
        } else {
            L.auto_miss = 0;
            L.auto_moved = true;
        }
    }
    L.moved_since_step = false;
    L.auto_rows = L.rows;
    if (!auto_wheel()) {
        auto_stop(false, true);
        return;
    }
    L.auto_sent = true;
    /* Let the wheel reach the page, then keep sampling through smooth scrolling
     * instead of discarding every intermediate frame for 800 ms. */
    L.settle = GetTickCount64() + 80;
    SetTimer(L.bar, TIMER_AUTO, AUTO_STEP_MS, NULL);
    SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
}

static LRESULT CALLBACK long_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND)
        return 1;
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE; /* the keyboard stays with the page being scrolled */
    if (h == L.view && m == WM_PAINT) {
        view_paint(h);
        return 0;
    }
    if (h == L.frame && m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH accent = CreateSolidBrush(RGB(ACCENT >> 16, ACCENT >> 8 & 255, ACCENT & 255));
        FillRect(dc, &ps.rcPaint, accent);
        DeleteObject(accent);
        EndPaint(h, &ps);
        return 0;
    }
    if (h != L.bar || !L.on)
        return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_PAINT: bar_paint(h); return 0;
    case WM_TIMER:
        if (L.saving)
            return 0;
        if (wp == TIMER_AUTO)
            auto_step();
        else
            tick();
        return 0;
    case WM_HOTKEY:
        if (wp == HK_DONE && L.enter_key && lp == MAKELPARAM(0, VK_RETURN))
            long_done(BT_OK, LEAVE_CLOSE);
        else if (wp == HK_SAVE && L.save_key && lp == MAKELPARAM(L.save.mod, L.save.vk))
            long_done(BT_SAVE, LEAVE_CLOSE);
        else if (wp == HK_CANCEL && L.esc_key && lp == MAKELPARAM(0, VK_ESCAPE))
            long_done(BT_CLOSE, LEAVE_ESC);
        return 0;
    case WM_MOUSEMOVE: {
        int at = bar_hit(lp);
        if (at != L.hover) {
            L.hover = at;
            InvalidateRect(h, NULL, FALSE);
        }
        if (!L.tracking) {
            TRACKMOUSEEVENT tme = {sizeof tme, TME_LEAVE, h, 0};
            L.tracking = TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        L.tracking = false;
        L.hover = L.down = -1;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        L.down = bar_hit(lp);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int at = bar_hit(lp), was = L.down;
        L.down = -1;
        InvalidateRect(h, NULL, FALSE);
        if (at >= 0 && at == was)
            long_done(at, LEAVE_CLOSE);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

static HWND make(DWORD ex, int x, int y, int w, int h)
{
    HWND wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | ex, LONG_CLASS, L"sniplite", WS_POPUP, x, y, w, h, NULL,
                               NULL, GetModuleHandleW(NULL), NULL);
    if (wnd) {
        SetWindowDisplayAffinity(wnd, 0x11); /* WDA_EXCLUDEFROMCAPTURE: never part of what is read from the screen */
        if (ex & WS_EX_LAYERED)
            SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA);
    }
    return wnd;
}

/* While capture owns these commands, the foreground page still receives scrolling. */
static void hotkeys(bool on)
{
    if (on) {
        scroll_save_reserve(L.save);
        if (!L.esc_key)
            L.esc_key = RegisterHotKey(L.bar, HK_CANCEL, 0, VK_ESCAPE);
        if (!L.enter_key)
            L.enter_key = RegisterHotKey(L.bar, HK_DONE, 0, VK_RETURN);
        if (!L.save_key && L.save.vk)
            L.save_key = RegisterHotKey(L.bar, HK_SAVE, L.save.mod | MOD_NOREPEAT, L.save.vk);
    } else {
        if (L.esc_key) UnregisterHotKey(L.bar, HK_CANCEL);
        if (L.enter_key) UnregisterHotKey(L.bar, HK_DONE);
        if (L.save_key) UnregisterHotKey(L.bar, HK_SAVE);
        L.esc_key = L.enter_key = L.save_key = false;
        scroll_save_reserve((Binding){0});
    }
}

static void long_end(bool opening_editor)
{
    if (!L.on)
        return;
    restore_cursor();
    L.on = false;
    if (L.bar) {
        KillTimer(L.bar, TIMER_GRAB);
        KillTimer(L.bar, TIMER_AUTO);
        hotkeys(false);
    }
    if (L.reading)
        ocr_picture_hide();
    HWND w[3] = {L.frame, L.bar, L.view};
    for (int i = 0; i < 3; i++)
        if (w[i])
            DestroyWindow(w[i]);
    stitch_free();
    if (L.bar_font)
        DeleteObject(L.bar_font);
    img_destroy(&L.barimg);
    mem_free(L.thumb);
    mem_free(L.thumb_tags);
    memset(&L, 0, sizeof L);
    capture_note(opening_editor ? END_LONG_EDIT : END_LONG_DONE, NULL, true);
}

static void long_show(int cmd)
{
    HWND windows[] = {L.frame, L.view, L.bar};
    for (int i = 0; i < COUNTOF(windows); i++)
        if (windows[i])
            ShowWindow(windows[i], cmd);
}

/* The text of the long picture as it is now. In the panel (it stands beside the region
 * and the strip, and the picture stops growing while it shows), or to the clipboard,
 * which ends the long screenshot like copying the picture does. */
static void long_text(bool panel)
{
    if (L.reading) { /* the button again: the panel goes, scrolling goes on */
        ocr_picture_hide();
        reading_end();
        return;
    }
    bool auto_was = L.auto_on;
    KillTimer(L.bar, TIMER_AUTO); /* the text panel owns the picture while it is open */
    RECT beside = L.rc, view;
    if (L.view && GetWindowRect(L.view, &view))
        beside = rect_union(beside, view);
    bool sent = ocr_picture(L.canvas, L.w, L.rows, beside, panel ? L.bar : NULL);
    if (!sent) { /* The picture stays if OCR is unavailable or cannot accept it. */
        if (auto_was)
            SetTimer(L.bar, TIMER_AUTO, AUTO_STEP_MS, NULL);
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (!panel) {
        long_end(false);
        return;
    }
    L.reading = true;
    hotkeys(false); /* Enter and Esc are for the panel's text now */
    SetTimer(L.bar, TIMER_GRAB, 300, NULL);
    InvalidateRect(L.bar, NULL, FALSE);
}

void long_cancel(void) { long_end(false); }

/* a button of the bar, Enter (like its check mark) or Esc (like its cross) */
static void long_done(int button, int source)
{
    if (!L.on || L.saving)
        return;
    if (button == BT_AUTO) {
        auto_toggle();
        return;
    }
    if (button == BT_CLOSE && !L.first && L.rows) { /* a picture would be lost: the user may be asked first */
        unsigned mine = begun;
        bool keys = !L.reading;
        if (keys)
            hotkeys(false); /* Esc and Enter are the question's while it shows */
        L.saving = true;    /* suspend stitching and other toolbar commands while the bar holds the question */
        bool go = leave_ok(L.bar, source);
        if (!L.on || mine != begun)
            return; /* ended meanwhile: a capture began */
        L.saving = false;
        if (!go) {
            if (keys && !L.reading)
                hotkeys(true);
            return;
        }
    }
    if (button == BT_CLOSE) {
        long_end(false);
        return;
    }
    if (L.first || !L.rows) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    if (button == BT_OCR || button == BT_OCRCOPY) {
        long_text(button == BT_OCR);
        return;
    }
    if (L.reading) {
        ocr_picture_hide();
        L.reading = false;
        hotkeys(true); /* as long_end and the save dialog expect them */
    }
    L.auto_on = false;
    L.auto_paused = true;
    KillTimer(L.bar, TIMER_GRAB);
    KillTimer(L.bar, TIMER_AUTO);
    HWND daemon = *(HWND *)(O + OV_DAEMON);
    bool done; /* false: the dialog was cancelled, or the pin or the copy failed */
    CaptureCopy copied = COPY_NO_OUTPUT;
    if (button == BT_SAVE) {
        WCHAR path[MAX_PATH * 2];
        unsigned mine = begun;
        L.saving = true;
        long_show(SW_HIDE);
        hotkeys(false); /* Enter and Esc are the dialog's now */
        done = save_dialog(path, COUNTOF(path), (L.rc.left + L.rc.right) / 2, (L.rc.top + L.rc.bottom) / 2);
        if (!L.on || mine != begun)
            return; /* ended while the dialog was open, maybe by a capture that began another */
        if (done) {
            done = capture_saved(path, L.canvas, L.w, L.w, L.rows);
            if (!done) {
                MessageBoxW(NULL, T(OV_SAVE_FAILED), L"sniplite", MB_OK | MB_ICONWARNING | MB_TOPMOST);
                if (!L.on || mine != begun)
                    return;
            }
        }
        L.saving = false;
    } else if (button == BT_EDIT) {
        done = image_edit_begin(L.canvas, L.w, L.rows, NULL, MonitorFromRect(&L.rc, MONITOR_DEFAULTTONEAREST));
    } else if (button == BT_PIN) {
        Img im;
        done = img_create(&im, L.w, L.rows);
        if (done) {
            memcpy(im.px, L.canvas, (size_t)L.w * L.rows * 4);
            done = capture_pin(&im, 0, 0, true);
        }
    } else {
        copied = capture_copy(daemon, L.canvas, L.w, L.w, L.rows);
        done = copied != COPY_NO_OUTPUT;
    }
    if (!done) {
        if (button == BT_SAVE) {
            long_show(SW_SHOWNOACTIVATE);
            hotkeys(true);
        } else {
            MessageBeep(MB_ICONWARNING);
        }
        L.quiet = 0;
        SetTimer(L.bar, TIMER_GRAB, TICK_MS, NULL);
        return;
    }
    if (button == BT_SAVE || button == BT_EDIT || copied == COPY_EXPLICIT) {
        long_end(button == BT_EDIT);
        return;
    }
    /* the end comes before also_save, so the canvas outlives it */
    uint32_t *canvas = L.canvas;
    int w = L.w, h = L.rows, x = (L.rc.left + L.rc.right) / 2, y = (L.rc.top + L.rc.bottom) / 2;
    uint32_t *reserve = L.pixel_reserve;
    L.pixel_reserve = NULL;
    long_end(false);
    also_save(canvas, w, h, x, y);
    VirtualFree(reserve, 0, MEM_RELEASE);
}

/* The overlay's top-to-bottom window list was captured before it took the focus. */
static void select_auto_target(POINT point)
{
    typedef struct { HWND hwnd; RECT bounds; } CaptureWindow;
    _Static_assert(sizeof(CaptureWindow) == WIN_BYTES && offsetof(CaptureWindow, bounds) == WIN_RC, "capture window layout");
    const CaptureWindow *windows = *(const CaptureWindow **)(O + OV_WIN);
    int count = *(const int *)(O + OV_NWIN);
    for (int i = 0; i < count; ++i) {
        if (!PtInRect(&windows[i].bounds, point))
            continue;
        DWORD pid = 0;
        HWND candidate = windows[i].hwnd;
        if (GetWindowThreadProcessId(candidate, &pid) && pid != GetCurrentProcessId()) {
            L.target = candidate;
            L.target_pid = pid;
        }
        break;
    }
}

/* Called by the capture, which closes when the new controls are ready. */
bool long_begin(void)
{
    long_end(false);
    begun++;
    const Shot *sh = (const Shot *)(O + OV_SHOT);
    const RECT *sel = (const RECT *)(O + OV_SEL);
    RECT rc = {sh->vx + sel->left, sh->vy + sel->top, sh->vx + sel->right, sh->vy + sel->bottom};
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 32 || h < 32)
        return false;
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
    L.rc = rc, L.s = dpi_scale_at(mid);
    L.save = scroll_save_binding();
    L.hover = L.down = -1;
    L.on = true;
    select_auto_target(mid);
    L.auto_on = L.target != NULL;
    L.auto_manual = !L.auto_on;
    if (!stitch_start(w, h)) {
        long_end(false);
        return false;
    }

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = long_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.lpszClassName = LONG_CLASS;
    RegisterClassW(&wc);
    const RECT *mon = &mi.rcMonitor;
    int t = MAXI(px(2), 2), gap = t + px(6);

    /* the frame: a ring just outside the region */
    L.frame = make(WS_EX_LAYERED | WS_EX_TRANSPARENT, rc.left - t, rc.top - t, w + 2 * t, h + 2 * t);
    if (L.frame) {
        HRGN ring = CreateRectRgn(0, 0, w + 2 * t, h + 2 * t), hole = CreateRectRgn(t, t, t + w, t + h);
        if (!ring || !hole || CombineRgn(ring, ring, hole, RGN_DIFF) == ERROR ||
            !SetWindowRgn(L.frame, ring, FALSE)) {
            DeleteObject(ring);
            DestroyWindow(L.frame);
            L.frame = NULL;
        }
        DeleteObject(hole);
    }
    /* the strip with the long picture: right of the region, else left of it, else none */
    int tw = CLAMPI(w / 5, px(90), px(180)), vx = rc.right + gap;
    if (vx + tw > mon->right)
        vx = rc.left - gap - tw;
    if (vx >= mon->left && tw < w) {
        L.tw = tw;
        L.tcap = MINI(h, (int)((int64_t)L.max_rows * tw / w) + 1);
        L.thumb_tags = mem_alloc((size_t)L.tcap * sizeof(int));
        if (L.thumb_tags)
            for (int i = 0; i < L.tcap; ++i)
                L.thumb_tags[i] = INT_MIN;
        L.thumb = mem_alloc((size_t)L.tcap * tw * 4);
        L.view = L.thumb && L.thumb_tags ? make(WS_EX_LAYERED | WS_EX_TRANSPARENT, vx, rc.top, tw, h) : NULL;
        if (!L.view)
            L.tw = 0;
    }
    /* The bar fits the monitor's work area, including when its buttons wrap. */
    int bw, bh;
    RECT work = mi.rcWork;
    if (!bar_layout(work, ocr_there != 0, &bw, &bh)) {
        long_end(false);
        return false;
    }
    int bx = CLAMPI(rc.right - bw, work.left, work.right - bw), by = rc.bottom + gap;
    if (by + bh > work.bottom)
        by = rc.top - gap - bh >= work.top ? rc.top - gap - bh : rc.bottom - bh - px(6);
    by = CLAMPI(by, work.top, work.bottom - bh);
    L.bar = make(0, bx, by, bw, bh);
    if (!L.bar || !img_create(&L.barimg, bw, bh)) {
        long_end(false);
        return false;
    }
    if (!SetTimer(L.bar, TIMER_GRAB, 150, NULL)) {
        long_end(false);
        return false;
    }
    int round = 2; /* DWMWCP_ROUND, Windows 11; ignored before */
    DwmSetWindowAttribute(L.bar, 33, &round, sizeof round);
    hotkeys(true);
    if (L.auto_on && !SetTimer(L.bar, TIMER_AUTO, 800, NULL)) {
        L.auto_on = false;
        L.auto_manual = true;
    }
    long_show(SW_SHOWNOACTIVATE);
    capture_note(END_LONG, NULL, true);
    return true;
}
