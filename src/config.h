/* Settings from the active sniplite.ini and hotkey text <-> key codes. */
#pragma once
#include "common.h"

/* The two OCR shortcuts are registered only while the text recognition module is there. */
enum { HK_CAPTURE = 1, HK_COPY, HK_QUICK, HK_PIN, HK_TOGGLE, HK_PICK, HK_RECORD, HK_OCR, HK_OCRCOPY, HK_WINDOW, HK_LONG, HK_COUNT };
enum { REC_FORMAT_MP4, REC_FORMAT_WMV, REC_FORMAT_GIF, REC_FORMAT_COUNT };
enum { REC_AUD_OFF = 0, REC_AUD_SYS = 1, REC_AUD_MIC = 2, REC_AUD_BOTH = REC_AUD_SYS | REC_AUD_MIC, REC_AUD_COUNT };
enum { REC_QUALITY_AUTO, REC_QUALITY_SMALL, REC_QUALITY_HIGH, REC_QUALITY_CUSTOM, REC_QUALITY_COUNT };
enum { REC_MIN_KBPS = 500, REC_MAX_KBPS = 100000 };
typedef struct {
    int fps, quality, kbps;
} RecOptions;
extern const int rec_frame_rates[7];
int rec_fps_index(int fps);
int rec_fps_count(int format);
int rec_fps_for_format(int format, int fps);
bool rec_parse_kbps(const WCHAR *text, int *value);
enum { THEME_AUTO, THEME_LIGHT, THEME_DARK }; /* the capture's bars: as Windows is set, or always one */
/* the file names to choose from; at most so many characters of a program's name in front of one; room for the
 * longest, the program's name and its "_" included, with its 0 */
enum { NAME_COUNT = 7, APP_CAP = 40, NAME_CAP = APP_CAP + 1 + 32 };

enum {
#define B(action, key, mod, vk, label) BK_##action,
#include "bindings.def"
#undef B
    BK_COUNT
};
typedef struct {
    UINT mod, vk;
} Binding;
extern const Binding builtin_defaults[BK_COUNT];
Binding scroll_save_binding(void);
void scroll_save_reserve(Binding key);
LRESULT CALLBACK editor_hotkey_focus(HWND window, UINT message, WPARAM wp, LPARAM lp);
void editor_hotkey_blur(HWND window);
bool binding_allowed(UINT mod, UINT vk);
unsigned editor_binding(UINT vk, UINT mods);
enum {
    TOOL_SHAPE,
    TOOL_STROKE,
    TOOL_BRUSH,
    TOOL_LINE_PATTERN,
    TOOL_ARROW_HEAD,
    TOOL_ARROW_PATTERN,
    TOOL_TEXT_BOLD,
    TOOL_TEXT_ITALIC,
    TOOL_TEXT_SHADOW,
    TOOL_PREF_COUNT
};
typedef struct {
    Binding builtin[BK_COUNT];
    WCHAR rec_previous[MAX_PATH];     /* retained when recordings follow the screenshot folder */
    UINT mod[HK_COUNT], vk[HK_COUNT]; /* index HK_*; vk 0 = no hotkey */
    bool gdi;                         /* GDI capture instead of DXGI */
    bool tray;                        /* show the notification-area icon */
    bool pin_top;                     /* every pin stays above other windows */
    bool pin_text;                    /* a clipboard that holds text and no picture can be pinned too */
    bool auto_update;                 /* look for a newer release after start-up, then daily */
    bool exit_ask;                    /* Esc exits */
    bool exit_ask_right;              /* right-click exits */
    bool also_save;                   /* a capture that is copied or pinned goes into a file as well */
    bool rotate;                      /* allow rotating the capture selection */
    bool remember_tools;
    int toolbar[TOOL_PREF_COUNT];
    bool picker_live;                 /* continuous sampling; off keeps the panel visible to remote viewers */
    bool rec_border;                  /* outline the active recording area */
    bool rec_cursor;                  /* capture the mouse cursor while recording */
    bool rec_click_fx;                /* highlight left/right clicks while recording */
    bool rec_trail;                   /* fading cursor motion trail while recording */
    int rec_countdown;                /* countdown seconds before recording starts (0..9) */
    int rec_audio;                    /* REC_AUD_* for MP4 recording */
    bool color_hex;                    /* a picked color is copied as #RRGGBB (else R, G, B) */
    bool block_fullscreen;            /* no hotkeys while the window in front fills its screen */
    int rec_format;                   /* 0: MP4 (H.264), 1: WMV (WMV9), 2: GIF */
    int fps;                          /* index into kFps for the GIF recorder */
    int colours;                      /* index into kColours for the GIF recorder */
    RecOptions recording;
    int theme;                        /* THEME_* */
    int detect;                       /* DETECT_* (ov_layout.inc) */
    int name;                         /* which of the NAME_COUNT file names (name_format) */
    bool app_name;                    /* the program whose window was captured goes in front of the file's name */
    int app_title;                    /* and by what: 0 the program's name, 1 the window's title */
    bool open_capture;                /* sniplite opened by hand starts a capture, and quits when it is done */
    WCHAR save_dir[MAX_PATH];         /* default save location; empty: the desktop */
    WCHAR rec_dir[MAX_PATH];          /* where recordings go; empty: save_dir, then the desktop */
    WCHAR last_dir[MAX_PATH];         /* the folder of the file last saved through the save dialog */
    WCHAR block_apps[256];            /* no hotkeys while a program of these is in front: file names, | between them */
    uint32_t palette[8];                  /* annotation swatches, in toolbar order (0xRRGGBB) */
} Config;

void config_defaults(Config *c);             /* Snipaste-compatible: F1 / F3 / Shift+F3; Shift+F1 quick; for text F4 / Shift+F4 */
bool config_load(Config *c);                 /* defaults + sniplite.ini if present */
enum { CONFIG_KEEP_LANGUAGE = -2 };
/* Merge the fields edited in Preferences. Pass an LG_* value only for a language change. */
bool config_save_changes(const Config *before, const Config *after, int language);
bool config_create(const Config *defaults);  /* write an editable template if there is no file */
bool config_set_pin_top(bool on);            /* from a pin's menu */
bool config_disable_exit_ask(bool right_click);           /* from the confirmation itself */
bool config_set_last_dir(const WCHAR *dir);  /* after the save dialog closes */
bool config_set_color_hex(bool on);          /* from the color picker */
bool config_set_swatch(int slot, uint32_t rgb);
bool config_save_toolbar(const int choices[TOOL_PREF_COUNT], unsigned changed);
bool config_set_rec(int format, int fps, int countdown, bool cursor, bool click_fx, int audio);
void config_path(WCHAR *out, int cap);
/* The name of a file made at that time, without its ending. app: a program's file name or a window's title to put in
 * front of it with a "_", or NULL; as name_app makes it. out: NAME_CAP characters; returns its length. */
int name_format(int name, const SYSTEMTIME *t, const WCHAR *app, WCHAR *out);
/* That text as it goes into a file's name: a final ".exe" and what a file name cannot hold left out, a run of white
 * space made one space, no spaces or dots at either end, at most APP_CAP characters. out: APP_CAP characters, not
 * ended with a 0; returns its length, 0 when nothing is left (or app is NULL). */
int name_app(const WCHAR *app, WCHAR *out);

enum { FPS_COUNT = 4, COLOURS_COUNT = 3 };
extern const int kFps[FPS_COUNT];
extern const int kColours[COLOURS_COUNT];

bool hotkey_parse(const WCHAR *s, UINT *mod, UINT *vk); /* "Ctrl+Alt+A", "F1", "none" */
void hotkey_format(UINT mod, UINT vk, WCHAR *out);      /* out: >= 40 chars; "none" if vk == 0 */
