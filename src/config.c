/* Settings file and hotkey names. Without sniplite.ini everything uses the defaults. */
#include "config.h"
#include "ini.h"
#include "ov_layout.inc"
#include "lang.h"

static const struct {
    const WCHAR *name;
    UINT vk;
} kKeys[] = {
    {L"PrtSc", VK_SNAPSHOT}, {L"PrintScreen", VK_SNAPSHOT}, {L"Print", VK_SNAPSHOT}, {L"Insert", VK_INSERT},
    {L"Ins", VK_INSERT},     {L"Delete", VK_DELETE},       {L"Del", VK_DELETE},     {L"Home", VK_HOME},
    {L"End", VK_END},        {L"PgUp", VK_PRIOR},          {L"PageUp", VK_PRIOR},   {L"PgDn", VK_NEXT},
    {L"PageDown", VK_NEXT},  {L"Pause", VK_PAUSE},         {L"ScrollLock", VK_SCROLL}, {L"Space", VK_SPACE},
    {L"Tab", VK_TAB},        {L"`", VK_OEM_3},             {L"Up", VK_UP},          {L"Down", VK_DOWN},
    {L"Left", VK_LEFT},      {L"Right", VK_RIGHT},
};

bool hotkey_parse(const WCHAR *s, UINT *mod, UINT *vk)
{
    *mod = *vk = 0;
    if (!*s || arg_eq(s, L"none") || arg_eq(s, L"off"))
        return true;
    WCHAR buf[64];
    lstrcpynW(buf, s, COUNTOF(buf));
    for (WCHAR *tok = buf, *next; tok; tok = next) {
        next = wcschr(tok, L'+');
        if (next)
            *next++ = 0;
        if (!*tok)
            return false;
        if (arg_eq(tok, L"ctrl") || arg_eq(tok, L"control"))
            *mod |= MOD_CONTROL;
        else if (arg_eq(tok, L"alt"))
            *mod |= MOD_ALT;
        else if (arg_eq(tok, L"shift"))
            *mod |= MOD_SHIFT;
        else if (arg_eq(tok, L"win"))
            *mod |= MOD_WIN;
        else if (*vk)
            return false; /* two keys */
        else if (!tok[1] && ((tok[0] >= L'a' && tok[0] <= L'z') || (tok[0] >= L'A' && tok[0] <= L'Z') ||
                             (tok[0] >= L'0' && tok[0] <= L'9')))
            *vk = (UINT)(tok[0] >= L'a' ? tok[0] - 32 : tok[0]);
        else if ((tok[0] == L'f' || tok[0] == L'F') && tok[1] >= L'1' && tok[1] <= L'9') {
            int n = 0;
            for (WCHAR *p = tok + 1; *p; p++) {
                if (*p < L'0' || *p > L'9')
                    return false;
                n = n * 10 + (*p - L'0');
                if (n > 24)
                    return false;
            }
            if (n < 1 || n > 24)
                return false;
            *vk = VK_F1 + (UINT)n - 1;
        } else if ((tok[0] == L'n' || tok[0] == L'N') && !wcsncmp(tok + 1, L"um", 2) && tok[3] >= L'0' &&
                   tok[3] <= L'9' && !tok[4]) {
            *vk = VK_NUMPAD0 + (UINT)(tok[3] - L'0');
        } else {
            for (int i = 0; i < COUNTOF(kKeys) && !*vk; i++)
                if (arg_eq(tok, kKeys[i].name))
                    *vk = kKeys[i].vk;
            if (!*vk)
                return false;
        }
    }
    return *vk != 0;
}

void hotkey_format(UINT mod, UINT vk, WCHAR *out)
{
    out[0] = 0;
    if (!vk) {
        lstrcpyW(out, L"none");
        return;
    }
    if (mod & MOD_WIN) lstrcatW(out, L"Win+"); /* first, as Windows writes its own keys (Win+Shift+S) */
    if (mod & MOD_CONTROL) lstrcatW(out, L"Ctrl+");
    if (mod & MOD_ALT) lstrcatW(out, L"Alt+");
    if (mod & MOD_SHIFT) lstrcatW(out, L"Shift+");
    WCHAR k[16] = {0};
    if (vk >= VK_F1 && vk <= VK_F24)
        wsprintfW(k, L"F%u", vk - VK_F1 + 1);
    else if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
        k[0] = (WCHAR)vk;
    else if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9)
        wsprintfW(k, L"Num%u", vk - VK_NUMPAD0);
    else
        for (int i = 0; i < COUNTOF(kKeys); i++)
            if (kKeys[i].vk == vk) {
                lstrcpyW(k, kKeys[i].name);
                break;
            }
    lstrcatW(out, k);
}

const Binding builtin_defaults[BK_COUNT] = {
#define B(action, key, mod, vk, label) {mod, vk},
#include "bindings.def"
#undef B
};
static const WCHAR *const builtin_keys[BK_COUNT] = {
#define B(action, key, mod, vk, label) L"bind_" L##key,
#include "bindings.def"
#undef B
};

/* The capture editor owns navigation, mouse gestures and text input. Keep the
 * editable commands out of those input paths and reserved Windows shortcuts. */
bool binding_allowed(UINT mod, UINT vk)
{
    if (!vk)
        return mod == 0;
    if (mod & ~(MOD_SHIFT | MOD_CONTROL | MOD_ALT))
        return false;
    if (vk == VK_F10 || (vk == VK_F4 && (mod & MOD_ALT)))
        return false;
    if (vk >= VK_F1 && vk <= VK_F24)
        return true;
    if (!mod)
        return vk >= 'A' && vk <= 'Z' && vk != 'W' && vk != 'A' && vk != 'S' && vk != 'D';
    return (mod & (MOD_CONTROL | MOD_ALT)) && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'));
}

const int rec_frame_rates[] = {10, 15, 24, 25, 30, 50, 60};

int rec_fps_count(int format)
{
    /* GIF delays are whole centiseconds and the writer uses at least two per frame. */
    return COUNTOF(rec_frame_rates) - (format == REC_FORMAT_GIF);
}

int rec_fps_for_format(int format, int fps)
{
    int maximum = rec_frame_rates[rec_fps_count(format) - 1];
    return CLAMPI(fps, 5, maximum);
}

int rec_fps_index(int fps)
{
    for (int i = 0; i < COUNTOF(rec_frame_rates); i++)
        if (rec_frame_rates[i] == fps)
            return i;
    return -1;
}

/* Both the editable INI and the bitrate field accept whole kilobits per second. */
static bool decimal_value(const WCHAR *text, int limit, int *value)
{
    int n = 0;
    if (!*text)
        return false;
    for (; *text; text++) {
        if (*text < L'0' || *text > L'9')
            return false;
        n = n * 10 + (*text - L'0');
        if (n > limit)
            return false;
    }
    *value = n;
    return true;
}

bool rec_parse_kbps(const WCHAR *text, int *value)
{
    int n;
    if (!decimal_value(text, REC_MAX_KBPS, &n) || n < REC_MIN_KBPS)
        return false;
    *value = n;
    return true;
}

static const uint32_t default_palette[] = {OV_DEFAULT_COLORS};
static const WCHAR *const swatch_keys[] = {
    L"swatch_1", L"swatch_2", L"swatch_3", L"swatch_4", L"swatch_5", L"swatch_6", L"swatch_7", L"swatch_8"
};
_Static_assert(COUNTOF(swatch_keys) == COUNTOF(default_palette) &&
               sizeof default_palette == sizeof(((Config *)0)->palette), "palette size");

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    memcpy(c->palette, default_palette, sizeof default_palette);
    hotkey_parse(L"F1", &c->mod[HK_CAPTURE], &c->vk[HK_CAPTURE]);
    hotkey_parse(L"Shift+F1", &c->mod[HK_QUICK], &c->vk[HK_QUICK]);
    hotkey_parse(L"F3", &c->mod[HK_PIN], &c->vk[HK_PIN]);
    hotkey_parse(L"Shift+F3", &c->mod[HK_TOGGLE], &c->vk[HK_TOGGLE]);
    hotkey_parse(L"F4", &c->mod[HK_OCR], &c->vk[HK_OCR]);
    hotkey_parse(L"Shift+F4", &c->mod[HK_OCRCOPY], &c->vk[HK_OCRCOPY]);
    memcpy(c->builtin, builtin_defaults, sizeof c->builtin);
    c->tray = true;
    c->pin_top = true;
    c->pin_text = true;
    c->rotate = true;
    c->remember_tools = true;
    c->toolbar[TOOL_TEXT_SHADOW] = 1;
    c->auto_update = true;
    c->exit_ask = true;
    c->color_hex = true;
    c->recording = (RecOptions){30, REC_QUALITY_AUTO, 8000};
    c->rec_border = true;
    c->rec_cursor = true;
    c->rec_click_fx = true;
    c->rec_trail = true;
    c->rec_countdown = 3;
    c->rec_audio = REC_AUD_OFF;
    c->fps = 1; /* 15 frames a second */
    c->colours = 0; /* 256 colours */
}

void config_path(WCHAR *out, int cap) { ini_path(out, cap); }

static const WCHAR *kHkKeys[HK_COUNT] = {NULL,           L"hotkey",        L"copy_hotkey",   L"quick_hotkey",
                                         L"pin_hotkey",   L"toggle_hotkey", L"pick_hotkey",   L"record_hotkey",
                                         L"ocr_hotkey",   L"ocr_copy_hotkey", L"window_hotkey", L"long_hotkey"};
static const WCHAR *kThemes[] = {L"auto", L"light", L"dark"}; /* by THEME_* */
static const WCHAR *kDetects[] = {L"controls", L"windows", L"elements"}; /* by DETECT_* */
const int kFps[FPS_COUNT] = {10, 15, 20, 30};
const int kColours[COLOURS_COUNT] = {256, 128, 64};
/* the file names: two or more of y M d H m s in a row stand for that part of the time */
static const WCHAR *kNames[NAME_COUNT] = {L"sniplite_yyyy-MM-dd_HH-mm-ss",   L"sniplite_yyyyMMdd_HHmmss",
                                          L"Screenshot_yyyy-MM-dd_HH-mm-ss", L"Screenshot_yyyyMMdd_HHmmss",
                                          L"yyyy-MM-dd_HH-mm-ss",            L"yyyyMMdd_HHmmss",
                                          L"yyyyMMddHHmmss"};

int name_app(const WCHAR *app, WCHAR *out)
{
    WCHAR *o = out;
    bool gap = false;
    int n = app ? lstrlenW(app) : 0;
    if (n > 4 && !lstrcmpiW(app + n - 4, L".exe"))
        n -= 4;
    for (int i = 0; i < n && o - out < APP_CAP; i++) {
        WCHAR c = app[i];
        if (c < L' ' || wcschr(L"<>:\"/\\|?*", c) || (o == out && c == L'.'))
            continue;
        if (c == L' ' || c == 0xa0 || c == 0x3000 || (c >= 0x2000 && c <= 0x200a)) { /* the spaces of Unicode */
            gap = o > out;
            continue;
        }
        if (gap)
            *o++ = L' ', gap = false;
        if (o - out < APP_CAP)
            *o++ = c;
    }
    if (o - out == APP_CAP && IS_HIGH_SURROGATE(o[-1])) /* half a character */
        o--;
    while (o > out && (o[-1] == L' ' || o[-1] == L'.'))
        o--;
    return (int)(o - out);
}

int name_format(int name, const SYSTEMTIME *t, const WCHAR *app, WCHAR *out)
{
    static const WCHAR letter[] = L"yMdHms";
    static const uint8_t part[] = {0, 1, 3, 4, 5, 6}; /* that WORD of a SYSTEMTIME */
    WCHAR *o = out + name_app(app, out);
    if (o > out)
        *o++ = L'_';
    for (const WCHAR *p = kNames[name]; *p;) {
        const WCHAR *l = wcschr(letter, *p);
        int n = 1;
        while (p[n] == *p)
            n++;
        if (!l || n < 2) {
            *o++ = *p++;
            continue;
        }
        unsigned v = ((const WORD *)t)[part[l - letter]];
        for (int d = n; d--; v /= 10)
            o[d] = (WCHAR)(L'0' + v % 10);
        o += n, p += n;
    }
    *o = 0;
    return (int)(o - out);
}


enum { KEY_BOOL, KEY_WORD_BOOL, KEY_NONZERO, KEY_CHOICE, KEY_TEXT, KEY_FPS, KEY_KBPS, KEY_COUNTDOWN };
typedef struct {
    const WCHAR *name;
    size_t offset;
    int kind, count;
    const WCHAR *const *words;
} ConfigKey;

static const WCHAR *const kRecordingFormats[REC_FORMAT_COUNT] = {L"mp4", L"wmv", L"gif"};
static const WCHAR *const kRecordingQuality[REC_QUALITY_COUNT] = {L"auto", L"small", L"high", L"custom"};
static const WCHAR *const kRecordingAudio[REC_AUD_COUNT] = {L"off", L"system", L"mic", L"both"};
static const WCHAR *kCapture[] = {L"dxgi", L"gdi"};
static const WCHAR *const shape_names[] = {L"rectangle", L"ellipse", L"star"};
static const WCHAR *const stroke_names[] = {L"line", L"arrow"};
static const WCHAR *const brush_names[] = {L"pen", L"marker"};
static const WCHAR *const line_patterns[] = {L"solid", L"dashed", L"dotted"};
static const WCHAR *const arrow_heads[] = {L"tapered", L"uniform"};
static const WCHAR *const toggle_names[] = {L"off", L"on"};
#define WIDEN_(value) L##value
#define WIDEN(value) WIDEN_(value)
#define FLAG(field) {WIDEN(#field), offsetof(Config, field), KEY_BOOL, 0, NULL}
#define CHOICE(field, key, list) {L##key, offsetof(Config, field), KEY_CHOICE, COUNTOF(list), list}
#define DIR(field) {WIDEN(#field), offsetof(Config, field), KEY_TEXT, COUNTOF(((Config *)0)->field), NULL}
static const ConfigKey kSettings[] = {
    FLAG(block_fullscreen),
    DIR(block_apps),
    {L"capture", offsetof(Config, gdi), KEY_WORD_BOOL, COUNTOF(kCapture), kCapture},
    FLAG(tray),
    FLAG(auto_update),
    FLAG(pin_top),
    FLAG(pin_text),
    FLAG(exit_ask),
    FLAG(exit_ask_right),
    CHOICE(rec_format, "rec_format", kRecordingFormats),
    FLAG(rec_border),
    FLAG(rec_cursor),
    FLAG(rec_click_fx),
    FLAG(rec_trail),
    {L"rec_countdown", offsetof(Config, rec_countdown), KEY_COUNTDOWN, 0, NULL},
    CHOICE(rec_audio, "rec_audio", kRecordingAudio),
    {L"rec_fps", offsetof(Config, recording.fps), KEY_FPS, 0, NULL},
    CHOICE(recording.quality, "rec_quality", kRecordingQuality),
    {L"rec_kbps", offsetof(Config, recording.kbps), KEY_KBPS, 0, NULL},
    {L"gif_fps", offsetof(Config, fps), KEY_COUNTDOWN, 0, NULL},
    {L"gif_colours", offsetof(Config, colours), KEY_COUNTDOWN, 0, NULL},
    CHOICE(theme, "theme", kThemes),
    CHOICE(detect, "detect", kDetects),
    FLAG(also_save),
    FLAG(color_hex),
    FLAG(picker_live),
    CHOICE(name, "file_name", kNames),
    FLAG(app_name),
    {L"app_title", offsetof(Config, app_title), KEY_NONZERO, 0, NULL},
    FLAG(open_capture),
    DIR(save_dir),
    DIR(rec_dir),
    DIR(rec_previous),
    DIR(last_dir),
    FLAG(rotate),
    FLAG(remember_tools),
};
/* A tool selection only edits its own key, including when another process
 * is saving Preferences. Absent entries use the first item of each group. */
static const ConfigKey tool_keys[TOOL_PREF_COUNT] = {
    [TOOL_SHAPE] = CHOICE(toolbar[TOOL_SHAPE], "tool_shape", shape_names),
    [TOOL_STROKE] = CHOICE(toolbar[TOOL_STROKE], "tool_stroke", stroke_names),
    [TOOL_BRUSH] = CHOICE(toolbar[TOOL_BRUSH], "tool_brush", brush_names),
    [TOOL_LINE_PATTERN] = CHOICE(toolbar[TOOL_LINE_PATTERN], "tool_line_pattern", line_patterns),
    [TOOL_ARROW_HEAD] = CHOICE(toolbar[TOOL_ARROW_HEAD], "tool_arrow_head", arrow_heads),
    [TOOL_ARROW_PATTERN] = CHOICE(toolbar[TOOL_ARROW_PATTERN], "tool_arrow_pattern", line_patterns),
    [TOOL_TEXT_BOLD] = CHOICE(toolbar[TOOL_TEXT_BOLD], "tool_text_bold", toggle_names),
    [TOOL_TEXT_ITALIC] = CHOICE(toolbar[TOOL_TEXT_ITALIC], "tool_text_italic", toggle_names),
    [TOOL_TEXT_SHADOW] = CHOICE(toolbar[TOOL_TEXT_SHADOW], "tool_text_shadow", toggle_names),
};
_Static_assert(COUNTOF(kSettings) <= 64, "setting presence bitset");
#undef FLAG
#undef CHOICE
#undef DIR
#undef WIDEN
#undef WIDEN_

/* The profile API accepted signed decimal and 0x-prefixed numbers, including a trailing comment.
 * A missing or empty value uses the default. A non-numeric value is zero. */
static bool nonzero(const WCHAR *v)
{
    if (*v == L'+' || *v == L'-')
        v++;
    unsigned base = 10;
    if (v[0] == L'0' && (v[1] == L'x' || v[1] == L'X'))
        base = 16, v += 2;
    unsigned num = 0;
    for (;; v++) {
        unsigned digit;
        if (*v >= L'0' && *v <= L'9')
            digit = (unsigned)(*v - L'0');
        else if (*v >= L'a' && *v <= L'f')
            digit = (unsigned)(*v - L'a' + 10);
        else if (*v >= L'A' && *v <= L'F')
            digit = (unsigned)(*v - L'A' + 10);
        else
            break;
        if (digit >= base)
            break;
        num = num * base + digit;
    }
    return num != 0;
}

static void read_setting(Config *c, const ConfigKey *key, const IniEntry *entry)
{
    void *field = (char *)c + key->offset;
    if (key->kind == KEY_TEXT) {
        ini_value(entry, field, key->count);
        return;
    }
    WCHAR v[64];
    if (!ini_value(entry, v, COUNTOF(v)) || !v[0])
        return;
    switch (key->kind) {
    case KEY_FPS: {
        int fps;
        if (decimal_value(v, 60, &fps) && rec_fps_index(fps) >= 0)
            *(int *)field = fps;
        break;
    }
    case KEY_KBPS:
        rec_parse_kbps(v, field);
        break;
    case KEY_COUNTDOWN: {
        int cd;
        if (decimal_value(v, 9, &cd))
            *(int *)field = cd;
        break;
    }
    case KEY_BOOL:
        *(bool *)field = nonzero(v);
        break;
    case KEY_NONZERO:
        *(int *)field = nonzero(v);
        break;
    case KEY_WORD_BOOL:
        *(bool *)field = arg_eq(v, key->words[1]);
        break;
    case KEY_CHOICE:
        for (int i = 1; i < key->count; i++)
            if (arg_eq(v, key->words[i])) {
                *(int *)field = i;
                break;
            }
        break;
    }
}

/* Custom slots are optional in older or hand-edited files. A malformed color
 * falls back for that slot alone. White and black are both valid values. */
static void read_swatch(const IniEntry *entry, uint32_t *color)
{
    const WCHAR *digits = entry->value;
    int len = entry->value_length;
    if (len == 7 && *digits == L'#')
        ++digits, --len;
    if (len != 6)
        return;
    uint32_t rgb = 0;
    for (int i = 0; i < 6; ++i) {
        WCHAR c = digits[i];
        if (c >= L'0' && c <= L'9')
            rgb = (rgb << 4) | (c - L'0');
        else if ((c | 32) >= L'a' && (c | 32) <= L'f')
            rgb = (rgb << 4) | ((c | 32) - L'a' + 10);
        else
            return;
    }
    *color = rgb;
}

bool config_load(Config *c)
{
    config_defaults(c);
    WCHAR path[MAX_PATH];
    config_path(path, COUNTOF(path));
    Ini ini;
    if (!ini_read(path, &ini))
        return false;
    IniCursor cursor = ini_section(&ini);
    IniEntry entry, quick = {0};
    unsigned seen_keys = 0;
    uint64_t seen_settings = 0;
    unsigned seen_builtin = 0, seen_swatches = 0, seen_tools = 0;
    bool save_dir_found = false;
    while (ini_next(&cursor, &entry)) {
        if (entry.key_length > 5 && entry.key[4] == L'_' &&
            CompareStringOrdinal(entry.key, 5, L"tool_", 5, TRUE) == CSTR_EQUAL) {
            for (int i = 0; i < TOOL_PREF_COUNT; i++) {
                if (!(seen_tools & (1u << i)) && ini_key_is(&entry, tool_keys[i].name)) {
                    read_setting(c, &tool_keys[i], &entry);
                    seen_tools |= 1u << i;
                    break;
                }
            }
            continue;
        }
        if (entry.key_length == COUNTOF(L"swatch_1") - 1) {
            unsigned slot = (unsigned)(entry.key[entry.key_length - 1] - L'1');
            if (slot < COUNTOF(swatch_keys) && ini_key_is(&entry, swatch_keys[slot])) {
                if (!(seen_swatches & (1u << slot))) {
                    read_swatch(&entry, &c->palette[slot]);
                    seen_swatches |= 1u << slot;
                }
                continue;
            }
        }
        for (int i = 0; i < BK_COUNT; i++) {
            unsigned bit = 1u << i;
            if ((seen_builtin & bit) || !ini_key_is(&entry, builtin_keys[i]))
                continue;
            seen_builtin |= bit;
            WCHAR v[64];
            Binding b;
            if (ini_value(&entry, v, COUNTOF(v)) && hotkey_parse(v, &b.mod, &b.vk) && binding_allowed(b.mod, b.vk))
                c->builtin[i] = b;
            break;
        }
        for (int id = 1; id < HK_COUNT; id++) {
            unsigned bit = 1u << id;
            if ((seen_keys & bit) || !ini_key_is(&entry, kHkKeys[id]))
                continue;
            seen_keys |= bit;
            UINT mod, vk;
            WCHAR v[64];
            if (ini_value(&entry, v, COUNTOF(v)) && hotkey_parse(v, &mod, &vk)) {
                c->mod[id] = mod;
                c->vk[id] = vk;
            }
            break;
        }
        for (int i = 0; i < COUNTOF(kSettings); i++) {
            uint64_t bit = 1ULL << i;
            const ConfigKey *key = kSettings + i;
            if ((seen_settings & bit) || !ini_key_is(&entry, key->name))
                continue;
            seen_settings |= bit;
            read_setting(c, key, &entry);
            if (key->offset == offsetof(Config, save_dir))
                save_dir_found = true;
            break;
        }
        if (!quick.key && ini_key_is(&entry, L"quick_dir"))
            quick = entry;
    }
    /* The original key was quick_dir. An explicit blank save_dir now means Desktop. */
    if (!save_dir_found && quick.key)
        ini_value(&quick, c->save_dir, COUNTOF(c->save_dir));
    ini_free(&ini);
    return true;
}

static bool setting_matches(const ConfigKey *key, const void *a, const void *b)
{
    if (key->kind == KEY_TEXT)
        return !wcsncmp(a, b, (size_t)key->count);
    if (key->kind == KEY_BOOL || key->kind == KEY_WORD_BOOL)
        return *(const bool *)a == *(const bool *)b;
    return *(const int *)a == *(const int *)b;
}

static const WCHAR *setting_text(const ConfigKey *key, const void *field)
{
    switch (key->kind) {
    case KEY_BOOL:
        return *(const bool *)field ? L"1" : L"0";
    case KEY_WORD_BOOL:
        return key->words[*(const bool *)field];
    case KEY_NONZERO:
        return *(const int *)field ? L"1" : L"0";
    case KEY_CHOICE: {
        int i = *(const int *)field;
        return key->words[i >= 0 && i < key->count ? i : 0];
    }
    default:
        return field;
    }
}

static bool save_edits(const IniEdit *edits, int n, bool create_only)
{
    if (!n)
        return true;
    WCHAR header[1024];
    int first = lstrlenW(T(INI_1)), second = lstrlenW(T(INI_2)), third = lstrlenW(T(INI_3));
    if (first + second + third >= COUNTOF(header))
        return false;
    memcpy(header, T(INI_1), (size_t)first * sizeof(WCHAR));
    memcpy(header + first, T(INI_2), (size_t)second * sizeof(WCHAR));
    memcpy(header + first + second, T(INI_3), ((size_t)third + 1) * sizeof(WCHAR));
    return ini_update_active(header, edits, n, create_only);
}

static bool save_fields(const Config *before, const Config *after, int language, bool create_only)
{
    IniEdit edits[BK_COUNT + HK_COUNT - 1 + COUNTOF(kSettings) + 1];
    _Static_assert(COUNTOF(edits) <= INI_MAX_EDITS, "configuration edit capacity");
    WCHAR fps[12], kbps[12], cd[12];
    WCHAR shortcuts[HK_COUNT][40], commands[BK_COUNT][40];
    int n = 0;
    for (int i = 0; i < BK_COUNT; i++) {
        Binding b = after->builtin[i], old = before ? before->builtin[i] : builtin_defaults[i];
        if (b.mod == old.mod && b.vk == old.vk)
            continue;
        hotkey_format(b.mod, b.vk, commands[i]);
        edits[n++] = (IniEdit){builtin_keys[i], commands[i]};
    }
    for (int id = 1; id < HK_COUNT; id++) {
        if (before && before->mod[id] == after->mod[id] && before->vk[id] == after->vk[id])
            continue;
        hotkey_format(after->mod[id], after->vk[id], shortcuts[id]);
        edits[n++] = (IniEdit){kHkKeys[id], shortcuts[id]};
    }
    for (int i = 0; i < COUNTOF(kSettings); i++) {
        const ConfigKey *key = kSettings + i;
        const void *field = (const char *)after + key->offset;
        if (before && setting_matches(key, (const char *)before + key->offset, field))
            continue;
        const WCHAR *value;
        if (key->kind == KEY_FPS || key->kind == KEY_KBPS || key->kind == KEY_COUNTDOWN) {
            WCHAR *number = key->kind == KEY_FPS ? fps : key->kind == KEY_KBPS ? kbps : cd;
            wsprintfW(number, L"%d", *(const int *)field);
            value = number;
        } else
            value = setting_text(key, field);
        edits[n++] = (IniEdit){key->name, value};
    }
    if (language >= LG_AUTO && language < LG_COUNT)
        edits[n++] = (IniEdit){L"lang", language == LG_AUTO ? L"auto" : lang_code(language)};
    return save_edits(edits, n, create_only);
}

bool config_save_changes(const Config *before, const Config *after, int language)
{
    return save_fields(before, after, language, false);
}

bool config_create(const Config *defaults)
{
    return save_fields(NULL, defaults, CONFIG_KEEP_LANGUAGE, true);
}

static bool save_one(const WCHAR *key, const WCHAR *value)
{
    IniEdit edit = {key, value};
    return save_edits(&edit, 1, false);
}

bool config_save_toolbar(const int choices[TOOL_PREF_COUNT], unsigned changed)
{
    IniEdit edits[TOOL_PREF_COUNT];
    int n = 0;
    for (int i = 0; i < TOOL_PREF_COUNT; i++)
        if (changed & (1u << i))
            edits[n++] = (IniEdit){tool_keys[i].name, setting_text(&tool_keys[i], &choices[i])};
    return save_edits(edits, n, false);
}

bool config_set_pin_top(bool on) { return save_one(L"pin_top", on ? L"1" : L"0"); }
bool config_disable_exit_ask(bool right_click)
{
    return save_one(right_click ? L"exit_ask_right" : L"exit_ask", L"0");
}
bool config_set_swatch(int slot, uint32_t rgb)
{
    if ((unsigned)slot >= COUNTOF(swatch_keys) || rgb > 0xffffff)
        return false;
    WCHAR value[7];
    wsprintfW(value, L"%06X", (unsigned)rgb);
    return save_one(swatch_keys[slot], value);
}

bool config_set_color_hex(bool on) { return save_one(L"color_hex", on ? L"1" : L"0"); }
bool config_set_last_dir(const WCHAR *dir) { return wcslen(dir) < MAX_PATH && save_one(L"last_dir", dir); }

bool config_set_rec(int format, int fps, int countdown, bool cursor, bool click_fx, int audio)
{
    IniEdit edits[6];
    WCHAR fps_buf[12], cd_buf[12];
    int n = 0;
    if (format >= 0 && format < REC_FORMAT_COUNT)
        edits[n++] = (IniEdit){L"rec_format", kRecordingFormats[format]};
    if (rec_fps_index(fps) >= 0) {
        wsprintfW(fps_buf, L"%d", fps);
        edits[n++] = (IniEdit){L"rec_fps", fps_buf};
    }
    wsprintfW(cd_buf, L"%d", CLAMPI(countdown, 0, 9));
    edits[n++] = (IniEdit){L"rec_countdown", cd_buf};
    edits[n++] = (IniEdit){L"rec_cursor", cursor ? L"1" : L"0"};
    edits[n++] = (IniEdit){L"rec_click_fx", click_fx ? L"1" : L"0"};
    int aud = audio >= 0 && audio < REC_AUD_COUNT ? audio : REC_AUD_OFF;
    edits[n++] = (IniEdit){L"rec_audio", kRecordingAudio[aud]};
    return save_edits(edits, n, false);
}
