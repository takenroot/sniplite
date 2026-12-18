/* Recording A/V engine: DXGI desktop duplication (with GDI fallback and 4-rotation
 * support), live-toggleable cursor + click-ripple compositing, Media Foundation
 * H.264/MP4 (+ optional WASAPI AAC system loopback / mic audio) or WMV9/ASF,
 * and incremental dirty-rect WIC animated GIF output.
 *
 * All COM/DXGI/D3D11/MF/WASAPI DLLs are loaded dynamically from System32 so
 * the background process carries none of them in its static import table. */
#include "common.h"
#include "config.h"
#include "draw.h"
#include "hdr.h"
#include "rec.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <emmintrin.h>
#include <math.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wincodec.h>

#define REC_ENCODER_THREADS 4
#define REC_MF_VERSION      0x00020070
#define REC_AUD_RATE        48000
#define REC_AUD_CHUNK       960   /* 20ms at 48kHz */
#define REC_AUD_RING        48000 /* 1s stereo int16 ring buffer */
#define REC_MAX_RIPPLE      8

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static const GUID k_iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
static const GUID k_iid_output1 = {0x00cddea8, 0x939b, 0x4b83, {0xa3, 0x40, 0xa6, 0x85, 0x22, 0x66, 0x66, 0xcc}};
static const GUID k_iid_texture2d = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c}};

static const GUID k_mt_major = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID k_mt_subtype = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID k_mt_bitrate = {0x20332624, 0xfb0d, 0x4d9e, {0xbd, 0x0d, 0xcb, 0xf6, 0x78, 0x6c, 0x10, 0x2e}};
static const GUID k_mt_interlace = {0xe2724bb8, 0xe676, 0x4806, {0xb4, 0xb2, 0xa8, 0xd6, 0xef, 0xb4, 0x4c, 0xcd}};
static const GUID k_mt_frame_size = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID k_mt_frame_rate = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID k_mt_par = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe, 0x45, 0x6d, 0x9a, 0x0a, 0xd3, 0x9b, 0xb6}};
static const GUID k_mt_stride = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID k_mt_indep = {0xc9173739, 0x5e56, 0x461c, {0xb7, 0x13, 0x46, 0xfb, 0x99, 0x5c, 0xb9, 0x5f}};
static const GUID k_mt_fixed = {0xb8ebefaf, 0xb718, 0x4e04, {0xb0, 0xa9, 0x11, 0x67, 0x75, 0xe3, 0x32, 0x1b}};
static const GUID k_mt_yuv_matrix = {0x3e23d450, 0x2c75, 0x4d25, {0xa0, 0x0e, 0xb9, 0x16, 0x70, 0xd1, 0x23, 0x27}};
static const GUID k_mt_nominal_range = {0xc21b8ee5, 0xb956, 0x4071, {0x8d, 0xaf, 0x32, 0x5e, 0xdf, 0x5c, 0xab, 0x11}};
static const GUID k_enc_threads = {0xb0c8bf60, 0x16f7, 0x4951, {0xa3, 0x0b, 0x1d, 0xb1, 0x60, 0x92, 0x93, 0xd6}};
static const GUID k_rw_hw_transforms = {0xa634a91c, 0x822b, 0x41b9, {0xa4, 0x94, 0x4d, 0xe4, 0x64, 0x36, 0x12, 0xb0}};
static const GUID k_sw_disable_throttle = {0x08b845d8, 0x2b74, 0x4afe, {0x9d, 0x53, 0xbe, 0x16, 0xd2, 0xd5, 0xae, 0x4f}};

static const GUID k_mt_video = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_h264 = {0x34363248, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_wmv3 = {0x33564d57, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_nv12 = {0x3231564e, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID k_mt_audio = {0x73647561, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_aac = {0x00001610, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_fmt_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_mt_aud_ch = {0x37e48bf5, 0x645e, 0x4c5b, {0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a}};
static const GUID k_mt_aud_rate = {0x5faeeae7, 0x0290, 0x4c31, {0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba}};
static const GUID k_mt_aud_avg = {0x1aab75c8, 0xcfef, 0x451c, {0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31}};
static const GUID k_mt_aud_align = {0x322de230, 0x9eeb, 0x43bd, {0xab, 0x7a, 0xff, 0x41, 0x22, 0x51, 0x54, 0x1d}};
static const GUID k_mt_aud_bits = {0xf2deb57f, 0x40fa, 0x4764, {0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69}};
static const GUID k_mt_aac_pt = {0xbfbabe79, 0x7434, 0x4d1c, {0x94, 0xf0, 0x72, 0xa3, 0xb9, 0xe1, 0x71, 0x88}};

static const GUID k_clsid_mmdev = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID k_iid_mmdev = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID k_iid_ac = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID k_iid_acc = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17}};
static const GUID k_sub_float = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID k_sub_pcm = {0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

static const GUID k_clsid_wic = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
static const GUID k_iid_wic = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
static const GUID k_fmt_gif = {0x1f8a5601, 0x7d4d, 0x4cbd, {0x9c, 0x82, 0x1b, 0xc8, 0xd4, 0xee, 0xb9, 0xa5}};
static const GUID k_wic_bgr32 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0e}};
static const GUID k_wic_idx8 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x04}};

typedef HRESULT(WINAPI *PFN_CreateDXGIFactory1)(REFIID, void **);
typedef HRESULT(WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                               const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                               D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT(WINAPI *PFN_MFStartup)(UINT32, UINT32);
typedef HRESULT(WINAPI *PFN_MFShutdown)(void);
typedef HRESULT(WINAPI *PFN_MFCreateAttributes)(IMFAttributes **, UINT32);
typedef HRESULT(WINAPI *PFN_MFCreateMediaType)(IMFMediaType **);
typedef HRESULT(WINAPI *PFN_MFCreateMemoryBuffer)(DWORD, IMFMediaBuffer **);
typedef HRESULT(WINAPI *PFN_MFCreateSample)(IMFSample **);
typedef HRESULT(WINAPI *PFN_MFCreateSinkWriterFromURL)(const WCHAR *, IMFByteStream *, IMFAttributes *,
                                                       IMFSinkWriter **);
typedef HRESULT(WINAPI *PFN_CoInitializeEx)(void *, DWORD);
typedef void(WINAPI *PFN_CoUninitialize)(void);
typedef HRESULT(WINAPI *PFN_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef void(WINAPI *PFN_CoTaskMemFree)(LPVOID);

typedef struct {
    HCURSOR handle;
    int hot_x, hot_y;
    Img image;
} RecCursor;

typedef struct {
    bool active, right;
    int x, y; /* relative to cropped output frame */
    double t0;
} RecRipple;

typedef struct {
    IAudioClient *client;
    IAudioCaptureClient *cap;
    int rate, ch, bits;
    bool is_float;
    int16_t *ring; /* REC_AUD_RING stereo frames */
    int rd, wr, count;
    double frac;
    float prev_l, prev_r;
} RecAudSrc;

typedef struct {
    HMODULE dxgi, d3d11, mfplat, mfreadwrite, ole32;
    PFN_MFShutdown mf_shutdown;
    PFN_CoUninitialize co_uninit;
    PFN_CoCreateInstance co_create;
    PFN_CoTaskMemFree co_free;
    PFN_CreateDXGIFactory1 create_factory;
    PFN_D3D11CreateDevice create_device;
    PFN_MFCreateAttributes create_attributes;
    PFN_MFCreateMediaType create_media_type;
    PFN_MFCreateMemoryBuffer create_memory_buffer;
    PFN_MFCreateSample create_sample;
    PFN_MFCreateSinkWriterFromURL create_writer;
    bool com_owned, mf_started;

    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIOutputDuplication *dupl;
    ID3D11Texture2D *staging;
    int src_x, src_y, out_w, out_h;
    float scale;
    DXGI_MODE_ROTATION rotation;
    DXGI_FORMAT capture_format;
    WCHAR display_name[CCHDEVICENAME];
    UINT white;
    HdrTransfer *transfer;
    ULONGLONG white_checked;
    bool masked, hdr_verified, hdr_gdi, wgc_tried, output_hdr;
    HdrWgc *wgc;
    bool wgc_worked;
    ULONGLONG wgc_rebuilt;
    RECT wgc_rebuilt_bounds;
    ULONGLONG blank_checked;
    uint32_t *hdr_bgra;
    D3D11_BOX crop;
    HMONITOR mon;
    RECT region;
    int format, fps;
    bool gdi_mode, staging_ready;
    Img gdi;
    Img gdi_previous; /* swap completed video frames, avoiding a full-frame copy */
    bool gdi_previous_valid;

    uint32_t *scratch; /* only when a DXGI image needs drawing or a packed GIF frame */
    uint8_t *nv12;

    /* MF video + optional audio writer */
    IMFSinkWriter *writer;
    DWORD vstream, astream;
    bool audio_on;
    int active_audio, lost_audio;
    HWND notify_wnd;
    RecAudSrc aud_sys, aud_mic;
    int64_t aud_written;

    /* WIC incremental dirty-rect GIF writer */
    IWICImagingFactory *wic;
    IWICStream *gstream;
    IWICBitmapEncoder *genc;
    uint32_t *gif_pending;
    BYTE *gif_tile, *gif_map;
    WICColor gif_colors[256];
    size_t gif_tile_cap;
    bool gif_have_pending;
    RECT gif_dirty;
    double gif_start_ms, gif_cs_err;
    unsigned gif_written;

    RecCursor cur;
    RecRipple rip[REC_MAX_RIPPLE];
    bool btn_l, btn_r;
} Rec;

/* ---- shared parsing & logging --------------------------------------------------- */

void rec_log(const WCHAR *stage, HRESULT hr)
{
    WCHAR path[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"SNIPLITE_RECORD_LOG", path, COUNTOF(path));
    if (!n || n >= COUNTOF(path))
        return;
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    WCHAR buf[256];
    int len = wsprintfW(buf, L"%s hr=0x%08X\r\n", stage, (unsigned)hr);
    DWORD written;
    WriteFile(f, buf, (DWORD)len * sizeof(WCHAR), &written, NULL);
    CloseHandle(f);
}

bool rec_int(const WCHAR *s, int *out)
{
    bool negative = *s == L'-';
    if (negative)
        s++;
    if (*s < L'0' || *s > L'9')
        return false;
    int64_t value = 0, limit = (int64_t)INT32_MAX + negative;
    while (*s) {
        if (*s < L'0' || *s > L'9')
            return false;
        value = value * 10 + (*s++ - L'0');
        if (value > limit)
            return false;
    }
    *out = (int)(negative ? -value : value);
    return true;
}

bool rec_region(WCHAR **args, RECT *region)
{
    int x, y, w, h;
    if (!rec_int(args[0], &x) || !rec_int(args[1], &y) || !rec_int(args[2], &w) || !rec_int(args[3], &h) ||
        w < 2 || h < 2 || (int64_t)x + w > INT32_MAX || (int64_t)y + h > INT32_MAX)
        return false;
    *region = (RECT){x, y, x + w, y + h};
    return true;
}

/* ---- pixels (rotation-normalized BGRA & SSE2 BT.709 NV12) ---------------------- */

typedef struct {
    const uint32_t *base;
    ptrdiff_t dx, dy;
} RecPixels;

/* DXGI provides the surface in the display's orientation. Normalize the crop
 * into standard top-down screen order. */
static RecPixels screen_pixels(const Rec *r, const uint8_t *src, int pitch)
{
    const uint32_t *p = (const uint32_t *)src;
    ptrdiff_t stride = pitch / 4;
    switch (r->rotation) {
    case DXGI_MODE_ROTATION_ROTATE90:
        return (RecPixels){p + (r->out_w - 1) * stride, -stride, 1};
    case DXGI_MODE_ROTATION_ROTATE180:
        return (RecPixels){p + (r->out_h - 1) * stride + r->out_w - 1, -1, -stride};
    case DXGI_MODE_ROTATION_ROTATE270:
        return (RecPixels){p + r->out_h - 1, stride, -1};
    default:
        return (RecPixels){p, 1, stride};
    }
}

static void bgra_copy(Rec *r, RecPixels pixels)
{
    for (int j = 0; j < r->out_h; j++) {
        const uint32_t *s = pixels.base + j * pixels.dy;
        uint32_t *d = r->scratch + (size_t)j * (size_t)r->out_w;
        if (pixels.dx == 1) {
            memcpy(d, s, (size_t)r->out_w * 4);
        } else {
            for (int i = 0; i < r->out_w; i++)
                d[i] = s[i * pixels.dx];
        }
    }
}

static inline uint8_t rec_y(uint32_t c)
{
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    int v = ((47 * r + 157 * g + 16 * b + 128) >> 8) + 16;
    return (uint8_t)CLAMPI(v, 0, 255);
}

static inline void nv12_pair(uint8_t *y0, uint8_t *y1, uint8_t *uv,
                             uint32_t p00, uint32_t p01, uint32_t p10, uint32_t p11)
{
    y0[0] = rec_y(p00);
    y0[1] = rec_y(p01);
    y1[0] = rec_y(p10);
    y1[1] = rec_y(p11);
    int r = (((p00 >> 16) & 255) + ((p01 >> 16) & 255) + ((p10 >> 16) & 255) + ((p11 >> 16) & 255) + 2) >> 2;
    int g = (((p00 >> 8) & 255) + ((p01 >> 8) & 255) + ((p10 >> 8) & 255) + ((p11 >> 8) & 255) + 2) >> 2;
    int b = ((p00 & 255) + (p01 & 255) + (p10 & 255) + (p11 & 255) + 2) >> 2;
    uv[0] = (uint8_t)(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128);
    uv[1] = (uint8_t)(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128);
}

static inline __m128i sum_pairs(__m128i lo, __m128i hi)
{
    __m128 p = _mm_castsi128_ps(lo), q = _mm_castsi128_ps(hi);
    return _mm_add_epi32(_mm_castps_si128(_mm_shuffle_ps(p, q, _MM_SHUFFLE(2, 0, 2, 0))),
                         _mm_castps_si128(_mm_shuffle_ps(p, q, _MM_SHUFFLE(3, 1, 3, 1))));
}

static inline void store_bytes(uint8_t *dst, __m128i pixels)
{
    __m128i words = _mm_packs_epi32(pixels, pixels);
    uint32_t packed = (uint32_t)_mm_cvtsi128_si32(_mm_packus_epi16(words, words));
    memcpy(dst, &packed, sizeof packed);
}

static void bgra_to_nv12(Rec *r, RecPixels pixels, int top, int bottom)
{
    const int w = r->out_w, h = r->out_h;
    const __m128i zero = _mm_setzero_si128(), y_bias = _mm_set1_epi32(128 + 16 * 256);
    const __m128i y_weight = _mm_setr_epi16(16, 157, 47, 0, 16, 157, 47, 0);
    const __m128i u_weight = _mm_setr_epi16(112, -87, -26, 0, 112, -87, -26, 0);
    const __m128i v_weight = _mm_setr_epi16(-10, -102, 112, 0, -10, -102, 112, 0);
    const __m128i chroma_bias = _mm_set1_epi32(128 + 128 * 256);
    for (int j = top; j < bottom; j += 2) {
        const uint32_t *p0 = pixels.base + j * pixels.dy, *p1 = p0 + pixels.dy;
        uint8_t *y0 = r->nv12 + (size_t)j * w, *y1 = y0 + w;
        uint8_t *uv = r->nv12 + ((size_t)w * h + (size_t)(j / 2) * w);
        int i = 0;
        for (; pixels.dx == 1 && i + 4 <= w; i += 4) {
            __m128i a = _mm_loadu_si128((const __m128i *)(p0 + i));
            __m128i b = _mm_loadu_si128((const __m128i *)(p1 + i));
            __m128i al = _mm_unpacklo_epi8(a, zero), ah = _mm_unpackhi_epi8(a, zero);
            __m128i bl = _mm_unpacklo_epi8(b, zero), bh = _mm_unpackhi_epi8(b, zero);
            __m128i ly = sum_pairs(_mm_madd_epi16(al, y_weight), _mm_madd_epi16(ah, y_weight));
            __m128i hy = sum_pairs(_mm_madd_epi16(bl, y_weight), _mm_madd_epi16(bh, y_weight));
            store_bytes(y0 + i, _mm_srli_epi32(_mm_add_epi32(ly, y_bias), 8));
            store_bytes(y1 + i, _mm_srli_epi32(_mm_add_epi32(hy, y_bias), 8));

            __m128i lo = _mm_add_epi16(al, bl), hi = _mm_add_epi16(ah, bh);
            lo = _mm_add_epi16(lo, _mm_srli_si128(lo, 8));
            hi = _mm_add_epi16(hi, _mm_srli_si128(hi, 8));
            __m128i rgb = _mm_srli_epi16(_mm_add_epi16(_mm_unpacklo_epi64(lo, hi), _mm_set1_epi16(2)), 2);
            __m128i u = _mm_madd_epi16(rgb, u_weight), v = _mm_madd_epi16(rgb, v_weight);
            u = _mm_add_epi32(u, _mm_srli_si128(u, 4));
            v = _mm_add_epi32(v, _mm_srli_si128(v, 4));
            __m128i interleaved = _mm_unpacklo_epi32(_mm_shuffle_epi32(u, _MM_SHUFFLE(2, 0, 2, 0)),
                                                      _mm_shuffle_epi32(v, _MM_SHUFFLE(2, 0, 2, 0)));
            store_bytes(uv + i, _mm_srai_epi32(_mm_add_epi32(interleaved, chroma_bias), 8));
        }
        for (; i < w; i += 2) {
            ptrdiff_t a = i * pixels.dx, b = a + pixels.dx;
            nv12_pair(y0 + i, y1 + i, uv + i, p0[a], p0[b], p1[a], p1[b]);
        }
    }
}

/* ---- cursor & click ripple ------------------------------------------------------ */

static void rec_cursor_load(Rec *r, HCURSOR cursor)
{
    RecCursor *c = &r->cur;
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
    UINT dpi = (UINT)(96.f * r->scale + 0.5f);
    int tw = GetSystemMetricsForDpi(SM_CXCURSOR, dpi);
    if (tw < 8 || tw > 256)
        tw = w;
    int th = MAXI(1, h * tw / w);
    if (img_create(&c->image, tw, th)) {
        c->hot_x = (int)((int64_t)icon.xHotspot * tw / w);
        c->hot_y = (int)((int64_t)icon.yHotspot * th / h);
    }
}

static void rec_ripple_spawn(Rec *r, int sx, int sy, bool right, double now)
{
    int slot = 0;
    double oldest = 1e30;
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        if (!r->rip[i].active) {
            slot = i;
            break;
        }
        if (r->rip[i].t0 < oldest) {
            oldest = r->rip[i].t0;
            slot = i;
        }
    }
    r->rip[slot].active = true;
    r->rip[slot].right = right;
    r->rip[slot].x = sx - r->region.left;
    r->rip[slot].y = sy - r->region.top;
    r->rip[slot].t0 = now;
}

static bool rec_ripple_update(Rec *r, bool enabled, double now)
{
    bool dl = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool dr = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    if (enabled && ((dl && !r->btn_l) || (dr && !r->btn_r))) {
        POINT pt;
        if (GetCursorPos(&pt)) {
            if (dl && !r->btn_l)
                rec_ripple_spawn(r, pt.x, pt.y, false, now);
            if (dr && !r->btn_r)
                rec_ripple_spawn(r, pt.x, pt.y, true, now);
        }
    }
    r->btn_l = dl;
    r->btn_r = dr;
    bool active = false;
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        RecRipple *rp = &r->rip[i];
        rp->active = rp->active && enabled && now >= rp->t0 && now - rp->t0 < 360.0;
        active |= rp->active;
    }
    return active;
}

static void rec_ripple_draw(Rec *r, uint32_t *frame, double now)
{
    Surf s = {frame, r->out_w, 0, 0, {0, 0, r->out_w, r->out_h}};
    for (int i = 0; i < REC_MAX_RIPPLE; i++) {
        RecRipple *rp = &r->rip[i];
        if (!rp->active)
            continue;
        float t = (float)((now - rp->t0) / 360.0);
        float ease = 1.f - (1.f - t) * (1.f - t);
        float rad = (6.f + 22.f * ease) * r->scale;
        int alpha = CLAMPI((int)((1.f - t) * 225.f), 0, 255);
        uint32_t col = rp->right ? 0xFF8C24u : 0x1A8CFFu;
        d_disc(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, col, alpha / 4);
        d_ellipse(&s, (float)rp->x + 0.5f, (float)rp->y + 0.5f, rad, rad, 2.2f * r->scale, col, alpha);
    }
}

/* The visible cursor state is sampled once per frame, including pointer-only DXGI updates. */
static CURSORINFO rec_cursor_sample(Rec *r, bool enabled)
{
    CURSORINFO ci = {sizeof ci};
    if (enabled && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
        RecCursor *c = &r->cur;
        if (ci.hCursor != c->handle)
            rec_cursor_load(r, ci.hCursor);
        int x = ci.ptScreenPos.x - r->region.left - c->hot_x;
        int y = ci.ptScreenPos.y - r->region.top - c->hot_y;
        if (c->image.px && x < r->out_w && y < r->out_h && x + c->image.w > 0 && y + c->image.h > 0)
            return ci;
    }
    ci.hCursor = NULL;
    return ci;
}

static void rec_cursor_composite(Rec *r, uint32_t *frame, const CURSORINFO *ci)
{
    RecCursor *c = &r->cur;
    const Img *im = &c->image;
    int cx = ci->ptScreenPos.x - r->region.left - c->hot_x;
    int cy = ci->ptScreenPos.y - r->region.top - c->hot_y;
    int left = MAXI(cx, 0), right = MINI(cx + im->w, r->out_w);
    int top = MAXI(cy, 0), bottom = MINI(cy + im->h, r->out_h);
    if (left >= right || top >= bottom)
        return;
    /* Windows composites alpha cursors and legacy AND/XOR masks differently.
     * Draw onto the real background in a cursor-sized DIB for both paths. */
    size_t bytes = (size_t)(right - left) * sizeof *frame;
    for (int y = top; y < bottom; y++)
        memcpy(im->px + (size_t)(y - cy) * im->w + left - cx,
               frame + (size_t)y * r->out_w + left, bytes);
    if (!DrawIconEx(im->dc, 0, 0, ci->hCursor, im->w, im->h, 0, NULL, DI_NORMAL))
        return;
    GdiFlush();
    for (int y = top; y < bottom; y++)
        memcpy(frame + (size_t)y * r->out_w + left,
               im->px + (size_t)(y - cy) * im->w + left - cx, bytes);
}

/* ---- DXGI capture (4-rotation crop) + GDI fallback ------------------------------ */

static D3D11_BOX texture_crop(const Rec *r, int screen_w, int screen_h)
{
    UINT l = (UINT)r->src_x, t = (UINT)r->src_y, right = l + (UINT)r->out_w, bottom = t + (UINT)r->out_h;
    switch (r->rotation) {
    case DXGI_MODE_ROTATION_ROTATE90:
        return (D3D11_BOX){t, (UINT)screen_w - right, 0, bottom, (UINT)screen_w - l, 1};
    case DXGI_MODE_ROTATION_ROTATE180:
        return (D3D11_BOX){(UINT)screen_w - right, (UINT)screen_h - bottom, 0,
                           (UINT)screen_w - l, (UINT)screen_h - t, 1};
    case DXGI_MODE_ROTATION_ROTATE270:
        return (D3D11_BOX){(UINT)screen_h - bottom, l, 0, (UINT)screen_h - t, right, 1};
    default:
        return (D3D11_BOX){l, t, 0, right, bottom, 1};
    }
}

static HRESULT rec_duplicate(Rec *r, IDXGIAdapter1 *adapter, IDXGIOutput *out, const DXGI_OUTPUT_DESC *desc, RECT region)
{
    RECT selected;
    if (!IntersectRect(&selected, &region, &desc->DesktopCoordinates) ||
        selected.right - selected.left < 2 || selected.bottom - selected.top < 2)
        return E_INVALIDARG;
    int mode = shot_output_mode(out, desc->DeviceName);
    r->output_hdr = mode == SHOT_COLOR_HDR;
    IDXGIOutput1 *out1 = NULL;
    HRESULT hr = IDXGIOutput_QueryInterface(out, &k_iid_output1, (void **)&out1);
    if (FAILED(hr))
        return hr;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    IDXGIOutputDuplication *dupl = NULL;
    hr = r->create_device((IDXGIAdapter *)adapter, D3D_DRIVER_TYPE_UNKNOWN, NULL,
                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, COUNTOF(levels), D3D11_SDK_VERSION, &dev, NULL, &ctx);
    UINT white = 0;
    if (SUCCEEDED(hr)) {
        if (mode == SHOT_COLOR_HDR) {
            white = shot_hdr_duplicate(out1, dev, desc->DeviceName, &dupl);
            if (!white)
                hr = DXGI_ERROR_UNSUPPORTED;
        } else if (mode == SHOT_COLOR_SDR) {
            hr = IDXGIOutput1_DuplicateOutput(out1, (IUnknown *)dev, &dupl);
        } else {
            hr = DXGI_ERROR_UNSUPPORTED;
        }
    }
    IDXGIOutput1_Release(out1);
    if (SUCCEEDED(hr)) {
        DXGI_OUTDUPL_DESC dd = {0};
        IDXGIOutputDuplication_GetDesc(dupl, &dd);
        selected = rec_format_region(selected, r->format);
        int ow = selected.right - selected.left;
        int oh = selected.bottom - selected.top;
        DXGI_FORMAT format = white ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
        if (dd.ModeDesc.Format == format && ow >= 2 && oh >= 2) {
            r->capture_format = format;
            r->white = white;
            r->white_checked = GetTickCount64();
            lstrcpynW(r->display_name, desc->DeviceName, COUNTOF(r->display_name));
            r->dev = dev;
            r->ctx = ctx;
            r->dupl = dupl;
            r->src_x = selected.left - desc->DesktopCoordinates.left;
            r->src_y = selected.top - desc->DesktopCoordinates.top;
            r->out_w = ow;
            r->out_h = oh;
            r->region = selected;
            r->rotation = desc->Rotation;
            r->crop = texture_crop(r, desc->DesktopCoordinates.right - desc->DesktopCoordinates.left,
                                   desc->DesktopCoordinates.bottom - desc->DesktopCoordinates.top);
            return S_OK;
        }
        hr = DXGI_ERROR_UNSUPPORTED;
    }
    if (dupl) IDXGIOutputDuplication_Release(dupl);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (dev) ID3D11Device_Release(dev);
    return hr;
}

static HRESULT rec_open_output(Rec *r, HMONITOR mon, RECT region)
{
    if (!r->create_factory || !r->create_device)
        return E_NOINTERFACE;
    IDXGIFactory1 *factory = NULL;
    HRESULT hr = r->create_factory(&k_iid_factory1, (void **)&factory);
    if (FAILED(hr))
        return hr;
    HRESULT selected = DXGI_ERROR_NOT_FOUND;
    for (UINT ai = 0; FAILED(selected); ai++) {
        IDXGIAdapter1 *ad = NULL;
        hr = IDXGIFactory1_EnumAdapters1(factory, ai, &ad);
        if (FAILED(hr))
            break;
        for (UINT oi = 0; FAILED(selected); oi++) {
            IDXGIOutput *out = NULL;
            hr = IDXGIAdapter1_EnumOutputs(ad, oi, &out);
            if (FAILED(hr))
                break;
            DXGI_OUTPUT_DESC d;
            if (SUCCEEDED(IDXGIOutput_GetDesc(out, &d)) && d.AttachedToDesktop && d.Monitor == mon)
                selected = rec_duplicate(r, ad, out, &d, region);
            IDXGIOutput_Release(out);
        }
        IDXGIAdapter1_Release(ad);
    }
    IDXGIFactory1_Release(factory);
    return selected;
}

static HRESULT rec_open_staging(Rec *r)
{
    D3D11_TEXTURE2D_DESC d = {0};
    d.Width = r->crop.right - r->crop.left;
    d.Height = r->crop.bottom - r->crop.top;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = r->capture_format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    return ID3D11Device_CreateTexture2D(r->dev, &d, NULL, &r->staging);
}

static HRESULT rec_open_gdi(Rec *r, HMONITOR mon, RECT region)
{
    MONITORINFO mi = {sizeof mi};
    if (!GetMonitorInfoW(mon, &mi))
        return E_FAIL;
    RECT selected;
    if (!IntersectRect(&selected, &region, &mi.rcMonitor))
        return E_INVALIDARG;
    selected = rec_format_region(selected, r->format);
    int w = selected.right - selected.left;
    int h = selected.bottom - selected.top;
    if (w < 2 || h < 2)
        return E_INVALIDARG;
    if (!img_create(&r->gdi, w, h))
        return E_OUTOFMEMORY;
    if (r->format != REC_FORMAT_GIF)
        img_create(&r->gdi_previous, w, h); /* optional, recording also works with one DIB */
    r->gdi_mode = true;
    r->out_w = w;
    r->out_h = h;
    r->region = selected;
    r->rotation = DXGI_MODE_ROTATION_IDENTITY;
    return S_OK;
}

static void rec_release_display(Rec *r)
{
    shot_wgc_close(r->wgc);
    r->wgc = NULL;
    r->wgc_tried = false;
    r->wgc_worked = false;
    r->wgc_rebuilt = 0;
    r->staging_ready = false;
    img_destroy(&r->gdi);
    img_destroy(&r->gdi_previous);
    r->gdi_mode = r->gdi_previous_valid = false;
    r->masked = false;
    r->white = 0;
    mem_free(r->transfer);
    r->transfer = NULL;
    r->hdr_verified = r->hdr_gdi = false;
    r->blank_checked = 0;
    if (r->dupl) { IDXGIOutputDuplication_Release(r->dupl); r->dupl = NULL; }
    if (r->staging) { ID3D11Texture2D_Release(r->staging); r->staging = NULL; }
    if (r->ctx) { ID3D11DeviceContext_Release(r->ctx); r->ctx = NULL; }
    if (r->dev) { ID3D11Device_Release(r->dev); r->dev = NULL; }
}

static HRESULT rec_open_capture(Rec *r)
{
    HRESULT hr = rec_open_output(r, r->mon, r->region);
    if (SUCCEEDED(hr))
        hr = rec_open_staging(r);
    if (FAILED(hr)) {
        rec_log(L"DXGI unavailable, trying alternate capture", hr);
        rec_release_display(r);
        hr = rec_open_gdi(r, r->mon, r->region);
    }
    return hr;
}

static HRESULT rec_reopen(Rec *r, bool use_gdi)
{
    int w = r->out_w, h = r->out_h;
    rec_release_display(r);
    HMONITOR mon = MonitorFromRect(&r->region, MONITOR_DEFAULTTONULL);
    if (!mon)
        return E_ABORT;
    if (r->mon != mon) r->output_hdr = false;
    r->mon = mon;
    HRESULT hr = use_gdi ? rec_open_gdi(r, mon, r->region) : rec_open_capture(r);
    if (SUCCEEDED(hr) && (r->out_w != w || r->out_h != h))
        hr = E_ABORT;
    r->out_w = w;
    r->out_h = h;
    if (FAILED(hr))
        rec_release_display(r);
    return hr;
}

/* GDI supplies no dirty rectangles. Compare completed frames in SSE2 batches.
 * The high byte of a 32-bit DIB does not affect captured RGB. */
static bool rec_same_rgb(const uint32_t *a, const uint32_t *b, size_t count)
{
    const __m128i rgb = _mm_set1_epi32(0x00ffffff);
    while (count >= 16) {
        if (count > 128) {
            _mm_prefetch((const char *)(a + 128), _MM_HINT_T0);
            _mm_prefetch((const char *)(b + 128), _MM_HINT_T0);
        }
        __m128i delta = _mm_setzero_si128();
#pragma GCC unroll 4
        for (int lane = 0; lane < 16; lane += 4) {
            __m128i x = _mm_loadu_si128((const __m128i *)(a + lane));
            __m128i y = _mm_loadu_si128((const __m128i *)(b + lane));
            delta = _mm_or_si128(delta, _mm_xor_si128(x, y));
        }
        delta = _mm_and_si128(delta, rgb);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(delta, _mm_setzero_si128())) != 0xffff)
            return false;
        a += 16;
        b += 16;
        count -= 16;
    }

    while (count >= 4) {
        __m128i x = _mm_loadu_si128((const __m128i *)a);
        __m128i y = _mm_loadu_si128((const __m128i *)b);
        __m128i delta = _mm_and_si128(_mm_xor_si128(x, y), rgb);
        if (_mm_movemask_epi8(_mm_cmpeq_epi32(delta, _mm_setzero_si128())) != 0xffff)
            return false;
        a += 4;
        b += 4;
        count -= 4;
    }
    while (count--)
        if ((*a++ ^ *b++) & 0x00ffffffu)
            return false;
    return true;
}

/* The previous GDI frame already has matching NV12 in r->nv12. Skip unchanged
 * rows in even-sized groups so each 2x2 chroma sample is converted as a unit. */
static bool rec_changed_rows(const uint32_t *current, const uint32_t *previous, int w, int *top, int *bottom)
{
    enum { ROWS = 16 };
    while (*top < *bottom) {
        int rows = MINI(ROWS, *bottom - *top);
        size_t offset = (size_t)*top * w;
        if (!rec_same_rgb(current + offset, previous + offset, (size_t)rows * w))
            break;
        *top += rows;
    }
    if (*top == *bottom)
        return false;
    /* The first differing group must be kept, even when it is shorter than ROWS. */
    while (*bottom - *top > ROWS) {
        int rows = MINI(ROWS, *bottom - *top - ROWS);
        size_t offset = (size_t)(*bottom - rows) * w;
        if (!rec_same_rgb(current + offset, previous + offset, (size_t)rows * w))
            break;
        *bottom -= rows;
    }
    return true;
}

static bool rec_read_alternate(Rec *r)
{
    if (!r->wgc_tried) {
        r->wgc_tried = true;
        r->wgc = shot_wgc_open(r->mon, r->output_hdr);
        if (r->wgc)
            rec_log(L"HDR Windows Graphics Capture", S_OK);
    }
    if (r->wgc) {
        if (shot_wgc_read(r->wgc, &r->gdi, &r->region, 250, true)) {
            r->wgc_worked = true;
            return true;
        }
        shot_wgc_close(r->wgc);
        r->wgc = NULL;
        /* A mode change can close the capture item itself. Recreating only the
         * frame pool cannot revive it. Reopen before exposing fallback pixels. */
        MONITORINFO mi = {sizeof mi};
        RECT visible;
        if (!GetMonitorInfoW(r->mon, &mi) || !IntersectRect(&visible, &r->region, &mi.rcMonitor) ||
            !EqualRect(&visible, &r->region))
            return false;
        ULONGLONG now = GetTickCount64();
        if (r->wgc_worked && (!r->wgc_rebuilt || now - r->wgc_rebuilt >= 1000 ||
                              !EqualRect(&mi.rcMonitor, &r->wgc_rebuilt_bounds))) {
            r->wgc_rebuilt = now;
            r->wgc_rebuilt_bounds = mi.rcMonitor;
            r->wgc = shot_wgc_open(r->mon, r->output_hdr);
            if (r->wgc && shot_wgc_read(r->wgc, &r->gdi, &r->region, 750, true)) {
                rec_log(L"Rebuilt HDR Windows Graphics Capture", S_OK);
                return true;
            }
            shot_wgc_close(r->wgc);
            r->wgc = NULL;
        }
        rec_log(L"Windows Graphics Capture unavailable; using GDI", E_FAIL);
    }
    return shot_gdi_read(&r->gdi, r->region.left, r->region.top, SRCCOPY);
}

static HRESULT rec_grab_gdi(Rec *r, bool *got)
{
    *got = false;
    MONITORINFO mi = {sizeof mi};
    RECT visible;
    if (!GetMonitorInfoW(r->mon, &mi) || !IntersectRect(&visible, &r->region, &mi.rcMonitor) ||
        !EqualRect(&visible, &r->region))
        return E_ABORT;
    if (r->gdi_previous_valid) {
        Img swap = r->gdi_previous;
        r->gdi_previous = r->gdi;
        r->gdi = swap;
    }
    if (!rec_read_alternate(r))
        return E_FAIL;
    *got = true;
    return S_OK;
}

static HRESULT rec_grab(Rec *r, UINT timeout, bool *got)
{
    if (r->gdi_mode)
        return rec_grab_gdi(r, got);
    *got = false;
    bool refresh = false;
    if (r->white && GetTickCount64() - r->white_checked >= 1000) {
        r->white_checked = GetTickCount64();
        UINT white = shot_sdr_white(r->display_name);
        if (!white)
            return DXGI_ERROR_ACCESS_LOST;
        refresh = white != r->white;
        r->white = white;
    }
    DXGI_OUTDUPL_FRAME_INFO fi = {0};
    IDXGIResource *res = NULL;
    HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(r->dupl, timeout, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        *got = refresh && r->staging_ready;
        return S_FALSE;
    }
    if (FAILED(hr))
        return hr;
    ID3D11Texture2D *tex = NULL;
    bool copied = false;
    if (res && (fi.LastPresentTime.QuadPart != 0 || !r->staging_ready) &&
        SUCCEEDED(IDXGIResource_QueryInterface(res, &k_iid_texture2d, (void **)&tex))) {
        D3D11_TEXTURE2D_DESC desc;
        ID3D11Texture2D_GetDesc(tex, &desc);
        /* Some HDR drivers advertise scRGB but deliver an 8-bit surface. Keep
         * acquiring frames so the protected-content flag remains authoritative. */
        if (r->white && desc.Format != r->capture_format &&
            (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT)) {
            ID3D11Texture2D_Release(r->staging);
            r->staging = NULL;
            r->staging_ready = false;
            r->capture_format = desc.Format;
            r->hdr_verified = r->hdr_gdi = false;
            r->blank_checked = 0;
            hr = rec_open_staging(r);
            if (SUCCEEDED(hr) && desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM)
                rec_log(L"HDR delivered BGRA; trying HDR fallback for unmasked frames", S_OK);
        }
        if (r->crop.right <= desc.Width && r->crop.bottom <= desc.Height &&
            SUCCEEDED(hr) && desc.Format == r->capture_format) {
            ID3D11DeviceContext_CopySubresourceRegion(r->ctx, (ID3D11Resource *)r->staging, 0, 0, 0, 0,
                                                      (ID3D11Resource *)tex, 0, &r->crop);
            r->masked = fi.ProtectedContentMaskedOut != FALSE;
            copied = true;
        }
        ID3D11Texture2D_Release(tex);
    }
    if (res)
        IDXGIResource_Release(res);
    IDXGIOutputDuplication_ReleaseFrame(r->dupl);
    if (!copied && fi.ProtectedContentMaskedOut && fi.LastPresentTime.QuadPart)
        return E_ABORT; /* never replace a failed protected desktop update */
    if (!copied)
        return FAILED(hr) ? hr : S_FALSE;

    r->staging_ready = true;
    *got = true;
    return S_OK;
}

/* ---- WASAPI audio (loopback & microphone -> 48kHz stereo PCM16 ring) ------------ */

static void rec_aud_src_close(RecAudSrc *s)
{
    if (s->client) {
        IAudioClient_Stop(s->client);
        IAudioClient_Release(s->client);
        s->client = NULL;
    }
    if (s->cap) {
        IAudioCaptureClient_Release(s->cap);
        s->cap = NULL;
    }
    mem_free(s->ring);
    s->ring = NULL;
    s->rd = s->wr = s->count = 0;
}

static bool rec_aud_src_open(Rec *r, RecAudSrc *s, IMMDeviceEnumerator *en, bool loopback)
{
    memset(s, 0, sizeof *s);
    IMMDevice *dev = NULL;
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, loopback ? eRender : eCapture, eConsole, &dev);
    if (FAILED(hr) || !dev)
        return false;
    hr = IMMDevice_Activate(dev, &k_iid_ac, CLSCTX_ALL, NULL, (void **)&s->client);
    IMMDevice_Release(dev);
    if (FAILED(hr) || !s->client)
        return false;
    WAVEFORMATEX *wf = NULL;
    hr = IAudioClient_GetMixFormat(s->client, &wf);
    if (FAILED(hr) || !wf) {
        rec_aud_src_close(s);
        return false;
    }
    bool fmt_ok = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT && wf->wBitsPerSample == 32) {
        s->is_float = true;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_PCM && wf->wBitsPerSample == 16) {
        s->is_float = false;
        fmt_ok = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        WAVEFORMATEXTENSIBLE *ex = (WAVEFORMATEXTENSIBLE *)wf;
        if (!memcmp(&ex->SubFormat, &k_sub_float, sizeof(GUID)) && wf->wBitsPerSample == 32) {
            s->is_float = true;
            fmt_ok = true;
        } else if (!memcmp(&ex->SubFormat, &k_sub_pcm, sizeof(GUID)) && wf->wBitsPerSample == 16) {
            s->is_float = false;
            fmt_ok = true;
        }
    }
    s->rate = (int)wf->nSamplesPerSec;
    s->ch = (int)wf->nChannels;
    s->bits = (int)wf->wBitsPerSample;
    if (fmt_ok && s->rate >= 8000 && s->rate <= 192000 && s->ch >= 1) {
        DWORD flags = loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0;
        hr = IAudioClient_Initialize(s->client, AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, wf, NULL);
    } else {
        hr = E_FAIL;
    }
    r->co_free(wf);
    if (FAILED(hr)) {
        rec_aud_src_close(s);
        return false;
    }
    hr = IAudioClient_GetService(s->client, &k_iid_acc, (void **)&s->cap);
    if (FAILED(hr) || !s->cap) {
        rec_aud_src_close(s);
        return false;
    }
    s->ring = mem_alloc((size_t)REC_AUD_RING * 2 * sizeof(int16_t));
    if (!s->ring || FAILED(IAudioClient_Start(s->client))) {
        rec_aud_src_close(s);
        return false;
    }
    return true;
}

static inline int16_t f32_to_i16(float v)
{
    int x = (int)lroundf(fmaxf(-1.f, fminf(1.f, v)) * 32767.f);
    return (int16_t)CLAMPI(x, -32768, 32767);
}

static void rec_aud_push(RecAudSrc *s, int16_t l, int16_t r)
{
    if (s->count >= REC_AUD_RING) {
        s->rd = (s->rd + 1) % REC_AUD_RING;
        s->count--;
    }
    s->ring[s->wr * 2] = l;
    s->ring[s->wr * 2 + 1] = r;
    s->wr = (s->wr + 1) % REC_AUD_RING;
    s->count++;
}

static bool rec_aud_src_drain(RecAudSrc *s, bool discard)
{
    if (!s->cap)
        return false;
    const double step = (double)s->rate / (double)REC_AUD_RATE;
    UINT32 pkt = 0;
    HRESULT hr;
    while (SUCCEEDED(hr = IAudioCaptureClient_GetNextPacketSize(s->cap, &pkt)) && pkt > 0) {
        BYTE *data = NULL;
        UINT32 nf = 0;
        DWORD flags = 0;
        if (FAILED(hr = IAudioCaptureClient_GetBuffer(s->cap, &data, &nf, &flags, NULL, NULL)))
            break;
        if (!discard && nf > 0) {
            bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
            for (UINT32 i = 0; i < nf; i++) {
                float fl = 0.f, fr = 0.f;
                if (!silent) {
                    if (s->is_float) {
                        const float *p = (const float *)data + (size_t)i * (size_t)s->ch;
                        fl = p[0];
                        fr = s->ch > 1 ? p[1] : fl;
                    } else {
                        const int16_t *p = (const int16_t *)data + (size_t)i * (size_t)s->ch;
                        fl = (float)p[0] / 32768.f;
                        fr = s->ch > 1 ? (float)p[1] / 32768.f : fl;
                    }
                }
                while (s->frac < 1.0) {
                    float t = (float)s->frac;
                    float ol = s->prev_l + (fl - s->prev_l) * t;
                    float orv = s->prev_r + (fr - s->prev_r) * t;
                    rec_aud_push(s, f32_to_i16(ol), f32_to_i16(orv));
                    s->frac += step;
                }
                s->frac -= 1.0;
                s->prev_l = fl;
                s->prev_r = fr;
            }
            if (s->count > REC_AUD_RATE / 4) {
                int drop = s->count - REC_AUD_RATE / 8;
                s->rd = (s->rd + drop) % REC_AUD_RING;
                s->count -= drop;
            }
        }
        if (FAILED(hr = IAudioCaptureClient_ReleaseBuffer(s->cap, nf)))
            break;
    }
    if (hr != AUDCLNT_E_DEVICE_INVALIDATED && hr != AUDCLNT_E_RESOURCES_INVALIDATED &&
        hr != AUDCLNT_E_SERVICE_NOT_RUNNING)
        return false;

    /* This client cannot recover. Keep queued PCM for the mixer and report the loss once. */
    IAudioCaptureClient_Release(s->cap);
    s->cap = NULL;
    return true;
}

static bool rec_aud_pop(RecAudSrc *s, int16_t *l, int16_t *r)
{
    if (s->count <= 0)
        return false;
    *l = s->ring[s->rd * 2];
    *r = s->ring[s->rd * 2 + 1];
    s->rd = (s->rd + 1) % REC_AUD_RING;
    s->count--;
    return true;
}

static bool rec_aud_open(Rec *r, int mode)
{
    if (mode == REC_AUD_OFF || !r->co_create || !r->co_free)
        return false;
    IMMDeviceEnumerator *en = NULL;
    if (FAILED(r->co_create(&k_clsid_mmdev, NULL, CLSCTX_ALL, &k_iid_mmdev, (void **)&en)) || !en)
        return false;
    bool ok = false;
    if (mode == REC_AUD_SYS || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_sys, en, true);
    if (mode == REC_AUD_MIC || mode == REC_AUD_BOTH)
        ok |= rec_aud_src_open(r, &r->aud_mic, en, false);
    IMMDeviceEnumerator_Release(en);
    return ok;
}

/* ---- WIC incremental dirty-rect animated GIF writer ----------------------------- */

static HRESULT rec_gif_open(Rec *r, const WCHAR *path)
{
    HRESULT hr = r->co_create(&k_clsid_wic, NULL, CLSCTX_INPROC_SERVER, &k_iid_wic, (void **)&r->wic);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateStream(r->wic, &r->gstream);
    if (FAILED(hr))
        return hr;
    hr = IWICStream_InitializeFromFilename(r->gstream, path, GENERIC_WRITE);
    if (FAILED(hr))
        return hr;
    hr = IWICImagingFactory_CreateEncoder(r->wic, &k_fmt_gif, NULL, &r->genc);
    if (FAILED(hr))
        return hr;
    hr = IWICBitmapEncoder_Initialize(r->genc, (IStream *)r->gstream, WICBitmapEncoderNoCache);
    if (FAILED(hr))
        return hr;
    IWICMetadataQueryWriter *mqw = NULL;
    if (SUCCEEDED(IWICBitmapEncoder_GetMetadataQueryWriter(r->genc, &mqw)) && mqw) {
        static const BYTE kApp[11] = {'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0'};
        static const BYTE kData[4] = {3, 1, 0, 0};
        PROPVARIANT pv;
        memset(&pv, 0, sizeof pv);
        pv.vt = VT_UI1 | VT_VECTOR;
        pv.caub.cElems = sizeof kApp;
        pv.caub.pElems = (BYTE *)kApp;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Application", &pv);
        pv.caub.cElems = sizeof kData;
        pv.caub.pElems = (BYTE *)kData;
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/appext/Data", &pv);
        IWICMetadataQueryWriter_Release(mqw);
    }
    return S_OK;
}

static bool bgra_diff(const uint32_t *a, const uint32_t *b, int w, int h, RECT *out)
{
    int min_x = w, min_y = h, max_x = -1, max_y = -1;
    for (int y = 0; y < h; y++) {
        const uint32_t *pa = a + (size_t)y * (size_t)w;
        const uint32_t *pb = b + (size_t)y * (size_t)w;
        int row_l = -1, row_r = -1;
        for (int x = 0; x < w; x++) {
            if ((pa[x] ^ pb[x]) & 0x00FFFFFFu) {
                if (row_l < 0)
                    row_l = x;
                row_r = x;
            }
        }
        if (row_l >= 0) {
            if (y < min_y) min_y = y;
            max_y = y;
            if (row_l < min_x) min_x = row_l;
            if (row_r > max_x) max_x = row_r;
        }
    }
    if (max_x < 0)
        return false;
    *out = (RECT){min_x, min_y, max_x + 1, max_y + 1};
    return true;
}

/* Reusing a screen color must restore the same decoded pixel, even when the
 * surrounding rectangle changes. Use one palette and screen-aligned dithering. */
static BYTE gif_nearest(const WICColor *colors, UINT count, int red, int green, int blue)
{
    int best = INT_MAX;
    BYTE index = 0;
    for (UINT i = 0; i < count; i++) {
        int dr = red - (int)((colors[i] >> 16) & 255);
        int dg = green - (int)((colors[i] >> 8) & 255);
        int db = blue - (int)(colors[i] & 255);
        int dist = dr * dr + dg * dg + db * db;
        if (dist < best) {
            best = dist;
            index = (BYTE)i;
        }
    }
    return index;
}

static HRESULT rec_gif_palette(Rec *r)
{
    IWICBitmap *first = NULL;
    IWICPalette *pal = NULL;
    UINT count = 0, stride = (UINT)r->out_w * 4;
    HRESULT hr = IWICImagingFactory_CreateBitmapFromMemory(r->wic, (UINT)r->out_w, (UINT)r->out_h,
                         &k_wic_bgr32, stride, stride * (UINT)r->out_h, (BYTE *)r->gif_pending, &first);
    if (SUCCEEDED(hr))
        hr = IWICImagingFactory_CreatePalette(r->wic, &pal);
    if (SUCCEEDED(hr))
        hr = IWICPalette_InitializeFromBitmap(pal, (IWICBitmapSource *)first, 108, FALSE);
    if (SUCCEEDED(hr))
        hr = IWICPalette_GetColors(pal, 108, r->gif_colors, &count);
    if (first) IWICBitmap_Release(first);
    if (SUCCEEDED(hr)) {
        /* A nearly flat first screen leaves room for a denser fallback cube.
         * Fill the remaining entries with grays for text and window chrome. */
        int levels = count <= 8 ? 6 : 5;
        for (int red = 0; red < levels; red++)
            for (int green = 0; green < levels; green++)
                for (int blue = 0; blue < levels; blue++) {
                    UINT steps = (UINT)levels - 1;
                    UINT rr = (red * 255u + steps / 2) / steps;
                    UINT gg = (green * 255u + steps / 2) / steps;
                    UINT bb = (blue * 255u + steps / 2) / steps;
                    r->gif_colors[count++] = 0xff000000u | rr << 16 | gg << 8 | bb;
                }
        UINT space = 256 - count;
        for (UINT i = 1; i <= space; i++)
            r->gif_colors[count++] = 0xff000000u | ((i * 255 + (space + 1) / 2) / (space + 1)) * 0x010101u;
        hr = IWICPalette_InitializeCustom(pal, r->gif_colors, count);
    }
    if (SUCCEEDED(hr))
        hr = IWICBitmapEncoder_SetPalette(r->genc, pal);
    if (pal) IWICPalette_Release(pal);
    if (FAILED(hr))
        return hr;
    r->gif_map = mem_alloc(32768 + 256);
    if (!r->gif_map)
        return E_OUTOFMEMORY;
    for (int i = 0; i < 32768; i++)
        r->gif_map[i] = gif_nearest(r->gif_colors, count, ((i >> 10) & 31) * 8 + 4,
                                    ((i >> 5) & 31) * 8 + 4, (i & 31) * 8 + 4);
    for (int i = 0; i < 256; i++)
        r->gif_map[32768 + i] = gif_nearest(r->gif_colors, count, i, i, i);
    return S_OK;
}

static BYTE gif_lookup(const Rec *r, int red, int green, int blue)
{
    if (red == green && red == blue)
        return r->gif_map[32768 + red];
    return r->gif_map[((red >> 3) << 10) | ((green >> 3) << 5) | (blue >> 3)];
}

static BYTE gif_index(const Rec *r, uint32_t pixel, int x, int y)
{
    static const BYTE threshold[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    int red = (pixel >> 16) & 255, green = (pixel >> 8) & 255, blue = pixel & 255;
    BYTE first = gif_lookup(r, red, green, blue);
    uint32_t one = r->gif_colors[first];
    int dr = red - (int)((one >> 16) & 255), dg = green - (int)((one >> 8) & 255);
    int db = blue - (int)(one & 255);
    if (!dr && !dg && !db)
        return first;
    /* Look across the requested color for a second palette entry. Project the
     * requested color onto that pair to select the ordered pattern's coverage. */
    BYTE other = gif_lookup(r, CLAMPI(red + dr, 0, 255), CLAMPI(green + dg, 0, 255), CLAMPI(blue + db, 0, 255));
    if (other == first)
        return first;
    uint32_t two = r->gif_colors[other];
    int vr = (int)((two >> 16) & 255) - (int)((one >> 16) & 255);
    int vg = (int)((two >> 8) & 255) - (int)((one >> 8) & 255);
    int vb = (int)(two & 255) - (int)(one & 255);
    int projection = dr * vr + dg * vg + db * vb, length = vr * vr + vg * vg + vb * vb;
    int phase = threshold[(y & 3) * 4 + (x & 3)];
    return projection * 32 > (phase * 2 + 1) * length ? other : first;
}

static HRESULT rec_gif_write_frame(Rec *r, RECT dirty, int delay_cs)
{
    int rw = dirty.right - dirty.left, rh = dirty.bottom - dirty.top;
    if (rw <= 0 || rh <= 0)
        return S_OK;
    HRESULT hr;
    if (!r->gif_map && FAILED(hr = rec_gif_palette(r)))
        return hr;
    size_t need = (size_t)rw * (size_t)rh;
    if (need > r->gif_tile_cap) {
        BYTE *buf = mem_grow(r->gif_tile, need);
        if (!buf)
            return E_OUTOFMEMORY;
        r->gif_tile = buf;
        r->gif_tile_cap = need;
    }
    for (int j = 0; j < rh; j++) {
        const uint32_t *src = r->gif_pending + (size_t)(dirty.top + j) * r->out_w + dirty.left;
        BYTE *dest = r->gif_tile + (size_t)j * rw;
        for (int i = 0; i < rw; i++)
            dest[i] = gif_index(r, src[i], dirty.left + i, dirty.top + j);
    }
    IWICBitmapFrameEncode *frame = NULL;
    hr = IWICBitmapEncoder_CreateNewFrame(r->genc, &frame, NULL);
    if (FAILED(hr))
        goto done;
    hr = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (FAILED(hr))
        goto done;
    IWICMetadataQueryWriter *mqw = NULL;
    if (SUCCEEDED(IWICBitmapFrameEncode_GetMetadataQueryWriter(frame, &mqw)) && mqw) {
        PROPVARIANT pv;
        memset(&pv, 0, sizeof pv);
        pv.vt = VT_UI2;
        pv.uiVal = (USHORT)CLAMPI(delay_cs, 2, 65535);
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Delay", &pv);
        pv.vt = VT_UI1;
        pv.bVal = 1; /* keep prior pixels intact so dirty sub-frames compose cleanly */
        IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/grctlext/Disposal", &pv);
        if (dirty.left || dirty.top) {
            pv.vt = VT_UI2;
            pv.uiVal = (USHORT)dirty.left;
            IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Left", &pv);
            pv.uiVal = (USHORT)dirty.top;
            IWICMetadataQueryWriter_SetMetadataByName(mqw, L"/imgdesc/Top", &pv);
        }
        IWICMetadataQueryWriter_Release(mqw);
    }
    WICPixelFormatGUID pf = k_wic_idx8;
    hr = IWICBitmapFrameEncode_SetSize(frame, (UINT)rw, (UINT)rh);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &pf);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_WritePixels(frame, (UINT)rh, (UINT)rw, (UINT)need, r->gif_tile);
    if (SUCCEEDED(hr))
        hr = IWICBitmapFrameEncode_Commit(frame);
done:
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (SUCCEEDED(hr))
        r->gif_written++;
    return hr;
}

static HRESULT rec_gif_flush(Rec *r, double end_ms)
{
    if (!r->gif_have_pending)
        return S_OK;
    double dur_cs = (end_ms - r->gif_start_ms) / 10.0 + r->gif_cs_err;
    int delay_cs = (int)(dur_cs + 0.5);
    if (delay_cs < 2)
        delay_cs = 2;
    if (delay_cs > 65535)
        delay_cs = 65535;
    r->gif_cs_err = dur_cs - delay_cs;
    return rec_gif_write_frame(r, r->gif_dirty, delay_cs);
}

/* GIF delays are at most 65535 centiseconds. Keep long still periods using
 * one-pixel continuation frames, without retaining or scanning another screen. */
static HRESULT rec_gif_hold(Rec *r, double elapsed_ms)
{
    while (r->gif_have_pending && elapsed_ms - r->gif_start_ms >= 600020.0) {
        double split = r->gif_start_ms + 600000.0;
        HRESULT hr = rec_gif_flush(r, split);
        if (FAILED(hr))
            return hr;
        r->gif_dirty = (RECT){0, 0, 1, 1};
        r->gif_start_ms = split;
    }
    return S_OK;
}

static HRESULT rec_gif_step(Rec *r, const uint32_t *pixels, double elapsed_ms)
{
    size_t bytes = (size_t)r->out_w * (size_t)r->out_h * 4;
    if (!r->gif_have_pending) {
        memcpy(r->gif_pending, pixels, bytes);
        r->gif_dirty = (RECT){0, 0, r->out_w, r->out_h};
        r->gif_start_ms = elapsed_ms;
        r->gif_have_pending = true;
        return S_OK;
    }
    HRESULT hr = rec_gif_hold(r, elapsed_ms);
    if (FAILED(hr))
        return hr;
    RECT dirty;
    if (!bgra_diff(r->gif_pending, pixels, r->out_w, r->out_h, &dirty))
        return S_OK;
    hr = rec_gif_flush(r, elapsed_ms);
    if (FAILED(hr))
        return hr;
    memcpy(r->gif_pending, pixels, bytes);
    r->gif_dirty = dirty;
    r->gif_start_ms = elapsed_ms;
    return S_OK;
}

static HRESULT rec_gif_finish(Rec *r, double end_ms)
{
    HRESULT hr = rec_gif_hold(r, end_ms);
    if (SUCCEEDED(hr))
        hr = rec_gif_flush(r, end_ms);
    r->gif_have_pending = false;
    return hr;
}

/* ---- Media Foundation H.264/WMV + optional AAC writer --------------------------- */

static UINT32 rec_bitrate(const Rec *r, RecOptions options)
{
    if (options.quality == REC_QUALITY_CUSTOM)
        return (UINT32)options.kbps * 1000;
    int64_t rate = (int64_t)r->out_w * r->out_h * options.fps / 10;
    UINT32 standard = (UINT32)CLAMPI(rate, 1000000, 40000000);
    if (options.quality == REC_QUALITY_SMALL)
        return standard / 2;
    return options.quality == REC_QUALITY_HIGH ? standard * 2 : standard;
}

static HRESULT rec_set_video_input(Rec *r, IMFMediaType *in)
{
    SYSTEM_INFO cpu;
    GetSystemInfo(&cpu);
    IMFAttributes *params = NULL;
    if (cpu.dwNumberOfProcessors > REC_ENCODER_THREADS && r->create_attributes &&
        SUCCEEDED(r->create_attributes(&params, 1))) {
        HRESULT hr = IMFAttributes_SetUINT32(params, &k_enc_threads, REC_ENCODER_THREADS);
        if (SUCCEEDED(hr))
            hr = IMFSinkWriter_SetInputMediaType(r->writer, r->vstream, in, params);
        IMFAttributes_Release(params);
        if (SUCCEEDED(hr))
            return hr;
    }
    return IMFSinkWriter_SetInputMediaType(r->writer, r->vstream, in, NULL);
}

static HRESULT rec_open_writer_try(Rec *r, const WCHAR *path, RecOptions options, bool with_audio)
{
    int fps = r->fps;
    IMFAttributes *attrs = NULL;
    IMFMediaType *vout = NULL, *vin = NULL, *aout = NULL, *ain = NULL;
    if (r->create_attributes && SUCCEEDED(r->create_attributes(&attrs, 2))) {
        IMFAttributes_SetUINT32(attrs, &k_rw_hw_transforms, 1);
        IMFAttributes_SetUINT32(attrs, &k_sw_disable_throttle, 1);
    }
    HRESULT hr = r->create_writer(path, NULL, attrs, &r->writer);
    if (attrs)
        IMFAttributes_Release(attrs);
    if (FAILED(hr))
        goto done;
    hr = r->create_media_type(&vout);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vout, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vout, &k_mt_subtype, r->format == REC_FORMAT_WMV ? &k_fmt_wmv3 : &k_fmt_h264);
    hr = IMFMediaType_SetUINT32(vout, &k_mt_bitrate, rec_bitrate(r, options));
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetUINT32(vout, &k_mt_interlace, 2);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vout, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vout, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(vout, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(vout, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = IMFSinkWriter_AddStream(r->writer, vout, &r->vstream);
    if (FAILED(hr))
        goto done;

    hr = r->create_media_type(&vin);
    if (FAILED(hr))
        goto done;
    IMFMediaType_SetGUID(vin, &k_mt_major, &k_mt_video);
    IMFMediaType_SetGUID(vin, &k_mt_subtype, &k_fmt_nv12);
    IMFMediaType_SetUINT32(vin, &k_mt_interlace, 2);
    IMFMediaType_SetUINT32(vin, &k_mt_stride, (UINT32)r->out_w);
    IMFMediaType_SetUINT32(vin, &k_mt_indep, 1);
    IMFMediaType_SetUINT32(vin, &k_mt_fixed, 1);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_size, ((UINT64)r->out_w << 32) | (UINT32)r->out_h);
    IMFMediaType_SetUINT64(vin, &k_mt_frame_rate, ((UINT64)fps << 32) | 1);
    IMFMediaType_SetUINT64(vin, &k_mt_par, (1ULL << 32) | 1);
    IMFMediaType_SetUINT32(vin, &k_mt_yuv_matrix, MFVideoTransferMatrix_BT709);
    IMFMediaType_SetUINT32(vin, &k_mt_nominal_range, MFNominalRange_16_235);
    hr = rec_set_video_input(r, vin);
    if (FAILED(hr))
        goto done;

    if (with_audio) {
        hr = r->create_media_type(&aout);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(aout, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(aout, &k_mt_subtype, &k_fmt_aac);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(aout, &k_mt_aud_avg, 24000); /* 192 kbps */
        IMFMediaType_SetUINT32(aout, &k_mt_aac_pt, 0);
        hr = IMFSinkWriter_AddStream(r->writer, aout, &r->astream);
        if (FAILED(hr))
            goto done;

        hr = r->create_media_type(&ain);
        if (FAILED(hr))
            goto done;
        IMFMediaType_SetGUID(ain, &k_mt_major, &k_mt_audio);
        IMFMediaType_SetGUID(ain, &k_mt_subtype, &k_fmt_pcm);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_ch, 2);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_rate, REC_AUD_RATE);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_bits, 16);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_align, 4);
        IMFMediaType_SetUINT32(ain, &k_mt_aud_avg, REC_AUD_RATE * 4);
        hr = IMFSinkWriter_SetInputMediaType(r->writer, r->astream, ain, NULL);
        if (FAILED(hr))
            goto done;
    }

    hr = IMFSinkWriter_BeginWriting(r->writer);
    if (SUCCEEDED(hr))
        r->audio_on = with_audio;
done:
    if (ain) IMFMediaType_Release(ain);
    if (aout) IMFMediaType_Release(aout);
    if (vin) IMFMediaType_Release(vin);
    if (vout) IMFMediaType_Release(vout);
    if (FAILED(hr) && r->writer) {
        IMFSinkWriter_Release(r->writer);
        r->writer = NULL;
    }
    return hr;
}

static HRESULT rec_write_video(Rec *r, LONGLONG ts)
{
    const DWORD len = (DWORD)((size_t)r->out_w * (size_t)r->out_h * 3 / 2);
    /* Allocate a sample per frame: async encoders retain submitted buffers until encoded. */
    IMFSample *sample = NULL;
    IMFMediaBuffer *buffer = NULL;
    HRESULT hr = r->create_sample(&sample);
    if (SUCCEEDED(hr))
        hr = r->create_memory_buffer(len, &buffer);
    if (SUCCEEDED(hr)) {
        BYTE *p = NULL;
        hr = IMFMediaBuffer_Lock(buffer, &p, NULL, NULL);
        if (SUCCEEDED(hr)) {
            memcpy(p, r->nv12, len);
            IMFMediaBuffer_Unlock(buffer);
            hr = IMFMediaBuffer_SetCurrentLength(buffer, len);
        }
    }
    if (SUCCEEDED(hr))
        hr = IMFSample_AddBuffer(sample, buffer);
    if (SUCCEEDED(hr))
        hr = IMFSample_SetSampleTime(sample, ts);
    if (SUCCEEDED(hr))
        hr = IMFSample_SetSampleDuration(sample, 10000000LL / r->fps);
    if (SUCCEEDED(hr))
        hr = IMFSinkWriter_WriteSample(r->writer, r->vstream, sample);
    if (buffer) IMFMediaBuffer_Release(buffer);
    if (sample) IMFSample_Release(sample);
    return hr;
}

static void rec_audio_pump(Rec *r, double elapsed_ms, bool paused, bool muted)
{
    if (!r->audio_on)
        return;
    int lost = rec_aud_src_drain(&r->aud_sys, paused || muted) ? REC_AUD_SYS : 0;
    if (rec_aud_src_drain(&r->aud_mic, paused || muted))
        lost |= REC_AUD_MIC;
    if (lost) {
        r->lost_audio |= lost;
        r->active_audio &= ~lost;
        if (r->notify_wnd)
            PostMessageW(r->notify_wnd, REC_WM_AUDIO_LOST, r->lost_audio, r->active_audio);
    }
    if (paused)
        return;
    while ((double)(r->aud_written + REC_AUD_CHUNK) * 1000.0 / (double)REC_AUD_RATE <= elapsed_ms) {
        int16_t mix[REC_AUD_CHUNK * 2];
        if (muted) {
            memset(mix, 0, sizeof mix);
        } else {
            for (int i = 0; i < REC_AUD_CHUNK; i++) {
                int16_t sl = 0, sr = 0, ml = 0, mr = 0;
                rec_aud_pop(&r->aud_sys, &sl, &sr);
                rec_aud_pop(&r->aud_mic, &ml, &mr);
                mix[i * 2] = (int16_t)CLAMPI((int)sl + (int)ml, -32768, 32767);
                mix[i * 2 + 1] = (int16_t)CLAMPI((int)sr + (int)mr, -32768, 32767);
            }
        }
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer = NULL;
        HRESULT hr = r->create_sample(&sample);
        if (SUCCEEDED(hr))
            hr = r->create_memory_buffer(sizeof mix, &buffer);
        if (SUCCEEDED(hr)) {
            BYTE *p = NULL;
            if (SUCCEEDED(IMFMediaBuffer_Lock(buffer, &p, NULL, NULL))) {
                memcpy(p, mix, sizeof mix);
                IMFMediaBuffer_Unlock(buffer);
                if (SUCCEEDED(IMFMediaBuffer_SetCurrentLength(buffer, sizeof mix)) &&
                    SUCCEEDED(IMFSample_AddBuffer(sample, buffer))) {
                    LONGLONG ts = r->aud_written * 10000000LL / REC_AUD_RATE;
                    IMFSample_SetSampleTime(sample, ts);
                    IMFSample_SetSampleDuration(sample, (LONGLONG)REC_AUD_CHUNK * 10000000LL / REC_AUD_RATE);
                    IMFSinkWriter_WriteSample(r->writer, r->astream, sample);
                }
            }
        }
        if (buffer) IMFMediaBuffer_Release(buffer);
        if (sample) IMFSample_Release(sample);
        r->aud_written += REC_AUD_CHUNK;
    }
}

static HRESULT rec_hdr_pixels(Rec *r, const D3D11_MAPPED_SUBRESOURCE *map, RecPixels *pixels)
{
    int w = (int)(r->crop.right - r->crop.left), h = (int)(r->crop.bottom - r->crop.top);
    if (r->capture_format == DXGI_FORMAT_B8G8R8A8_UNORM) {
        if (r->masked) {
            *pixels = screen_pixels(r, map->pData, (int)map->RowPitch);
        } else {
            if (!r->gdi.px && !img_create(&r->gdi, r->out_w, r->out_h))
                return E_OUTOFMEMORY;
            if (!rec_read_alternate(r))
                return E_FAIL;
            *pixels = (RecPixels){r->gdi.px, 1, r->out_w};
        }
        return S_OK;
    }
    if (!r->masked && !r->hdr_verified) {
        ULONGLONG now = GetTickCount64();
        if (r->hdr_gdi || !r->blank_checked || now - r->blank_checked >= 1000) {
            r->blank_checked = now;
            if (!r->hdr_gdi && !shot_hdr_blank(map->pData, map->RowPitch, w, h)) {
                r->hdr_verified = true;
            } else {
                if (!r->gdi.px && !img_create(&r->gdi, r->out_w, r->out_h))
                    return E_OUTOFMEMORY;
                if (rec_read_alternate(r)) {
                    /* Keep a genuinely black frame. Switch only when the alternate capture has color. */
                    if (!r->hdr_gdi) {
                        size_t n = (size_t)r->out_w * r->out_h;
                        for (size_t i = 0; i < n; i++)
                            if (r->gdi.px[i] & 0xffffffu) {
                                r->hdr_gdi = true;
                                break;
                            }
                    }
                    if (r->hdr_gdi) {
                        *pixels = (RecPixels){r->gdi.px, 1, r->out_w};
                        return S_OK;
                    }
                }
            }
        }
    }
    if (!r->hdr_bgra)
        r->hdr_bgra = mem_alloc((size_t)w * h * sizeof *r->hdr_bgra);
    if (!r->hdr_bgra || !shot_scrgb_to_bgra(&r->transfer, r->hdr_bgra, w, map->pData, map->RowPitch, w, h, r->white))
        return E_OUTOFMEMORY;
    *pixels = screen_pixels(r, (const BYTE *)r->hdr_bgra, w * 4);
    return S_OK;
}

/* The DIB is already writable. A staged DXGI frame can feed NV12 directly
 * with its native pitch and orientation when no decoration is requested. */
static HRESULT rec_prepare_pixels(Rec *r, const CURSORINFO *cursor, bool clicks, double now, double elapsed)
{
    bool gif = r->format == REC_FORMAT_GIF;
    bool mapped = !r->gdi_mode;
    int top = 0, bottom = r->out_h;
    D3D11_MAPPED_SUBRESOURCE map;
    RecPixels pixels = {r->gdi.px, 1, r->out_w};
    uint32_t *draw = r->gdi.px;
    HRESULT hr = S_OK;
    if (mapped) {
        if (!r->staging_ready)
            return S_FALSE;
        hr = ID3D11DeviceContext_Map(r->ctx, (ID3D11Resource *)r->staging, 0, D3D11_MAP_READ, 0, &map);
        if (FAILED(hr))
            return hr;
        if (r->white) {
            hr = rec_hdr_pixels(r, &map, &pixels);
            if (FAILED(hr)) {
                ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
                return hr;
            }
        } else {
            pixels = screen_pixels(r, map.pData, (int)map.RowPitch);
        }
        if (cursor->hCursor || clicks || (gif && (pixels.dx != 1 || pixels.dy != r->out_w))) {
            if (!r->scratch)
                r->scratch = mem_alloc((size_t)r->out_w * r->out_h * sizeof *r->scratch);
            if (!r->scratch) {
                ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
                return E_OUTOFMEMORY;
            }
            bgra_copy(r, pixels);
            draw = r->scratch;
            pixels = (RecPixels){draw, 1, r->out_w};
        }
    }
    if (clicks)
        rec_ripple_draw(r, draw, now);
    if (cursor->hCursor)
        rec_cursor_composite(r, draw, cursor);
    if (!mapped) {
        /* GDI refreshed its DIB this tick. Compare after pointer composition so
         * a still cursor does not create a false change. GIF already caches BGRA. */
        if (gif && r->gif_have_pending && rec_same_rgb(pixels.base, r->gif_pending, (size_t)r->out_w * r->out_h))
            return rec_gif_hold(r, elapsed);
        if (!gif && r->gdi_previous_valid &&
            !rec_changed_rows(pixels.base, r->gdi_previous.px, r->out_w, &top, &bottom))
            return S_OK;
        r->gdi_previous_valid = r->gdi_previous.px != NULL;
    }
    if (gif)
        hr = rec_gif_step(r, pixels.base, elapsed);
    else
        bgra_to_nv12(r, pixels, top, bottom);
    if (mapped)
        ID3D11DeviceContext_Unmap(r->ctx, (ID3D11Resource *)r->staging, 0);
    return hr;
}

/* ---- lifecycle & session loop --------------------------------------------------- */

static HRESULT rec_close(Rec *r)
{
    HRESULT result = S_OK;
    if (r->writer) {
        HRESULT hr = IMFSinkWriter_Finalize(r->writer);
        if (FAILED(hr)) {
            rec_log(L"finalize", hr);
            result = hr;
        }
        IMFSinkWriter_Release(r->writer);
        r->writer = NULL;
    }
    if (r->genc) {
        if (r->gif_written) {
            HRESULT hr = IWICBitmapEncoder_Commit(r->genc);
            if (FAILED(hr)) {
                rec_log(L"gif_commit", hr);
                if (SUCCEEDED(result))
                    result = hr;
            }
        }
        IWICBitmapEncoder_Release(r->genc);
        r->genc = NULL;
    }
    if (r->gstream) { IWICStream_Release(r->gstream); r->gstream = NULL; }
    if (r->wic) { IWICImagingFactory_Release(r->wic); r->wic = NULL; }
    rec_aud_src_close(&r->aud_sys);
    rec_aud_src_close(&r->aud_mic);
    rec_release_display(r);
    mem_free(r->hdr_bgra);
    mem_free(r->scratch);
    mem_free(r->gif_pending);
    mem_free(r->gif_tile);
    mem_free(r->gif_map);
    mem_free(r->nv12);
    r->scratch = r->gif_pending = NULL;
    r->gif_tile = r->gif_map = NULL;
    r->gif_tile_cap = 0;
    r->nv12 = NULL;
    img_destroy(&r->cur.image);
    if (r->mf_started && r->mf_shutdown) r->mf_shutdown();
    if (r->com_owned && r->co_uninit) r->co_uninit();
    if (r->mfreadwrite) FreeLibrary(r->mfreadwrite);
    if (r->mfplat) FreeLibrary(r->mfplat);
    if (r->d3d11) FreeLibrary(r->d3d11);
    if (r->dxgi) FreeLibrary(r->dxgi);
    if (r->ole32) FreeLibrary(r->ole32);
    return result;
}

static HRESULT rec_open(Rec *r, const RecParams *p)
{
    memset(r, 0, sizeof *r);
    r->format = p->format;
    r->fps = rec_fps_for_format(r->format, p->options.fps);
    r->ole32 = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->dxgi = LoadLibraryExW(L"dxgi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    r->d3d11 = LoadLibraryExW(L"d3d11.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!r->ole32)
        return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
    PFN_CoInitializeEx co_init = (PFN_CoInitializeEx)(void *)GetProcAddress(r->ole32, "CoInitializeEx");
    r->co_uninit = (PFN_CoUninitialize)(void *)GetProcAddress(r->ole32, "CoUninitialize");
    r->co_create = (PFN_CoCreateInstance)(void *)GetProcAddress(r->ole32, "CoCreateInstance");
    r->co_free = (PFN_CoTaskMemFree)(void *)GetProcAddress(r->ole32, "CoTaskMemFree");
    if (r->dxgi)
        r->create_factory = (PFN_CreateDXGIFactory1)(void *)GetProcAddress(r->dxgi, "CreateDXGIFactory1");
    if (r->d3d11)
        r->create_device = (PFN_D3D11CreateDevice)(void *)GetProcAddress(r->d3d11, "D3D11CreateDevice");
    if (!co_init || !r->co_uninit || !r->co_create)
        return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);

    HRESULT hr = co_init(NULL, COINIT_MULTITHREADED);
    r->com_owned = hr == S_OK || hr == S_FALSE;
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return hr;

    if (r->format != REC_FORMAT_GIF) {
        r->mfplat = LoadLibraryExW(L"mfplat.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        r->mfreadwrite = LoadLibraryExW(L"mfreadwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!r->mfplat || !r->mfreadwrite)
            return HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        PFN_MFStartup mf_start = (PFN_MFStartup)(void *)GetProcAddress(r->mfplat, "MFStartup");
        r->mf_shutdown = (PFN_MFShutdown)(void *)GetProcAddress(r->mfplat, "MFShutdown");
        r->create_attributes =
            (PFN_MFCreateAttributes)(void *)GetProcAddress(r->mfplat, "MFCreateAttributes");
        r->create_media_type = (PFN_MFCreateMediaType)(void *)GetProcAddress(r->mfplat, "MFCreateMediaType");
        r->create_memory_buffer = (PFN_MFCreateMemoryBuffer)(void *)GetProcAddress(r->mfplat, "MFCreateMemoryBuffer");
        r->create_sample = (PFN_MFCreateSample)(void *)GetProcAddress(r->mfplat, "MFCreateSample");
        r->create_writer =
            (PFN_MFCreateSinkWriterFromURL)(void *)GetProcAddress(r->mfreadwrite, "MFCreateSinkWriterFromURL");
        if (!mf_start || !r->mf_shutdown || !r->create_media_type || !r->create_memory_buffer ||
            !r->create_sample || !r->create_writer)
            return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        hr = mf_start(REC_MF_VERSION, 0);
        if (FAILED(hr))
            return hr;
        r->mf_started = true;
    }

    POINT mid = {p->region.left + (p->region.right - p->region.left) / 2,
                 p->region.top + (p->region.bottom - p->region.top) / 2};
    r->scale = dpi_scale_at(mid);
    if (r->scale < 1.f)
        r->scale = 1.f;
    r->mon = MonitorFromRect(&p->region, MONITOR_DEFAULTTONEAREST);
    r->region = p->region;
    hr = rec_open_capture(r);
    if (FAILED(hr))
        return hr;

    if (r->format == REC_FORMAT_GIF && (r->out_w > 65535 || r->out_h > 65535))
        return E_INVALIDARG;

    size_t npx = (size_t)r->out_w * (size_t)r->out_h;
    if (r->format == REC_FORMAT_GIF) {
        r->gif_pending = mem_alloc(npx * 4);
        if (!r->gif_pending)
            return E_OUTOFMEMORY;
        return rec_gif_open(r, p->path);
    }

    r->nv12 = mem_alloc(npx * 3 / 2);
    if (!r->nv12)
        return E_OUTOFMEMORY;
    bool want_aud = r->format == REC_FORMAT_MP4 && rec_aud_open(r, p->audio);
    RecOptions opts = p->options;
    opts.fps = r->fps;
    hr = rec_open_writer_try(r, p->path, opts, want_aud);
    if (FAILED(hr) && want_aud) {
        rec_aud_src_close(&r->aud_sys);
        rec_aud_src_close(&r->aud_mic);
        DeleteFileW(p->path);
        hr = rec_open_writer_try(r, p->path, opts, false);
    }
    return hr;
}

/* Wait until the next frame or a control event using a high-resolution timer. */
static void rec_wait(HANDLE stop, HANDLE changed, HANDLE timer, double ms)
{
    HANDLE handles[3];
    int n = 0;
    if (stop) handles[n++] = stop;
    if (changed) handles[n++] = changed;
    if (ms < 0) {
        if (n)
            WaitForMultipleObjects((DWORD)n, handles, FALSE, INFINITE);
        else
            Sleep(10);
        return;
    }
    if (timer) {
        LARGE_INTEGER due = {.QuadPart = -(LONGLONG)(ms * 10000.0) - 1};
        if (SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) {
            handles[n++] = timer;
            WaitForMultipleObjects((DWORD)n, handles, FALSE, INFINITE);
            return;
        }
    }
    if (n)
        WaitForMultipleObjects((DWORD)n, handles, FALSE, (DWORD)ms + 1);
    else
        Sleep((DWORD)ms + 1);
}

HRESULT rec_session_run(const RecParams *p, HANDLE stop, HANDLE pause, HANDLE changed, int max_ms,
                        HWND notify_wnd, RecOutput *output,
                        unsigned *out_written, HRESULT *out_close_hr)
{
    if (out_written) *out_written = 0;
    if (out_close_hr) *out_close_hr = S_OK;

    Rec r;
    HRESULT hr = rec_open(&r, p);
    if (FAILED(hr)) {
        rec_log(L"open", hr);
        (void)rec_close(&r);
        DeleteFileW(p->path);
        return hr;
    }
    if (!EqualRect(&r.region, &p->region)) {
        (void)rec_close(&r);
        DeleteFileW(p->path);
        return E_ABORT;
    }
    /* An AAC writer can have just one of the two requested capture clients. */
    r.active_audio = r.audio_on ? (r.aud_sys.cap ? REC_AUD_SYS : 0) | (r.aud_mic.cap ? REC_AUD_MIC : 0) : REC_AUD_OFF;
    r.notify_wnd = notify_wnd;
    if (notify_wnd)
        PostMessageW(notify_wnd, REC_WM_STARTED, r.active_audio, 0);

    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_MODIFY_STATE | SYNCHRONIZE);
    double start = now_ms(), paused_at = 0, paused_total = 0, retry_at = 0;
    CURSORINFO previous_cursor = {sizeof previous_cursor};
    bool previous_ripples = false;
    int last = -1;
    unsigned written = 0;
    bool have = false, paused = false, last_masked = false;
    r.btn_l = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    r.btn_r = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

    for (;;) {
        bool stopping = stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0;
        if (stopping)
            break;
        bool want_paused = pause && WaitForSingleObject(pause, 0) == WAIT_OBJECT_0;
        double now = now_ms();
        if (want_paused != paused) {
            if (want_paused)
                paused_at = now;
            else
                paused_total += now - paused_at;
            paused = want_paused;
        }
        bool muted = p->mute && InterlockedCompareExchange((volatile LONG *)p->mute, 0, 0) != 0;
        if (paused) {
            rec_audio_pump(&r, now - start - paused_total, true, muted);
            rec_wait(stop, changed, timer, r.audio_on ? 20.0 : -1.0);
            continue;
        }
        double elapsed = now - start - paused_total;
        if (max_ms > 0 && elapsed >= max_ms)
            break;
        if (have)
            rec_audio_pump(&r, elapsed, false, muted);

        int frame = (int)(elapsed * r.fps / 1000.0);
        if (frame <= last) {
            double delay = (last + 1.0) * 1000.0 / r.fps - elapsed;
            if (r.audio_on && delay > 15.0)
                delay = 15.0;
            rec_wait(stop, changed, timer, MAXI(0.0, delay));
            continue;
        }
        bool got = false;
        hr = (r.gdi_mode || r.dupl) ? rec_grab(&r, have ? 0 : 100, &got) : DXGI_ERROR_ACCESS_LOST;
        if (hr == DXGI_ERROR_ACCESS_LOST) {
            /* A new duplication can open successfully but immediately lose access
             * on every AcquireNextFrame. Try DXGI once, then keep the GDI session. */
            bool use_gdi = retry_at && r.dupl && !r.staging_ready;
            if (use_gdi || now_ms() >= retry_at) {
                retry_at = now_ms() + 250;
                if (use_gdi)
                    rec_log(L"Reopened DXGI still lost access; trying alternate capture", hr);
                HRESULT reopened = rec_reopen(&r, use_gdi);
                if (reopened == E_ABORT || (SUCCEEDED(reopened) && r.gdi_mode && last_masked)) {
                    hr = E_ABORT;
                    break;
                }
                if (SUCCEEDED(reopened))
                    continue; /* wait for valid pixels from the new source */
            }
            if (!have) {
                rec_wait(stop, changed, timer, 10.0);
                continue;
            }
            hr = S_OK;
        }
        if (FAILED(hr))
            break;
        if (got) {
            have = true;
            last_masked = r.masked;
        }
        if (!have) {
            rec_wait(stop, changed, timer, 10.0);
            continue;
        }
        if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
            break;

        bool show_cur = !p->cursor || InterlockedCompareExchange((volatile LONG *)p->cursor, 0, 0) != 0;
        CURSORINFO cursor = rec_cursor_sample(&r, show_cur);
        bool cursor_changed = cursor.hCursor != previous_cursor.hCursor ||
                              (cursor.hCursor && (cursor.ptScreenPos.x != previous_cursor.ptScreenPos.x ||
                                                  cursor.ptScreenPos.y != previous_cursor.ptScreenPos.y));
        bool ripples = p->click_fx && rec_ripple_update(&r, show_cur, now);
        bool check_blank = r.white && r.capture_format == DXGI_FORMAT_R16G16B16A16_FLOAT &&
                           !r.hdr_verified && !r.masked &&
                           (r.hdr_gdi || GetTickCount64() - r.blank_checked >= 1000);
        if (got || check_blank || cursor_changed || ripples || previous_ripples) {
            hr = rec_prepare_pixels(&r, &cursor, ripples, now, elapsed);
            if (hr == S_OK) {
                previous_cursor = cursor;
                previous_ripples = ripples;
            }
        } else if (r.format == REC_FORMAT_GIF) {
            hr = rec_gif_hold(&r, elapsed);
        }
        if (SUCCEEDED(hr) && r.format != REC_FORMAT_GIF) {
            hr = rec_write_video(&r, (LONGLONG)frame * 10000000LL / r.fps);
            if (SUCCEEDED(hr))
                written++;
        }
        if (FAILED(hr))
            break;
        last = frame;
    }

    if (timer)
        CloseHandle(timer);
    if (r.format == REC_FORMAT_GIF) {
        if (SUCCEEDED(hr) || hr == E_ABORT) {
            double end_elapsed = (paused ? paused_at : now_ms()) - start - paused_total;
            if (max_ms > 0 && end_elapsed > (double)max_ms)
                end_elapsed = (double)max_ms;
            HRESULT fhr = rec_gif_finish(&r, end_elapsed);
            if (FAILED(fhr) && SUCCEEDED(hr))
                hr = fhr;
        }
        written = r.gif_written;
    }
    if (SUCCEEDED(hr) && !written)
        hr = E_FAIL;
    if (FAILED(hr))
        rec_log(L"run", hr);

    if (output) {
        output->requested_audio = p->audio;
        output->active_audio = r.active_audio;
        output->lost_audio = r.lost_audio;
    }
    HRESULT close_hr = rec_close(&r);
    if (out_written) *out_written = written;
    if (out_close_hr) *out_close_hr = close_hr;
    return hr;
}
