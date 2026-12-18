/* The full-screen capture overlay: selection, annotation, output. */
#pragma once
#include "common.h"

/* Where the time from hotkey to visible overlay went (milliseconds). */
typedef struct {
    double total;   /* hotkey handler start -> overlay uncloaked (visible from the next DWM frame) */
    double grab;    /* screen capture; the overlay window is prepared during its GPU wait */
    double windows; /* window enumeration, runs in parallel with grab */
    double paint;   /* first full-screen paint */
    double focus;   /* activation after becoming visible (does not delay what you see) */
} OvTiming;

extern uint8_t ov_auto_copy;
void ov_palette_load(const uint32_t colors[8]);
bool ov_init(HINSTANCE inst, HWND daemon);
bool ov_begin(void);      /* start an interactive capture; false if busy or failed */
bool ov_begin_pick(void); /* the color picker: the same overlay, no selection */
bool ov_begin_long(void);   /* pick an area, then start scrolling capture */
bool ov_begin_record(void); /* pick an area, then record it to a video file */
bool ov_begin_gif(void);    /* pick an area, then record it to an animated GIF */
bool ov_active(void);
void ov_recover_gdi(DWORD session); /* after a composition failure, keep the selected image */
void ov_pin_hotkey(void); /* pin hotkey pressed while capturing */
void ov_cancel(void);
void enter_copy(const RECT *r);
bool ov_last_timing(OvTiming *t); /* false before the first capture */
/* main.c: the user leaves (Esc, a close button). A capture that holds something may ask first. */
void ov_leave(int source);             /* exit from the capture overlay */
bool leave_ok(HWND owner, int source); /* the question alone, above owner; true: leave */
bool size_ask(RECT *r);     /* the selection's position and size typed in; true: r is the new selection */
void color_hex_set(int on); /* main.c: keep the picker's HEX / RGB choice */
/* main.c: a capture was copied or pinned and is off the screen. While the settings say "also save",
 * its picture goes into a file too. x, y: the middle of where it was on the screen. */
void also_save(const uint32_t *px, int w, int h, int x, int y);
/* main.c: what came of a capture, for the caller of `capture` (capture_end). The capture tells the copy, the pin, a
 * file saved through the dialog, the text panel used (END_TEXT), a long screenshot begun with its selection (END_LONG),
 * that long screenshot over (END_LONG_DONE), and that it closes (capture_closing, from ov_cancel). Each capture_*
 * below does what the function it stands in for does, and tells it. */
enum { END_CANCEL, END_COPY, END_PIN, END_SAVE, END_TEXT, END_LONG, END_LONG_DONE, END_LONG_EDIT };
void capture_note(int how, const WCHAR *file, bool ok);
void capture_image_size(int w, int h);
void capture_closing(void);
/* Copy to the clipboard or the destinations requested by the calling command. */
typedef enum { COPY_NO_OUTPUT, COPY_DEFAULT, COPY_EXPLICIT } CaptureCopy;
CaptureCopy capture_copy(HWND owner, const uint32_t *px, int stride, int w, int h);
void capture_copied(const uint32_t *px, int w, int h, int x, int y); /* also_save, after the copy */
bool capture_pin(Img *img, int x, int y, bool at_cursor);             /* pin_add */
bool capture_saved(const WCHAR *path, const uint32_t *px, int stride, int w, int h); /* image_save */

/* scroll.c: start scrolling in the current selection. The capture closes on success. */
bool long_begin(void);
void long_cancel(void);

/* rec.c: the GIF recorder. rec_begin is called by the capture, which closes
 * right after: its selection becomes the region that is recorded. */
void rec_begin(void);
void rec_cancel(void);

#ifdef SNIPLITE_DEMO
/* README image generator only (tools/mkdemo.c). Tool ids follow the toolbar:
 * 1 rect, 2 ellipse, 3 line, 4 arrow, 5 pen, 6 marker, 7 mosaic, 8 text, 9 number. */
typedef struct {
    int tool, color_idx, size_idx;
    POINT a, b;
    const WCHAR *text;
} DemoAnno;

typedef struct {
    int phase;   /* 1: choosing (highlight + magnifier), 2: editing (toolbar), 3: annotated selection only */
    RECT sel;    /* phase 1: highlighted window; phase 2: selection */
    POINT cursor;
    int tool, color_idx, size_idx, hover; /* hover: toolbar id whose tooltip shows */
    int nanno;
    DemoAnno anno[16];
} DemoScene;

bool ov_demo_render(const Img *screen, float scale, const DemoScene *sc, Img *out);
#endif
