/* The overlay's constants and the layout of its state and of the capture
 * structures (Shot, Tile, ShotShow), shared by the ov_*.S parts and shot.S.
 * Offsets and sizes in bytes; <PREFIX>_BYTES is a structure's size. When a
 * structure changes, change it here and in every part that uses it. */

/* Eight editable annotation colors, in the original toolbar order. */
#define OV_DEFAULT_COLORS 0xE53935, 0xFB8C00, 0xFDD835, 0x43A047, 0x1E88E5, 0x8E24AA, 0x000000, 0xFFFFFF

/* Exit sources shared by the assembly overlay and the confirmation dialog. */
#define LEAVE_ESC    1
#define LEAVE_RIGHT  2
#define LEAVE_CLOSE  3

/* constants */
#define BAND_H                       64
#define MAG_COLS                     25
#define MAG_ROWS                     19
#define TIMER_TIP                    1
#define TIMER_CARET                  2
#define WM_APP_SNAP_READY            (WM_APP + 5) /* from snap.c's thread: elements were found */
#define WM_APP_PRESENT_LOST          (WM_APP + 9) /* move this capture to the GDI window */
#define ACCENT                       0x1A8CFF
#define MAX_WINS                     1024
#define MAX_CHAIN                    16
#define DETECT_CONTROLS              0 /* what is offered under the mouse: windows and their child windows, */
#define DETECT_WINDOWS               1 /* whole windows only, */
#define DETECT_ELEMENTS              2 /* or the elements UI Automation knows too (snap.c) */
#define TEXT_MAX                     20000
#define PH_SELECT                    1
#define PH_EDIT                      2
#define T_NONE                       0
#define T_RECT                       1
#define T_ELLIPSE                    2
#define T_LINE                       3
#define T_ARROW                      4
#define T_PEN                        5
#define T_MARKER                     6
#define T_MOSAIC                     7
#define T_TEXT                       8
#define T_NUMBER                     9
#define T_SPOT                       10
#define T_LENS                       11
#define T_STAR                       12
#define T_LAST                       T_STAR /* the tools are T_RECT .. T_LAST */
#define T_COUNT                      13
#define MORE_TOOLS                   ((1 << T_ELLIPSE) | (1 << T_LINE) | (1 << T_MARKER) | (1 << T_NUMBER) | (1 << T_SPOT) | (1 << T_LENS))
#define DR_NONE                      0
#define DR_MOVE                      1
#define DR_RESIZE                    2
#define DR_DRAW                      3
#define DR_BUTTON                    4
#define DR_AMOVE                     5
#define DR_AGRAB                     6
#define DR_BAR                       9
#define DR_ROTATE                    10
#define DR_SLIDER                    8
#define DR_TSEL                      7 /* selecting in the text being typed */
#define EDGE_L                       1
#define EDGE_T                       2
#define EDGE_R                       4
#define EDGE_B                       8
#define END_A                        16
#define END_B                        32
#define OP_ADD                       0
#define OP_DEL                       1
#define OP_EDIT                      2
#define OP_FRONT                     3
#define OP_BACK                      4
#define B_UNDO                       20
#define B_REDO                       21
#define B_PIN                        22
#define B_SAVE                       23
#define B_CLOSE                      24
#define B_OK                         25
#define B_OCR                        26
#define B_OCRCOPY                    27
#define B_LONG                       28
#define B_FRONT                      29    /* in the property bar, with B_BACK */
#define B_BACK                       30
#define B_REC                        31
#define B_GIF                        32
#define B_LAST                       B_GIF /* the commands are B_UNDO .. B_LAST */
#define B_MORE                       33
#define B_VARIANTS                   34 /* wide type selector after the size controls */
#define TB_ITEMS                     20 /* main row entries including separators */
#define B_SIZE                       40
#define B_FINE                       58
#define B_RANDOM_MOSAIC              59
#define SLIDER_UNITS                 3
#define LENS_SLIDER_UNITS            8
#define LENS_ONE                     1000  /* fixed-point optical zoom */
#define LENS_STEP                    (LENS_ONE / 10)
#define LENS_DEFAULT                 (3 * LENS_ONE)
#define LENS_NO_ROOM                 (-1)  /* a committed sample with no space for a 1x copy */
#define BAR_ITEM_CAP                 (TB_ITEMS + 20)
#define B_COLOR                      50
#define B_SAMPLE                     61 /* pick an annotation color from the screenshot */
#define B_FILL                       62 /* outline, solid fill, fill with a separate stroke */
#define B_OPACITY                    65 /* highlighter opacity */
#define B_TEXT_BOLD                  66 /* text annotation styles */
#define B_TEXT_ITALIC                67
#define B_TEXT_SHADOW                68
#define B_STYLE_LAST                 B_TEXT_SHADOW
#define TEXT_BOLD                    1
#define TEXT_ITALIC                  2
#define TEXT_SHADOW                  4
#define TEXT_FONT_MASK               (TEXT_BOLD | TEXT_ITALIC)
#define TEXT_STYLE_MASK              (TEXT_BOLD | TEXT_ITALIC | TEXT_SHADOW)
#define ACT_COPY                     0
#define ACT_SAVE                     1
#define ACT_PIN                      2
#define ACT_OCR                      3
#define ACT_LONG                     4
#define ACT_RECORD                   5
#define ACT_GIF                      6
#define SHOT_MAX_TILES               16

/* Tile */
#define TILE_RC                      0
#define TILE_BITS                    16
#define TILE_PITCH                   24
#define TILE_SCALE                   28
#define TILE_TEX                     32
#define TILE_CTX                     40
#define TILE_GDI                     48
#define TILE_BYTES                   88

/* Shot */
#define SHOT_VX                      0
#define SHOT_VY                      4
#define SHOT_VW                      8
#define SHOT_VH                      12
#define SHOT_TILE                    16
#define SHOT_NTILE                   1424
#define SHOT_GAPS                    1428
#define SHOT_NDXGI                   1432
#define SHOT_GRAB_MS                 1440
#define SHOT_BYTES                   1448

/* ShotShow */
#define SHOW_HWND                    0
#define SHOW_X                       8
#define SHOW_Y                       12
#define SHOW_W                       16
#define SHOW_H                       20
#define SHOW_POKE                    24
#define SHOW_BYTES                   32

/* Anno */
#define AN_TOOL                      0
#define AN_COLOR                     4
#define AN_SIZE                      8
#define AN_CUSTOM                    12    /* byte: size chosen independently of the presets */
#define AN_PT                        16
#define AN_NPT                       24
#define AN_CAP                       28
#define AN_TEXT                      32
#define AN_NTEXT                     40
#define AN_NUM                       44
#define AN_MOSAIC_SEED               AN_NUM /* mosaic only: zero for ordinary pixelation */
#define AN_FILL                      AN_NUM /* rectangle/ellipse only; shares the number tool's field */
#define AN_BYTES                     48

/* Op */
#define OPR_KIND                     0
#define OPR_IDX                      4
#define OPR_A                        8
#define OPR_BYTES                    56

/* Visual */
#define VIS_S                        0
#define VIS_BRIGHT                   4
#define VIS_HANDLES                  20
#define VIS_LABEL                    24
#define VIS_LABEL_TEXT               40
#define VIS_MAG                      120
#define VIS_MAG_PT                   136
#define VIS_MAG_HEX                  144
#define VIS_STYLE                    146   /* word: style and custom color changes */
#define VIS_TB                       148
#define VIS_PB                       164
#define VIS_TIP                      180
#define VIS_PB_RUNS                  196   /* what the property bar holds (PB_*, ov_paint.S) */
#define VIS_GROUP_REV                198   /* grouped icons in this visual */
#define VIS_TB_KEY                   200
#define VIS_ACT                      208
#define VIS_ACT_VER                  224
#define VIS_CANVAS_VER               228
#define VIS_CRECT                    232
#define VIS_BYTES                    248
#define TBKEY_PROP_TOOL              35
#define TBKEY_RANDOM_MOSAIC          39
#define TBKEY_SIZE                   48    /* high word: slider value, in source pixels */
#define TBKEY_FOCUS                  40

/* Item */
#define ITEM_ID                      0
#define ITEM_RC                      4
#define ITEM_BYTES                   20

/* Win */
#define WIN_H                        0
#define WIN_RC                       8
#define WIN_BYTES                    24

/* OvState */
#define OV_HWND                      0
#define OV_DAEMON                    8
#define OV_HWND_GDI                  16
#define OV_HWND_DC                   24
#define OV_DC                        32
#define OV_PIXELS                    33
#define OV_TILE_GPU                  34
#define OV_HIMC                      56
#define OV_MDC                       64
#define OV_ACTIVE                    72
#define OV_SHOT                      80
#define OV_BAND                      1528
#define OV_CANVAS                    1568
#define OV_CANVAS_OK                 1608
#define OV_CRECT                     1612
#define OV_CANVAS_VER                1628
#define OV_ACT_VER                   1632
#define OV_WIN                       1640
#define OV_NWIN                      1648
#define OV_CHAIN                     1652
#define OV_NCHAIN                    1908
#define OV_LEVEL                     1912
#define OV_PHASE                     1916
#define OV_CUR                       1920
#define OV_LDOWN                     1928
#define OV_RUBBER                    1929
#define OV_DETECT                    1930 /* DETECT_*: a setting, written by apply_config */
#define OV_DOWN                      1932
#define OV_HL                        1940
#define OV_SEL                       1956
#define OV_DRAG                      1972
#define OV_EDGES                     1976
#define OV_BTN_DOWN                  1980
#define OV_SEL0                      1984
#define OV_DRAG0                     2000
#define OV_TOOL                      2008
#define OV_SIZE_IDX                  2012
#define OV_COLOR_IDX                 2016
#define OV_ANN                       2024
#define OV_NANN                      2032
#define OV_ANN_CAP                   2036
#define OV_OPS                       2040
#define OV_NOPS                      2048
#define OV_NOPS_ALL                  2052
#define OV_OPS_CAP                   2056
#define OV_PICK                      2060
#define OV_GRAB                      2064
#define OV_ORIG                      2072
#define OV_NUDGING                   2120
#define OV_ACT                       2128
#define OV_HAS_ACT                   2176
#define OV_TE                        2184
#define OV_TE_ON                     2184
#define OV_TE_CUSTOM                 2185  /* byte: text editing retains the size mode */
#define OV_TE_STYLE                  2186  /* byte: TEXT_* bits while typing */
#define OV_TE_POS                    2188
#define OV_TE_CARET                  2196 /* WORD: the caret, in WCHARs of buf */
#define OV_TE_ANCHOR                 2198 /* WORD: the selection's other end (= caret: none) */
#define OV_TE_BUF                    2200
#define OV_TE_LEN                    2208
#define OV_TE_CAP                    2212
#define OV_TE_PX                     2216
#define OV_TE_COLOR                  2220
#define OV_TE_EDIT1                  2224
#define OV_TE_CARET_OFF              2228
#define OV_HOVER                     2232
#define OV_TIP                       2236
#define OV_HEX                       2240
#define OV_PICKER                    2241 /* PH_SELECT: the color picker, not a selection */
#define OV_PICK_SKIP                 2242 /* the picker's second click of a double click */
#define OV_PICK_SMALL                2243 /* the picker samples a small BitBlt tile */
#define OV_S                         2244
#define OV_FONT_S                    2248
#define OV_FONT_UI                   2256
#define OV_FONTS                     2264
#define OV_FONTS_PX                  2264
#define OV_FONTS_BOLD                2268
#define OV_FONTS_F                   2272
#define OV_FBUF                      2360
#define OV_FBUF_CAP                  2368
#define OV_VIS                       2376
#define OV_RELEASING                 2624
#define OV_T                         2632
#define OV_T_ENUM                    2672
#define OV_T_VISIBLE                 2680
#define OV_C_CROSS                   2688
#define OV_C_ARROW                   2696
#define OV_C_MOVE                    2704
#define OV_C_IBEAM                   2712
#define OV_C_WE                      2720
#define OV_C_NS                      2728
#define OV_C_NWSE                    2736
#define OV_C_NESW                    2744
#define OV_PICK_MON                  2752 /* the picker's monitor, client coordinates */
#define OV_SELECT_ACTION             2768 /* byte: ACT_LONG / ACT_RECORD / ACT_GIF after selecting, otherwise edit */
#define OV_FINISHING                 2769 /* byte: an output action is in progress */
#define OV_STARTING                  2770 /* byte: the overlay is preparing the first frame */
#define OV_PRESENT_LOST              2771 /* byte: a GDI recovery has been queued */
#define OV_SESSION                   2772 /* dword: changes when a new overlay becomes active */
#define OV_KEY_FOCUS                 2776 /* toolbar item id or zero */
#define OV_STYLE_PICK                2780 /* byte: sampling target slot + 1, zero when idle */
#define OV_STYLE_SKIP                2781 /* byte: consume the sampler double-click */
#define OV_RECENT_BRUSH              2782 /* byte: most recently drawn brush is eligible for a type change */
#define COMMIT_RECENT_BRUSH             2 /* finish a brush without selection handles */
#define OV_FILL                      2784 /* default shape fill */
#define OV_MARKER_ALPHA              2788 /* default highlighter opacity, zero uses 90% */
#define OV_LINE_STYLE                2792
#define OV_ARROW_STYLE               2796
#define OV_TEXT_STYLE                2800
#define OV_BYTES                     2808

/* element sizes */
#define OV_FONTS_BYTES               16
#define OV_CHAIN_BYTES               16

/* The colors of the capture's bars: kPalLight and kPalDark (ov_base.S) hold one of each,
 * ui_pal points at the one in use (main.c: theme_apply). */
#define P_BG                          0    /* a bar */
#define P_EDGE                        1    /* its outline */
#define P_SEP                         2    /* a separator */
#define P_ON                          3    /* behind the tool in use */
#define P_HOVER                       4    /* behind the button under the mouse */
#define P_DOWN                        5    /* the same, pressed */
#define P_ICON                        6
#define P_ICON_ON                     7    /* the tool in use */
#define P_ICON_OFF                    8    /* nothing to undo or redo */
#define P_OK                          9    /* the main copy action */
#define P_HIDE                        10   /* a color that would not show on the bar ... */
#define P_SHOWN                       11   /* ... is drawn as this in the size discs */
#define P_RING                        12   /* around the color in use */
#define P_SWATCH                      13   /* around every color */
#define P_TIP_BG                      14   /* the tooltip */
#define P_TIP_EDGE                    15
#define P_TIP_TEXT                    16
#define P_NOTE                        17   /* the long screenshot's bar: its text, */
#define P_WARN                        18   /* its text when the page was lost, */
#define P_ACCENT                      19   /* its check mark */
#define P_COUNT                       20

#define VIS_BAR_ROWS 145 /* byte; one or two compact rows */
