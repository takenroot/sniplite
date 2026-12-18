/* The same row layout serves every page. Children and their input state survive
 * navigation. Coordinates in this file are 96-DPI units apart from measured text. */
enum {
    P_HEADING = 3500,
    P_GESTURE = 3700,
    P_LABEL = 3800,
    P_GLOBAL_LABEL = 3900,
    P_SAVE_LABEL = 3930,
    P_FORMAT_LABEL = 3940, P_FPS_LABEL
};
enum { ROW_TITLE, ROW_HEAD, ROW_TEXT, ROW_ACTION, ROW_CHECK, ROW_RADIO, ROW_EDIT, ROW_COMBO, ROW_KEY, ROW_PROGRESS };
_Static_assert(P_GLOBAL_LABEL + HK_COUNT < P_SAVE_LABEL, "global shortcut label IDs");
static const int global_labels[HK_COUNT] = {
    [HK_CAPTURE] = S_H_CAPTURE, [HK_COPY] = S_H_COPY,    [HK_QUICK] = S_H_QUICK,   [HK_PIN] = S_H_PIN,
    [HK_TOGGLE] = S_H_TOGGLE,   [HK_PICK] = S_H_PICK,    [HK_RECORD] = S_H_RECORD, [HK_OCR] = S_H_OCR,
    [HK_OCRCOPY] = S_H_OCRCOPY, [HK_WINDOW] = S_H_WINDOW, [HK_LONG] = S_H_LONG};
static const int builtin_labels[] = {
#define B(action, key, mod, vk, label) S_##label,
#include "bindings.def"
#undef B
};
typedef struct {
    HWND page;
    int x, y, w, gap, serial;
    bool create;
    HDC measure_dc;
} Flow;
static HWND widget(Flow *f, int id, int kind, const WCHAR *text, int x, int y, int width, int height)
{
    HWND h = GetDlgItem(f->page, id);
    bool fresh = !h && f->create;
    int outer_height = height + (kind == ROW_COMBO ? dip(f->page, 220) : 0);
    if (fresh) {
        const WCHAR *cls = L"Static";
        DWORD flags = WS_CHILD | WS_VISIBLE;
        switch (kind) {
        case ROW_ACTION:
        case ROW_CHECK:
        case ROW_RADIO:
            cls = L"Button";
            flags |= WS_TABSTOP | (kind == ROW_ACTION  ? BS_OWNERDRAW
                                   : kind == ROW_RADIO ? BS_AUTORADIOBUTTON
                                                       : BS_AUTOCHECKBOX);
            break;
        case ROW_EDIT:
            cls = L"Edit";
            flags |= WS_TABSTOP | ES_AUTOHSCROLL;
            break;
        case ROW_COMBO:
            cls = L"ComboBox";
            flags |= WS_TABSTOP | WS_CLIPCHILDREN | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL;
            break;
        case ROW_KEY:
            cls = L"sniplite.hotkey";
            flags |= WS_TABSTOP;
            break;
        case ROW_PROGRESS:
            cls = PROGRESS_CLASSW;
            break;
        default:
            flags |= SS_NOPREFIX;
            if (id == IDC_INI_PATH || id == IDC_SAVE_LABEL)
                flags |= SS_PATHELLIPSIS | SS_NOTIFY;
            break;
        }
        h = CreateWindowExW(0, cls, text, flags, x, y, MAXI(1, width), outer_height, f->page, (HMENU)(INT_PTR)id,
                            S.inst, NULL);
        if (h && S.subclass) {
            S.subclass(h, scroll_control, 1, kind != ROW_COMBO && kind != ROW_PROGRESS);
            if (kind == ROW_COMBO) {
                S.subclass(h, pref_combo_proc, 3, 0);
                HWND cover = CreateWindowW(L"Static", NULL, WS_CHILD | WS_VISIBLE | WS_DISABLED,
                                           0, 0, 0, 0, h, (HMENU)PREF_COMBO_COVER, S.inst, NULL);
                if (cover) {
                    if (S.subclass(cover, combo_cover_proc, 4, 0))
                        fit_combo_cover(h, cover);
                    else
                        DestroyWindow(cover);
                }
            }
            if (kind == ROW_CHECK || kind == ROW_RADIO || kind == ROW_ACTION)
                S.subclass(h, pref_button_proc, 2, 0);
        }
        if (kind == ROW_EDIT)
            SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(dip(h, 6), dip(h, 6)));
        if (kind == ROW_EDIT)
            SendMessageW(h, EM_SETLIMITTEXT, id == PREF_APPS_EDIT ? 255 : MAX_PATH - 1, 0);
    }
    if (!h)
        return NULL;
    SendMessageW(h, WM_SETFONT,
                 (WPARAM)(kind == ROW_TITLE  ? style.title
                          : kind == ROW_HEAD ? style.heading
                                             : style.body),
                 FALSE);
    if (kind == ROW_COMBO) {
        SendMessageW(h, CB_SETITEMHEIGHT, 0, dip(h, 26));
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, MAXI(dip(h, 22), height - 6));
    }
    if (!fresh)
        SetWindowPos(h, NULL, x, y, MAXI(1, width), outer_height, SWP_NOZORDER | SWP_NOACTIVATE);
    return h;
}
static int measured(Flow *f, const WCHAR *text, int width, HFONT font)
{
    if (!text || !*text)
        return dip(f->page, 19);
    HDC dc = f->measure_dc ? f->measure_dc : GetDC(f->page);
    HGDIOBJ old = SelectObject(dc, font);
    RECT r = {0, 0, MAXI(1, width), 0};
    DrawTextW(dc, text, -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    if (!f->measure_dc)
        ReleaseDC(f->page, dc);
    return r.bottom;
}
static void full(Flow *f, int id, int kind, const WCHAR *text, int minheight)
{
    HWND p = f->page;
    if (!id)
        id = P_HEADING + f->serial++;
    int inside = kind == ROW_RADIO || kind == ROW_CHECK ? button_text_inset(p, true)
               : kind == ROW_ACTION ? button_text_inset(p, false) : 0;
    int height = MAXI(dip(p, minheight),
                      measured(f, text, f->w - inside, kind == ROW_TITLE ? style.title : style.body) + dip(p, 3));
    int span = kind == ROW_ACTION ? MINI(f->w, dip(p, 230)) : f->w;
    if (kind == ROW_ACTION)
        height = MAXI(height, measured(f, text, span - inside, style.body) + dip(p, 8));
    widget(f, id, kind, text, f->x, f->y, span, height);
    f->y += height + f->gap;
}
static void head(Flow *f, const WCHAR *text)
{
    f->y += dip(f->page, 12);
    full(f, 0, ROW_HEAD, text, 22);
}
static int text_width(Flow *f, const WCHAR *text, HFONT font)
{
    SIZE extent = {0};
    HGDIOBJ old = SelectObject(f->measure_dc, font);
    bool ok = GetTextExtentPoint32W(f->measure_dc, text, lstrlenW(text), &extent);
    SelectObject(f->measure_dc, old);
    return ok ? extent.cx : f->w;
}

/* Measure the same localized label and font we paint. Keep a separate hit
 * target for the icon so requesting help cannot toggle the setting. */
static void full_help(Flow *f, int id, int kind, const WCHAR *label, int height, int hint)
{
    HWND p = f->page;
    HFONT font = kind == ROW_HEAD ? style.heading : style.body;
    int side = dip(p, 24), inset = kind == ROW_CHECK ? button_text_inset(p, true) : 0;
    int gap = kind == ROW_CHECK ? 0 : dip(p, 2);
    int width = MAXI(1, MINI(text_width(f, label, font) + inset + 1, f->w - side - gap));
    int lines = measured(f, label, MAXI(1, width - inset), font);
    int row = MAXI(dip(p, height), lines + dip(p, 4));
    int box = kind == ROW_CHECK ? row : lines + 1;
    widget(f, id ? id : P_HEADING + f->serial++, kind, label, f->x, f->y + (row - box) / 2, width, box);
    widget(f, PREF_HELP + hint, ROW_ACTION, g_tr[hint], f->x + width + gap, f->y + (row - side) / 2, side, side);
    f->y += row + f->gap;
}
static void head_help(Flow *f, const WCHAR *label, int hint)
{
    f->y += dip(f->page, 12);
    full_help(f, 0, ROW_HEAD, label, 26, hint);
}
/* Labels and controls use one grid. Long translations can wrap without
 * pushing a shortcut's value onto a different row. */
static void pair_row(Flow *f, int label, int label_kind, const WCHAR *text, int id, int kind, const WCHAR *value)
{
    HWND p = f->page;
    int gap = dip(p, 12), split = MINI(f->w * 46 / 100, dip(p, 230));
    int inset = label_kind == ROW_CHECK ? button_text_inset(p, true) : 0;
    int h = MAXI(dip(p, 31), measured(f, text, MAXI(1, split - gap - inset), style.body) + dip(p, 6));
    int field = MINI(f->w - split, dip(p, kind == ROW_KEY ? 220 : 370));
    widget(f, label, label_kind, text, f->x, f->y + (label_kind == ROW_TEXT ? dip(p, 4) : 0), split - gap, h);
    widget(f, id, kind, value, f->x + split, f->y, field, h);
    f->y += h + f->gap;
}
static void pair(Flow *f, int label, const WCHAR *text, int id, int kind, const WCHAR *value)
{
    pair_row(f, label, ROW_TEXT, text, id, kind, value);
}
static int action_width(Flow *f, const WCHAR *label)
{
    return MAXI(dip(f->page, 64), text_width(f, label, style.body) + dip(f->page, 22));
}
static void path_row(Flow *f, int label, const WCHAR *caption, int field, int apply, int browse)
{
    HWND p = f->page;
    int x = f->x, w = f->w, g = dip(p, 7), h = dip(p, 30);
    int a = action_width(f, T(P_APPLY)), b = action_width(f, T(C_CHANGE));
    if (caption) {
        int label_width = action_width(f, caption) - dip(p, 22);
        if (w >= label_width + a + b + 3 * g + dip(p, 106)) {
            widget(f, label, ROW_TEXT, caption, x, f->y + dip(p, 4), label_width, h);
            x += label_width + g;
            w -= label_width + g;
        } else
            full(f, label, ROW_TEXT, caption, 22);
    }
    bool stacked = w < a + b + 2 * g + dip(p, 100);
    int input = stacked ? w : w - a - b - 2 * g;
    widget(f, field, ROW_EDIT, NULL, x, f->y + dip(p, 3), input, h - dip(p, 5));
    if (stacked)
        f->y += h + f->gap;
    else
        x += input + g;
    widget(f, apply, ROW_ACTION, T(P_APPLY), x, f->y, a, h);
    widget(f, browse, ROW_ACTION, T(C_CHANGE), x + a + g, f->y, b, h);
    f->y += h + f->gap;
}
static void action_pair(Flow *f, int first, const WCHAR *one, int second, const WCHAR *two)
{
    int a = action_width(f, one), b = action_width(f, two), gap = dip(f->page, 8), h = dip(f->page, 31);
    if (a + b + gap > f->w) {
        full(f, first, ROW_ACTION, one, 30);
        full(f, second, ROW_ACTION, two, 30);
        return;
    }
    widget(f, first, ROW_ACTION, one, f->x, f->y, a, h);
    widget(f, second, ROW_ACTION, two, f->x + a + gap, f->y, b, h);
    f->y += h + f->gap;
}
static void choices(Flow *f, int first, const WCHAR *left, int second, const WCHAR *right)
{
    int a = action_width(f, left) + dip(f->page, 30), b = action_width(f, right) + dip(f->page, 30);
    int gap = dip(f->page, 10), h = dip(f->page, 32);
    if (a + b + gap > f->w) {
        full(f, first, ROW_RADIO, left, 32);
        full(f, second, ROW_RADIO, right, 32);
        return;
    }
    widget(f, first, ROW_RADIO, left, f->x, f->y, a, h);
    widget(f, second, ROW_RADIO, right, f->x + a + gap, f->y, b, h);
    f->y += h + f->gap;
}
static int compose_page(int which, int width, bool create)
{
    HWND p = S.page[which];
    int pad = dip(p, width < dip(p, 370) ? 14 : 26);
    Flow flow = {p, pad, dip(p, 18), MAXI(1, MINI(width - 2 * pad, dip(p, 810))), dip(p, 5), 0, create, GetDC(p)},
         *f = &flow;
    full(f, PREF_TITLE, ROW_TITLE, g_tr[kTabLabels[which]], 36);
    switch (which) {
    case PG_GENERAL:
        head(f, T(P_INTERFACE));
        pair(f, IDC_LANG_LABEL, T(G_LANG), IDC_LANG, ROW_COMBO, NULL);
        pair(f, IDC_THEME_LABEL, T(G_THEME), IDC_THEME, ROW_COMBO, NULL);
        head(f, T(G_STARTUP_GROUP));
        full_help(f, IDC_TRAY, ROW_CHECK, T(G_TRAY), 32, S_G_TRAY_HIDDEN);
        full(f, IDC_AUTOSTART, ROW_CHECK, T(G_AUTOSTART), 32);
        full_help(f, IDC_OPEN_CAPTURE, ROW_CHECK, T(G_OPEN_CAPTURE), 32, S_G_OPEN_CAPTURE_NOTE);
        head_help(f, T(G_INI_GROUP), S_P_CONFIG_LOCATION);
        {
            int button = action_width(f, T(C_CHANGE)), h = dip(p, 30);
            widget(f, IDC_INI_PATH, ROW_TEXT, S.ini_path, f->x, f->y + dip(p, 5), f->w - button - f->gap, h);
            widget(f, PREF_CONFIG_DIR, ROW_ACTION, T(C_CHANGE), f->x + f->w - button, f->y, button, h);
            f->y += h + f->gap;
        }
        action_pair(f, IDC_OPEN_DIR, T(G_OPEN_DIR), IDC_OPEN_INI, T(G_OPEN_INI));
        break;
    case PG_CAPTURE:
        path_row(f, P_SAVE_LABEL, T(C_SAVE_DIR), IDC_SAVE_DIR, PREF_SCREEN_APPLY, IDC_SAVE_PICK);
        full(f, IDC_ALSO_SAVE, ROW_CHECK, T(C_ALSO_SAVE), 32);
        head(f, T(C_FILES_GROUP));
        pair(f, IDC_NAME_LABEL, T(C_NAME), IDC_NAME, ROW_COMBO, NULL);
        pair_row(f, IDC_APP_NAME, ROW_CHECK, T(C_APP_NAME), IDC_APP_TITLE, ROW_COMBO, NULL);
        head(f, T(TAB_CAPTURE));
        pair(f, IDC_EXIT_ASK_LABEL, T(C_EXIT_ASK), IDC_EXIT_ASK, ROW_COMBO, NULL);
        pair(f, IDC_DETECT_LABEL, T(C_DETECT), IDC_DETECT, ROW_COMBO, NULL);
        full(f, PREF_ROTATE, ROW_CHECK, T(P_ROTATE), 32);
        full(f, PREF_REMEMBER_TOOLS, ROW_CHECK, T(P_REMEMBER_TOOLS), 32);
        head_help(f, T(C_MODE), S_P_MODE_HINT);
        choices(f, IDC_DXGI, T(C_DXGI), IDC_GDI, T(C_GDI));
        break;
    case PG_PIN:
        full(f, IDC_PIN_TOP, ROW_CHECK, T(G_PIN_TOP), 34);
        full(f, IDC_PIN_TEXT, ROW_CHECK, T(G_PIN_TEXT), 34);
        break;
    case PG_RECORD:
        head(f, T(C_REC_DIR));
        full(f, PREF_FOLLOW, ROW_RADIO, T(P_FOLLOW), 32);
        full(f, IDC_SAVE_LABEL, ROW_TEXT, S.shared_path, 24);
        full(f, PREF_CUSTOM, ROW_RADIO, T(P_CUSTOM), 32);
        int before = f->y;
        path_row(f, 0, NULL, IDC_REC_DIR, PREF_REC_APPLY, IDC_REC_PICK);
        if (!S.custom)
            f->y = before;
        pair(f, P_FORMAT_LABEL, T(P_RECORD_FORMAT), PREF_REC_FORMAT, ROW_COMBO, NULL);
        pair(f, P_FPS_LABEL, T(P_FPS), PREF_FPS, ROW_COMBO, NULL);
        {
            int qy = f->y;
            pair(f, PREF_QUALITY_LABEL, T(P_QUALITY), PREF_QUALITY, ROW_COMBO, NULL);
            if (S.cfg.rec_format == REC_FORMAT_GIF)
                f->y = qy;
        }
        {
            int top = f->y, gap = dip(p, 7), button = action_width(f, T(P_APPLY));
            int split = MINI(f->w * 46 / 100, dip(p, 230)), h = dip(p, 31);
            widget(f, PREF_RATE_LABEL, ROW_TEXT, T(P_RATE), f->x, top + dip(p, 4), split - gap, h);
            widget(f, PREF_RATE, ROW_EDIT, NULL, f->x + split, top + dip(p, 3), f->w - split - button - gap, h - dip(p, 5));
            widget(f, PREF_RATE_APPLY, ROW_ACTION, T(P_APPLY), f->x + f->w - button, top, button, h);
            if (S.cfg.rec_format != REC_FORMAT_GIF && S.cfg.recording.quality == REC_QUALITY_CUSTOM)
                f->y += h + f->gap;
        }
        full(f, PREF_REC_BORDER, ROW_CHECK, T(P_REC_BORDER), 32);
        head(f, T(SC_GIF));
        pair(f, P_FPS_LABEL, T(P_FPS), PREF_GIF_FPS, ROW_COMBO, NULL);
        pair(f, PREF_QUALITY_LABEL, T(P_PALETTE), PREF_GIF_COLOURS, ROW_COMBO, NULL);
        full(f, PREF_REC_CURSOR, ROW_CHECK, T(P_REC_CURSOR), 32);
        full(f, PREF_REC_CLICKS, ROW_CHECK, T(P_REC_CLICKS), 32);
        full(f, PREF_REC_TRAIL, ROW_CHECK, T(P_REC_TRAIL), 32);
        full(f, PREF_RECORD_KEYS, ROW_ACTION, T(P_RECORD_KEYS), 32);
        break;
    case PG_PICKER:
        head_help(f, T(P_FORMAT), S_P_PICK_HINT);
        choices(f, PREF_PICK_FMT, L"HEX   #3A4651", PREF_PICK_FMT + 60, L"RGB   58, 70, 81");
        full(f, PREF_LIVE, ROW_CHECK, T(P_PICK_LIVE), 32);
        full(f, PREF_PICK_KEYS, ROW_ACTION, T(P_PICK_KEYS), 32);
        break;
    case PG_HOTKEYS:
        head_help(f, T(P_GLOBAL), S_H_HINT);
        for (int i = 1; i < HK_COUNT; i++)
            pair(f, P_GLOBAL_LABEL + i, g_tr[global_labels[i]], IDC_HK_FIELD1 + i - 1, ROW_KEY, NULL);
        head_help(f, T(P_BUILTIN), S_P_BUILTIN_HINT);
        for (int i = 0; i < BK_COUNT; i++) {
            WCHAR label[128];
            lstrcpynW(label, g_tr[builtin_labels[i]], COUNTOF(label));
            WCHAR *cut = wcsstr(label, L"  ");
            if (cut)
                *cut = 0;
            pair(f, P_LABEL + i, label, PREF_BIND + i, ROW_KEY, NULL);
        }
        full(f, IDC_HK_FULLSCREEN, ROW_CHECK, T(H_FULLSCREEN), 32);
        head_help(f, T(H_APPS), S_P_APPS_HINT);
        full(f, PREF_APPS_EDIT, ROW_EDIT, NULL, 30);
        full(f, PREF_APPS_APPLY, ROW_ACTION, T(P_APPLY), 30);
        head(f, T(P_GESTURES));
        for (int i = 0; i < COUNTOF(gestures); i++) {
            const Gesture *row = &gestures[i];
            pair(f, P_GESTURE + i, g_tr[row->action], P_GESTURE + 40 + i, ROW_TEXT,
                 row->translated_keys ? g_tr[row->translated_keys] : row->keys);
        }
        break;
    case PG_OCR:
        full_help(f, IDC_O_STATE, ROW_TEXT, S.ocr_state, 28, SNIPLITE_PORTABLE ? S_P_OCR_PORTABLE : S_O_HINT);
        if (SNIPLITE_PORTABLE) {
            break;
        }
        action_pair(f, IDC_O_INSTALL, T(O_INSTALL_BTN), IDC_O_REMOVE, T(O_REMOVE_BTN));
        full(f, IDC_O_BAR, ROW_PROGRESS, NULL, 12);
        full(f, IDC_O_STATUS, ROW_TEXT, NULL, 30);
        break;
    case PG_UPDATE: {
        WCHAR version[128];
        wsprintfW(version, T(U_VERSION), SNIPLITE_VERSION);
        full_help(f, IDC_U_VERSION, ROW_TEXT, version, 28, SNIPLITE_PORTABLE ? S_P_UPDATE_PORTABLE : S_U_HINT);
        if (SNIPLITE_PORTABLE) {
            break;
        }
        action_pair(f, IDC_U_CHECK, T(U_CHECK_BTN), IDC_U_INSTALL, T(U_INSTALL_BTN));
        full(f, IDC_U_STATUS, ROW_TEXT, NULL, 44);
        full(f, IDC_U_AUTO, ROW_CHECK, T(U_AUTO), 32);
        break;
    }
    case PG_ABOUT:
        full_help(f, IDC_VERSION, ROW_TEXT,
                  SNIPLITE_PORTABLE ? L"sniplite " SNIPLITE_VERSION L" portable" : L"sniplite " SNIPLITE_VERSION,
                  30, S_P_AUTHORS);
        full(f, IDC_TAGLINE, ROW_TEXT, T(TAGLINE), 25);
        full(f, IDC_LICENSE, ROW_TEXT, T(A_LICENSE), 25);
        full(f, IDC_PROJECT, ROW_ACTION, T(P_GITHUB), 32);
        break;
    }
    if (which != PG_ABOUT && which != PG_OCR && !(which == PG_UPDATE && SNIPLITE_PORTABLE)) {
        f->y += dip(p, 18);
        full(f, IDC_DEFAULTS, ROW_ACTION, T(DEFAULTS), 30);
    }
    if (f->measure_dc)
        ReleaseDC(p, f->measure_dc);
    return f->y + pad;
}
