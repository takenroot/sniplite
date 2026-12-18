/* Recording: DXGI desktop duplication (with GDI fallback) + optional cursor &
 * click-ripple compositing + WASAPI system/mic audio -> Media Foundation
 * H.264/MP4 or WMV9/ASF, or dirty-rect BGRA tiles -> WIC animated GIF. */
#pragma once
#include "common.h"
#include "config.h"

#define REC_CLASS L"sniplite.recorder"
#define REC_STATE_PROP L"sniplite.recording.state"
#define WM_APP_REC_CHANGED (WM_APP + 10) /* recorder -> its daemon: refresh an open tray menu */
#define REC_WM_STARTED (WM_APP + 20)
#define REC_WM_AUDIO_LOST (WM_APP + 21) /* cumulative lost sources, remaining sources */
#define REC_WM_CONTROL (WM_APP + 31)    /* daemon -> recorder: an explicit action */
#define REC_WM_BORDER (WM_APP + 32)     /* daemon -> recorder: show or hide its outline */
enum { REC_IDLE, REC_RUNNING, REC_ON_PAUSE };
enum { REC_CTL_PAUSE, REC_CTL_RESUME, REC_CTL_END };

/* NV12 video needs even dimensions. GIF covers every pixel of the selection. */
static inline RECT rec_format_region(RECT selected, int format)
{
    if (format != REC_FORMAT_GIF) {
        selected.right -= (selected.right - selected.left) & 1;
        selected.bottom -= (selected.bottom - selected.top) & 1;
    }
    return selected;
}

typedef struct {
    WCHAR path[2 * MAX_PATH + 48]; /* final location, including a retained temporary file */
    int requested_audio, active_audio, lost_audio;
} RecOutput;

typedef struct {
    RECT region;
    WCHAR path[2 * MAX_PATH + 48];
    int format;            /* REC_FORMAT_MP4 / WMV / GIF */
    RecOptions options;    /* fps, quality, kbps */
    int audio;             /* REC_AUD_* (effective for MP4) */
    volatile LONG *click_fx; /* live toggle */
    volatile LONG *trail_fx; /* live toggle: fading cursor motion trail */
    volatile LONG *cursor;   /* live toggle */
    volatile LONG *mute;   /* live toggle */
} RecParams;

const WCHAR *rec_audio_label(int mode);
void rec_log(const WCHAR *stage, HRESULT hr);
bool rec_int(const WCHAR *s, int *out);
bool rec_region(WCHAR **args, RECT *region);

HRESULT rec_session_run(const RecParams *p, HANDLE stop, HANDLE pause, HANDLE changed, int max_ms,
                        HWND notify_wnd, RecOutput *output,
                        unsigned *out_written, HRESULT *out_close_hr);

int rec_test_main(int argc, WCHAR **argv); /* sniplite.exe --record-test x y w h seconds out.mp4 */
int rec_main(int argc, WCHAR **argv);      /* --record x y w h file [stop output [daemon [fps quality kbps [border]]]] */
