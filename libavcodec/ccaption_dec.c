/*
 * Closed Caption Decoding
 * Copyright (c) 2015 Anshul Maheshwari
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include <assert.h>
#include "avcodec.h"
#include "ass.h"
#include "codec_internal.h"
#include "libavutil/attributes.h"
#include "libavutil/mem.h"
#include "libavutil/opt.h"

#define CC_ATTR_FLASH 0x01
#define CC_ATTR_CELL  0x08      /* the cell holds a spacing attribute code (a mid-row code, a background attribute...) */
#define CC_ATTR_RUN   0x10      /* the cell is the first character after a PAC: the attributes of the PAC start here */
#define CC_ATTR_MARK  (CC_ATTR_CELL | CC_ATTR_RUN)
#define CC_BG_SHIFT   1
#define CC_BG_MASK    (3 << CC_BG_SHIFT)
#define CC_BG_OPAQUE      0
#define CC_BG_SEMI        1
#define CC_BG_TRANSPARENT 2

#define SCREEN_ROWS 15
#define SCREEN_COLUMNS 32

#define SET_FLAG(var, val)   ( (var) |=   ( 1 << (val)) )
#define UNSET_FLAG(var, val) ( (var) &=  ~( 1 << (val)) )
#define CHECK_FLAG(var, val) ( (var) &    ( 1 << (val)) )

static const AVRational ms_tb = {1, 1000};

enum cc_mode {
    CCMODE_POPON,
    CCMODE_PAINTON,
    CCMODE_ROLLUP,
    CCMODE_TEXT,
};

enum cc_color_code {
    CCCOL_WHITE,
    CCCOL_GREEN,
    CCCOL_BLUE,
    CCCOL_CYAN,
    CCCOL_RED,
    CCCOL_YELLOW,
    CCCOL_MAGENTA,
    CCCOL_USERDEFINED,
    CCCOL_BLACK,
    CCCOL_TRANSPARENT,
};

enum cc_font {
    CCFONT_REGULAR,
    CCFONT_ITALICS,
    CCFONT_UNDERLINED,
    CCFONT_UNDERLINED_ITALICS,
};

enum cc_charset {
    CCSET_BASIC_AMERICAN,
    CCSET_SPECIAL_AMERICAN,
    CCSET_EXTENDED_SPANISH_FRENCH_MISC,
    CCSET_EXTENDED_PORTUGUESE_GERMAN_DANISH,
};

#define CHARSET_OVERRIDE_LIST(START_SET, ENTRY, END_SET) \
    START_SET(CCSET_BASIC_AMERICAN)                      \
        ENTRY(0x27, "\u2019")                            \
        ENTRY(0x2a, "\u00e1")                            \
        ENTRY(0x5c, "\u00e9")                            \
        ENTRY(0x5e, "\u00ed")                            \
        ENTRY(0x5f, "\u00f3")                            \
        ENTRY(0x60, "\u00fa")                            \
        ENTRY(0x7b, "\u00e7")                            \
        ENTRY(0x7c, "\u00f7")                            \
        ENTRY(0x7d, "\u00d1")                            \
        ENTRY(0x7e, "\u00f1")                            \
        ENTRY(0x7f, "\u2588")                            \
    END_SET                                              \
    START_SET(CCSET_SPECIAL_AMERICAN)                    \
        ENTRY(0x30, "\u00ae")                            \
        ENTRY(0x31, "\u00b0")                            \
        ENTRY(0x32, "\u00bd")                            \
        ENTRY(0x33, "\u00bf")                            \
        ENTRY(0x34, "\u2122")                            \
        ENTRY(0x35, "\u00a2")                            \
        ENTRY(0x36, "\u00a3")                            \
        ENTRY(0x37, "\u266a")                            \
        ENTRY(0x38, "\u00e0")                            \
        ENTRY(0x39, "\u00A0")                            \
        ENTRY(0x3a, "\u00e8")                            \
        ENTRY(0x3b, "\u00e2")                            \
        ENTRY(0x3c, "\u00ea")                            \
        ENTRY(0x3d, "\u00ee")                            \
        ENTRY(0x3e, "\u00f4")                            \
        ENTRY(0x3f, "\u00fb")                            \
    END_SET                                              \
    START_SET(CCSET_EXTENDED_SPANISH_FRENCH_MISC)        \
        ENTRY(0x20, "\u00c1")                            \
        ENTRY(0x21, "\u00c9")                            \
        ENTRY(0x22, "\u00d3")                            \
        ENTRY(0x23, "\u00da")                            \
        ENTRY(0x24, "\u00dc")                            \
        ENTRY(0x25, "\u00fc")                            \
        ENTRY(0x26, "\u2018")                            \
        ENTRY(0x27, "\u00a1")                            \
        ENTRY(0x28, "*")                                 \
        ENTRY(0x29, "'")                                 \
        ENTRY(0x2a, "\u2014")                            \
        ENTRY(0x2b, "\u00a9")                            \
        ENTRY(0x2c, "\u2120")                            \
        ENTRY(0x2d, "\u2022")                            \
        ENTRY(0x2e, "\u201c")                            \
        ENTRY(0x2f, "\u201d")                            \
        ENTRY(0x30, "\u00c0")                            \
        ENTRY(0x31, "\u00c2")                            \
        ENTRY(0x32, "\u00c7")                            \
        ENTRY(0x33, "\u00c8")                            \
        ENTRY(0x34, "\u00ca")                            \
        ENTRY(0x35, "\u00cb")                            \
        ENTRY(0x36, "\u00eb")                            \
        ENTRY(0x37, "\u00ce")                            \
        ENTRY(0x38, "\u00cf")                            \
        ENTRY(0x39, "\u00ef")                            \
        ENTRY(0x3a, "\u00d4")                            \
        ENTRY(0x3b, "\u00d9")                            \
        ENTRY(0x3c, "\u00f9")                            \
        ENTRY(0x3d, "\u00db")                            \
        ENTRY(0x3e, "\u00ab")                            \
        ENTRY(0x3f, "\u00bb")                            \
    END_SET                                              \
    START_SET(CCSET_EXTENDED_PORTUGUESE_GERMAN_DANISH)   \
        ENTRY(0x20, "\u00c3")                            \
        ENTRY(0x21, "\u00e3")                            \
        ENTRY(0x22, "\u00cd")                            \
        ENTRY(0x23, "\u00cc")                            \
        ENTRY(0x24, "\u00ec")                            \
        ENTRY(0x25, "\u00d2")                            \
        ENTRY(0x26, "\u00f2")                            \
        ENTRY(0x27, "\u00d5")                            \
        ENTRY(0x28, "\u00f5")                            \
        ENTRY(0x29, "\\{")                               \
        ENTRY(0x2a, "\\}")                               \
        ENTRY(0x2b, "\\")                                \
        ENTRY(0x2c, "^")                                 \
        ENTRY(0x2d, "_")                                 \
        ENTRY(0x2e, "|")                                 \
        ENTRY(0x2f, "~")                                 \
        ENTRY(0x30, "\u00c4")                            \
        ENTRY(0x31, "\u00e4")                            \
        ENTRY(0x32, "\u00d6")                            \
        ENTRY(0x33, "\u00f6")                            \
        ENTRY(0x34, "\u00df")                            \
        ENTRY(0x35, "\u00a5")                            \
        ENTRY(0x36, "\u00a4")                            \
        ENTRY(0x37, "\u2502")                            \
        ENTRY(0x38, "\u00c5")                            \
        ENTRY(0x39, "\u00e5")                            \
        ENTRY(0x3a, "\u00d8")                            \
        ENTRY(0x3b, "\u00f8")                            \
        ENTRY(0x3c, "\u250c")                            \
        ENTRY(0x3d, "\u2510")                            \
        ENTRY(0x3e, "\u2514")                            \
        ENTRY(0x3f, "\u2518")                            \
    END_SET                                              \

static const char charset_overrides[4][128][sizeof("\u266a")] =
{
#define START_SET(IDX) \
    [IDX] = {
#define ENTRY(idx, string) \
        [idx] = string,
#define END_SET \
    },
    CHARSET_OVERRIDE_LIST(START_SET, ENTRY, END_SET)
};
#define EMPTY_START(IDX)
#define EMPTY_END
#define ASSERT_ENTRY(IDX, str)                                    \
    static_assert(sizeof(str) <= sizeof(charset_overrides[0][0]), \
                  "'" str "' string takes too much space");
CHARSET_OVERRIDE_LIST(EMPTY_START, ASSERT_ENTRY, EMPTY_END)

static const unsigned char bg_attribs[8] = // Color
{
    CCCOL_WHITE,
    CCCOL_GREEN,
    CCCOL_BLUE,
    CCCOL_CYAN,
    CCCOL_RED,
    CCCOL_YELLOW,
    CCCOL_MAGENTA,
    CCCOL_BLACK,
};

static const unsigned char pac2_attribs[32][3] = // Color, font, ident
{
    { CCCOL_WHITE,   CCFONT_REGULAR,            0 },  // 0x40 || 0x60
    { CCCOL_WHITE,   CCFONT_UNDERLINED,         0 },  // 0x41 || 0x61
    { CCCOL_GREEN,   CCFONT_REGULAR,            0 },  // 0x42 || 0x62
    { CCCOL_GREEN,   CCFONT_UNDERLINED,         0 },  // 0x43 || 0x63
    { CCCOL_BLUE,    CCFONT_REGULAR,            0 },  // 0x44 || 0x64
    { CCCOL_BLUE,    CCFONT_UNDERLINED,         0 },  // 0x45 || 0x65
    { CCCOL_CYAN,    CCFONT_REGULAR,            0 },  // 0x46 || 0x66
    { CCCOL_CYAN,    CCFONT_UNDERLINED,         0 },  // 0x47 || 0x67
    { CCCOL_RED,     CCFONT_REGULAR,            0 },  // 0x48 || 0x68
    { CCCOL_RED,     CCFONT_UNDERLINED,         0 },  // 0x49 || 0x69
    { CCCOL_YELLOW,  CCFONT_REGULAR,            0 },  // 0x4a || 0x6a
    { CCCOL_YELLOW,  CCFONT_UNDERLINED,         0 },  // 0x4b || 0x6b
    { CCCOL_MAGENTA, CCFONT_REGULAR,            0 },  // 0x4c || 0x6c
    { CCCOL_MAGENTA, CCFONT_UNDERLINED,         0 },  // 0x4d || 0x6d
    { CCCOL_WHITE,   CCFONT_ITALICS,            0 },  // 0x4e || 0x6e
    { CCCOL_WHITE,   CCFONT_UNDERLINED_ITALICS, 0 },  // 0x4f || 0x6f
    { CCCOL_WHITE,   CCFONT_REGULAR,            0 },  // 0x50 || 0x70
    { CCCOL_WHITE,   CCFONT_UNDERLINED,         0 },  // 0x51 || 0x71
    { CCCOL_WHITE,   CCFONT_REGULAR,            4 },  // 0x52 || 0x72
    { CCCOL_WHITE,   CCFONT_UNDERLINED,         4 },  // 0x53 || 0x73
    { CCCOL_WHITE,   CCFONT_REGULAR,            8 },  // 0x54 || 0x74
    { CCCOL_WHITE,   CCFONT_UNDERLINED,         8 },  // 0x55 || 0x75
    { CCCOL_WHITE,   CCFONT_REGULAR,           12 },  // 0x56 || 0x76
    { CCCOL_WHITE,   CCFONT_UNDERLINED,        12 },  // 0x57 || 0x77
    { CCCOL_WHITE,   CCFONT_REGULAR,           16 },  // 0x58 || 0x78
    { CCCOL_WHITE,   CCFONT_UNDERLINED,        16 },  // 0x59 || 0x79
    { CCCOL_WHITE,   CCFONT_REGULAR,           20 },  // 0x5a || 0x7a
    { CCCOL_WHITE,   CCFONT_UNDERLINED,        20 },  // 0x5b || 0x7b
    { CCCOL_WHITE,   CCFONT_REGULAR,           24 },  // 0x5c || 0x7c
    { CCCOL_WHITE,   CCFONT_UNDERLINED,        24 },  // 0x5d || 0x7d
    { CCCOL_WHITE,   CCFONT_REGULAR,           28 },  // 0x5e || 0x7e
    { CCCOL_WHITE,   CCFONT_UNDERLINED,        28 }   // 0x5f || 0x7f
    /* total 32 entries */
};

struct Screen {
    /* +1 is used to compensate null character of string */
    uint8_t characters[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    uint8_t charsets[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    uint8_t colors[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    uint8_t bgs[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    uint8_t fonts[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    /* CC_ATTR_FLASH, the background transparency in bits 1-2 (CC_BG_*), CC_ATTR_CELL and CC_ATTR_RUN */
    uint8_t attrs[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    /* time the flashing run of a cell began, AV_NOPTS_VALUE if it does not flash: the flashing goes on across events */
    int64_t flash_t0[SCREEN_ROWS+1][SCREEN_COLUMNS+1];
    /*
     * Bitmask of used rows; if a bit is not set, the
     * corresponding row is not used.
     * for setting row 1  use row | (1 << 0)
     * for setting row 15 use row | (1 << 14)
     */
    int16_t row_used;
};

typedef struct CCaptionSubContext {
    AVClass *class;
    void *logctx;
    int real_time;
    int real_time_latency_msec;
    int data_field;
    struct Screen screen[2];
    int active_screen;
    uint8_t cursor_row;
    uint8_t cursor_column;
    uint8_t cursor_color;
    uint8_t bg_color;
    uint8_t cursor_font;
    uint8_t cursor_charset;
    uint8_t cursor_attr;    /* CC_ATTR_FLASH | CC_BG_* << CC_BG_SHIFT of the next character */
    int inherit;            /* a PAC was just received: a character with nothing to its left starts the run of the PAC (C.7) */
    int writing_cell;       /* a spacing attribute code is being written to its cell */
    int keep_attr;          /* Delete To End Of Row set the attributes of the next character (C.14) */
    uint8_t pac_color;      /* colour and font set by the last PAC (C.14) */
    uint8_t pac_font;
    int pac_row;            /* row and first column of the last PAC; -1 if none (C.14) */
    int pac_col;
    AVBPrint buffer;
    int visible_chars;      /* characters in the last capture */
    int capture_error;      /* a capture ran out of memory: reported to the caller of decode() */
    int64_t last_dur;       /* how long the last captions lasted, to estimate that of the one the stream ends with; 0 if unknown */
    int time_reset;         /* at the start and after a flush: the next capture starts a new timeline */
    int64_t last_pts;       /* time of the last packet that had one */
    int buffer_changed;
    int rollup;
    int rollup_shown;       /* the displayed memory holds a roll-up caption */
    uint8_t rollup_row;     /* base row and column of the roll-up while another style is selected */
    uint8_t rollup_col;
    uint8_t rollup_color;   /* and the attributes the roll-up had */
    uint8_t rollup_font;
    uint8_t rollup_bg;
    uint8_t rollup_attr;
    enum cc_mode mode;
    enum cc_mode mode_before_text;  /* mode to go on with when Text Mode ends with a roll-up command */
    int64_t buffer_time[2];
    int screen_touched;
    int64_t last_real_time;
    uint8_t prev_cmd[2];
    int data_channel;       /* data channel to decode, 1 or 2 (CC1/CC3 or CC2/CC4) */
    int cur_channel;        /* data channel addressed by the last control code */
    int display_empty;      /* real-time mode: the last event emitted showed nothing */
    int invalid_pairs;      /* consecutive pairs of the selected field without valid data */
    int show_now;           /* real-time mode: show the screen in this packet whatever the latency */
    int disabled;           /* after a loss of data: the display stays off until enough valid pairs came in (C.21) */
    int good_pairs;         /* consecutive valid pairs while disabled */
    int64_t now;            /* time of the packet being decoded */
    int margin;             /* the last character was written in the last column, the cursor stayed there (C.13) */
    int margin_prev;        /* the same, before the pair being processed */
    int readorder;
} CCaptionSubContext;

static void reset_flash_times(CCaptionSubContext *ctx)
{
    int i, j, k;

    for (i = 0; i < 2; i++)
        for (j = 0; j <= SCREEN_ROWS; j++)
            for (k = 0; k <= SCREEN_COLUMNS; k++)
                ctx->screen[i].flash_t0[j][k] = AV_NOPTS_VALUE;
}

static av_cold int init_decoder(AVCodecContext *avctx)
{
    CCaptionSubContext *ctx = avctx->priv_data;

    ctx->logctx = avctx;

    av_bprint_init(&ctx->buffer, 0, AV_BPRINT_SIZE_UNLIMITED);
    /* taking by default roll up to 2 */
    ctx->mode = CCMODE_ROLLUP;
    ctx->mode_before_text = CCMODE_ROLLUP;
    ctx->bg_color = CCCOL_BLACK;
    ctx->rollup = 2;
    ctx->cursor_row = 10;
    ctx->cur_channel = 1;
    ctx->display_empty = 1;
    ctx->time_reset = 1;
    ctx->last_pts = AV_NOPTS_VALUE;
    ctx->buffer_time[0] = ctx->buffer_time[1] = AV_NOPTS_VALUE;
    reset_flash_times(ctx);
    return ff_ass_subtitle_header(avctx, "Monospace",
                                 ASS_DEFAULT_FONT_SIZE,
                                 ASS_DEFAULT_COLOR,
                                 ASS_DEFAULT_BACK_COLOR,
                                 ASS_DEFAULT_BOLD,
                                 ASS_DEFAULT_ITALIC,
                                 ASS_DEFAULT_UNDERLINE,
                                 3,
                                 ASS_DEFAULT_ALIGNMENT);
}

static av_cold int close_decoder(AVCodecContext *avctx)
{
    CCaptionSubContext *ctx = avctx->priv_data;
    av_bprint_finalize(&ctx->buffer, NULL);
    return 0;
}

static av_cold void flush_decoder(AVCodecContext *avctx)
{
    CCaptionSubContext *ctx = avctx->priv_data;
    ctx->screen[0].row_used = 0;
    ctx->screen[1].row_used = 0;
    ctx->prev_cmd[0] = 0;
    ctx->prev_cmd[1] = 0;
    ctx->mode = CCMODE_ROLLUP;
    ctx->rollup = 2;
    ctx->rollup_shown = 0;
    ctx->rollup_row = 0;
    ctx->rollup_col = 0;
    ctx->rollup_color = CCCOL_WHITE;
    ctx->rollup_font = CCFONT_REGULAR;
    ctx->rollup_bg = CCCOL_BLACK;
    ctx->rollup_attr = 0;
    ctx->mode_before_text = CCMODE_ROLLUP;
    ctx->cursor_row = 10;
    ctx->cursor_column = 0;
    ctx->cursor_font = 0;
    ctx->cursor_color = 0;
    ctx->bg_color = CCCOL_BLACK;
    ctx->cursor_charset = 0;
    ctx->cur_channel = 1;
    ctx->margin = 0;
    ctx->margin_prev = 0;
    ctx->active_screen = 0;
    ctx->last_dur = 0;
    ctx->last_real_time = 0;
    ctx->show_now = 0;
    ctx->screen_touched = 0;
    ctx->buffer_changed = 0;
    ctx->display_empty = 1;
    ctx->invalid_pairs = 0;
    ctx->inherit = 0;
    ctx->writing_cell = 0;
    ctx->keep_attr = 0;
    ctx->pac_color = CCCOL_WHITE;
    ctx->pac_font = CCFONT_REGULAR;
    ctx->time_reset = 1;
    ctx->last_pts = AV_NOPTS_VALUE;
    ctx->buffer_time[0] = ctx->buffer_time[1] = AV_NOPTS_VALUE;
    ctx->pac_row = -1;
    ctx->cursor_attr = 0;
    ctx->now = 0;
    ctx->disabled = 0;
    ctx->good_pairs = 0;
    reset_flash_times(ctx);
    if (!(avctx->flags2 & AV_CODEC_FLAG2_RO_FLUSH_NOOP))
        ctx->readorder = 0;
    av_bprint_clear(&ctx->buffer);
}

/* The cell of a transparent space: U+00A0, which is what ASS \h stands for and which the text
 * subtitle encoders pass on, unlike the escape. */
#define NBSP "\xc2\xa0"

/* Cell of a row that no character was written to (the space left by an indent,
 * a tab offset or a backspace): not displayed, not even as a box. */
#define CC_GAP 0x01

/* shortest caption that sets the estimate for the one the stream ends with */
#define CC_MIN_DURATION_US 500000

static void clear_row(struct Screen *screen, int row, int from)
{
    int k;

    memset(screen->characters[row] + from, 0, SCREEN_COLUMNS + 1 - from);
    memset(screen->charsets[row]   + from, 0, SCREEN_COLUMNS + 1 - from);
    memset(screen->colors[row]     + from, 0, SCREEN_COLUMNS + 1 - from);
    memset(screen->bgs[row]        + from, 0, SCREEN_COLUMNS + 1 - from);
    memset(screen->fonts[row]      + from, 0, SCREEN_COLUMNS + 1 - from);
    memset(screen->attrs[row]      + from, 0, SCREEN_COLUMNS + 1 - from);
    for (k = from; k <= SCREEN_COLUMNS; k++)
        screen->flash_t0[row][k] = AV_NOPTS_VALUE;
}

/* Start using a row: cells left over from an earlier caption must not show. */
static void touch_row(struct Screen *screen, int row)
{
    if (!CHECK_FLAG(screen->row_used, row))
        clear_row(screen, row, 0);
    SET_FLAG(screen->row_used, row);
}

/* Flashing text: the primary alpha toggles every half second for half a minute (the rate is unspecified;
 * the last transition is at 29 s), and the text stays visible after that. An event starts in the phase
 * that the flashing has reached by then, as the text keeps flashing across the events that show it. */
#define CC_FLASH_HALF_PERIOD_MS 500
#define CC_FLASH_CYCLES 30

/* When the flashing run of the cell at col starts: with the cell to its left if that flashes, else a run
 * of its own, which has its own half minute but shares the phase of the other flashing text of the row. */
static int64_t flash_start(const struct Screen *screen, int row, int col, int64_t now)
{
    const int64_t period = 2 * CC_FLASH_HALF_PERIOD_MS * 1000;
    int k;

    if (col > 0 && screen->characters[row][col - 1] && screen->characters[row][col - 1] != CC_GAP &&
        (screen->attrs[row][col - 1] & CC_ATTR_FLASH) && screen->flash_t0[row][col - 1] != AV_NOPTS_VALUE)
        return screen->flash_t0[row][col - 1];
    if (now == AV_NOPTS_VALUE)
        return now;
    for (k = 0; k < SCREEN_COLUMNS; k++) {
        const int64_t t0 = screen->flash_t0[row][k];

        if (k != col && t0 != AV_NOPTS_VALUE && t0 <= now &&
            screen->characters[row][k] && screen->characters[row][k] != CC_GAP &&
            (screen->attrs[row][k] & CC_ATTR_FLASH))
            return t0 + av_sat_sub64(now, t0) / period * period;
    }
    return now;
}

/**
 * @param ctx closed caption context just to print log
 */
static void write_char(CCaptionSubContext *ctx, struct Screen *screen, char ch)
{
    uint8_t col = ctx->cursor_column;
    char *row = screen->characters[ctx->cursor_row];
    char *font = screen->fonts[ctx->cursor_row];
    char *color = screen->colors[ctx->cursor_row];
    char *bg = screen->bgs[ctx->cursor_row];
    char *charset = screen->charsets[ctx->cursor_row];
    uint8_t *attr = screen->attrs[ctx->cursor_row];
    uint8_t run = 0;
    int64_t t_flash = AV_NOPTS_VALUE;

    if (col < SCREEN_COLUMNS) {
        if (ch) {
            int k;
            for (k = 0; k < col; k++)
                if (!row[k])
                    row[k] = CC_GAP;
        }
        /* CTA-608-E C.7: a displayable character takes the attributes of the character to its left
         * if there is one, whatever came before (the cursor was moved by a PAC, or back by a
         * backspace); with none to its left it takes the cursor's, and right after a PAC it starts
         * the run of that PAC */
        if (ch && !ctx->writing_cell && !ctx->keep_attr) {
            if (col > 0 && row[col - 1] && row[col - 1] != CC_GAP) {
                ctx->cursor_font  = font[col - 1];
                ctx->cursor_color = color[col - 1];
                ctx->bg_color     = bg[col - 1];
                ctx->cursor_attr  = attr[col - 1] & ~CC_ATTR_MARK;
            } else if (ctx->cursor_row == ctx->pac_row && col < ctx->pac_col) {
                /* backspaced to the left of the PAC, where no attributes were assigned (C.14) */
                ctx->cursor_font  = CCFONT_REGULAR;
                ctx->cursor_color = CCCOL_WHITE;
                ctx->bg_color     = CCCOL_BLACK;
                ctx->cursor_attr  = 0;
            } else if (ctx->inherit) {
                run = CC_ATTR_RUN;
            }
        }
        if (ch) {
            ctx->inherit = 0;
            ctx->keep_attr = 0;
        }
        if (ch && ch != CC_GAP && (ctx->cursor_attr & CC_ATTR_FLASH))
            t_flash = flash_start(screen, ctx->cursor_row, col, ctx->now);
        /* C.7: what a spacing attribute code or a PAC governed takes the attributes of what overwrites it */
        if (ch && ch != CC_GAP && row[col] && (attr[col] & CC_ATTR_MARK)) {
            int k;
            for (k = col + 1; k < SCREEN_COLUMNS && row[k] && !(attr[k] & CC_ATTR_MARK); k++) {
                font[k] = ctx->cursor_font;
                color[k] = ctx->cursor_color;
                bg[k] = ctx->bg_color;
                attr[k] = ctx->cursor_attr;
                screen->flash_t0[ctx->cursor_row][k] = row[k] != CC_GAP && (attr[k] & CC_ATTR_FLASH) ? t_flash : AV_NOPTS_VALUE;
            }
        }
        row[col] = ch;
        font[col] = ctx->cursor_font;
        color[col] = ctx->cursor_color;
        bg[col] = ctx->bg_color;
        attr[col] = ctx->cursor_attr | run;
        charset[col] = ctx->cursor_charset;
        screen->flash_t0[ctx->cursor_row][col] = t_flash;
        ctx->cursor_charset = CCSET_BASIC_AMERICAN;
        /* the cursor never moves past the last column: further characters overwrite it */
        if (ch) {
            ctx->cursor_column = FFMIN(col + 1, SCREEN_COLUMNS - 1);
            ctx->margin = col == SCREEN_COLUMNS - 1;
        }
        return;
    }
    /* We have extra space at end only for null character */
    else if (col == SCREEN_COLUMNS && ch == 0) {
        row[col] = ch;
        return;
    }
    else {
        av_log(ctx->logctx, AV_LOG_WARNING, "Data ignored due to columns exceeding screen width\n");
        return;
    }
}

/**
 * This function after validating parity bit, also remove it from data pair.
 * The first byte doesn't pass parity, we replace it with a solid blank
 * and process the pair.
 * If the second byte doesn't pass parity, it returns INVALIDDATA
 * user can ignore the whole pair and pass the other pair.
 */
static int validate_cc_data_pair(const uint8_t *cc_data_pair, uint8_t *hi)
{
    uint8_t cc_valid = (*cc_data_pair & 4) >>2;
    uint8_t cc_type = *cc_data_pair & 3;

    *hi = cc_data_pair[1];

    if (!cc_valid)
        return AVERROR_INVALIDDATA;

    // if EIA-608 data then verify parity.
    if (cc_type==0 || cc_type==1) {
        if (!av_parity(cc_data_pair[2])) {
            return AVERROR_INVALIDDATA;
        }
        if (!av_parity(cc_data_pair[1])) {
            *hi = 0x7F;
        }
    }

    //Skip non-data
    if ((cc_data_pair[0] == 0xFA || cc_data_pair[0] == 0xFC || cc_data_pair[0] == 0xFD)
         && (cc_data_pair[1] & 0x7F) == 0 && (cc_data_pair[2] & 0x7F) == 0)
        return AVERROR_PATCHWELCOME;

    //skip 708 data
    if (cc_type == 3 || cc_type == 2)
        return AVERROR_PATCHWELCOME;

    return 0;
}

static struct Screen *get_writing_screen(CCaptionSubContext *ctx)
{
    switch (ctx->mode) {
    case CCMODE_POPON:
        // use Inactive screen
        return ctx->screen + !ctx->active_screen;
    case CCMODE_PAINTON:
    case CCMODE_ROLLUP:
    case CCMODE_TEXT:
        // use active screen
        return ctx->screen + ctx->active_screen;
    }
    /* It was never an option */
    return NULL;
}

static void roll_up(CCaptionSubContext *ctx)
{
    struct Screen *screen;
    int i, keep_lines;

    if (ctx->mode == CCMODE_TEXT)
        return;

    screen = get_writing_screen(ctx);

    /* +1 signify cursor_row starts from 0
     * Can't keep lines less then row cursor pos
     */
    keep_lines = FFMIN(ctx->cursor_row + 1, ctx->rollup);

    for (i = 0; i < SCREEN_ROWS; i++) {
        if (i > ctx->cursor_row - keep_lines && i <= ctx->cursor_row)
            continue;
        UNSET_FLAG(screen->row_used, i);
    }

    /* the rows move up one, except the top one that rolls off; the base row is left empty */
    for (i = 0; i < keep_lines - 1; i++) {
        const int dst = ctx->cursor_row - keep_lines + 1 + i;
        const int src = dst + 1;

        if (CHECK_FLAG(screen->row_used, src)) {
            memcpy(screen->characters[dst], screen->characters[src], SCREEN_COLUMNS);
            memcpy(screen->colors[dst], screen->colors[src], SCREEN_COLUMNS);
            memcpy(screen->bgs[dst], screen->bgs[src], SCREEN_COLUMNS);
            memcpy(screen->fonts[dst], screen->fonts[src], SCREEN_COLUMNS);
            memcpy(screen->charsets[dst], screen->charsets[src], SCREEN_COLUMNS);
            memcpy(screen->attrs[dst], screen->attrs[src], SCREEN_COLUMNS);
            memcpy(screen->flash_t0[dst], screen->flash_t0[src], sizeof(screen->flash_t0[dst]));
            SET_FLAG(screen->row_used, dst);
        } else {
            UNSET_FLAG(screen->row_used, dst);
        }
    }

    UNSET_FLAG(screen->row_used, ctx->cursor_row);
}

/* Does the row show anything? A cell that was allocated is not enough: the gaps of an indent or
 * of a transparent space show nothing. */
static int row_visible(const struct Screen *screen, int row)
{
    int j;

    if (!CHECK_FLAG(screen->row_used, row))
        return 0;
    for (j = 0; j < SCREEN_COLUMNS; j++)
        if (screen->characters[row][j] && screen->characters[row][j] != CC_GAP)
            return 1;
    return 0;
}

/* ASS colour (BGR) of a 608 colour */
static const char *ass_color(enum cc_color_code c)
{
    switch (c) {
    case CCCOL_GREEN:   return "00FF00";
    case CCCOL_BLUE:    return "FF0000";
    case CCCOL_CYAN:    return "FFFF00";
    case CCCOL_RED:     return "0000FF";
    case CCCOL_YELLOW:  return "00FFFF";
    case CCCOL_MAGENTA: return "FF00FF";
    case CCCOL_BLACK:   return "000000";
    default:            return "FFFFFF";
    }
}

static void flash_tag(AVBPrint *buf, int64_t elapsed_us)
{
    const int64_t elapsed = FFMAX(elapsed_us, 0) / 1000;
    const int steps = 2 * CC_FLASH_CYCLES - 2;                  /* the transitions that exist */
    const int k = FFMIN(elapsed / CC_FLASH_HALF_PERIOD_MS, steps);   /* the ones that are over */
    int i;

    av_bprintf(buf, "{\\1a&H%s&", k < steps && (k & 1) ? "FF" : "00");
    for (i = k + 1; i <= steps; i++) {
        const int64_t t = i * CC_FLASH_HALF_PERIOD_MS - elapsed;
        av_bprintf(buf, "\\t(%"PRId64",%"PRId64",\\1a&H%s&)", t, t + 1, i & 1 ? "FF" : "00");
    }
    av_bprintf(buf, "}");
}

static int capture_screen(CCaptionSubContext *ctx)
{
    int i, j;
    struct Screen *screen = ctx->screen + ctx->active_screen;
    AVBPrint *buf = &ctx->buffer;

    ctx->visible_chars = 0;
    av_bprint_clear(buf);

    for (i = 0; screen->row_used && i < SCREEN_ROWS; i++)
    {
        if (CHECK_FLAG(screen->row_used, i)) {
            const char *row = screen->characters[i];
            const char *font = screen->fonts[i];
            const char *bg = screen->bgs[i];
            const char *color = screen->colors[i];
            const char *charset = screen->charsets[i];
            const uint8_t *attr = screen->attrs[i];
            const char *override;
            /* every row is an event of its own, which starts with the default style */
            enum cc_font prev_font = CCFONT_REGULAR;
            enum cc_color_code prev_color = CCCOL_WHITE;
            enum cc_color_code prev_bg_color = CCCOL_BLACK;
            int prev_alpha = CC_BG_OPAQUE, prev_flash = 0;
            int x, y, seen_char = 0;
            int64_t prev_t0 = AV_NOPTS_VALUE;
            const int64_t t_start = ctx->real_time ? ctx->now : ctx->buffer_time[1];

            if (!row_visible(screen, i))
                continue;

            /* all rows start at the same x: the cells of an indent are transparent spaces like the
             * ones inside a row, so that a column is the same distance from the left on every row
             * whatever the advance of the font */
            x = ASS_DEFAULT_PLAYRESX * 0.1;
            y = ASS_DEFAULT_PLAYRESY * (0.1 + 0.0533 * i);
            j = 0;
            av_bprintf(buf, "{\\an7}{\\pos(%d,%d)}", x, y);

            for (; j < SCREEN_COLUMNS; j++) {
                static const char *const alpha_str[] = { "00", "80", "FF" };
                int alpha, flash;
                const int64_t t0 = screen->flash_t0[i][j];

                if (row[j] == 0)
                    break;

                if (row[j] == CC_GAP) {         /* a hole inside the row: transparent */
                    if (prev_alpha != CC_BG_TRANSPARENT)
                        av_bprintf(buf, "{\\3a&HFF&}");
                    prev_alpha = CC_BG_TRANSPARENT;
                    /* nothing is drawn in the cell, not even an underline: the next cell restores it */
                    if (prev_font == CCFONT_UNDERLINED || prev_font == CCFONT_UNDERLINED_ITALICS) {
                        av_bprintf(buf, "{\\u0}");
                        prev_font = prev_font == CCFONT_UNDERLINED ? CCFONT_REGULAR : CCFONT_ITALICS;
                    }
                    av_bprintf(buf, NBSP);
                    continue;
                }

                alpha = (attr[j] & CC_BG_MASK) >> CC_BG_SHIFT;
                flash = attr[j] & CC_ATTR_FLASH;

                if (prev_font != font[j]) {
                    if (prev_font == CCFONT_UNDERLINED || prev_font == CCFONT_UNDERLINED_ITALICS)
                        av_bprintf(buf, "{\\u0}");
                    if (prev_font == CCFONT_ITALICS || prev_font == CCFONT_UNDERLINED_ITALICS)
                        av_bprintf(buf, "{\\i0}");
                    if (font[j] == CCFONT_UNDERLINED || font[j] == CCFONT_UNDERLINED_ITALICS)
                        av_bprintf(buf, "{\\u1}");
                    if (font[j] == CCFONT_ITALICS || font[j] == CCFONT_UNDERLINED_ITALICS)
                        av_bprintf(buf, "{\\i1}");
                }
                if (prev_color != color[j])
                    av_bprintf(buf, "{\\c&H%s&}", ass_color(color[j]));
                if (prev_bg_color != bg[j])
                    av_bprintf(buf, "{\\3c&H%s&}", ass_color(bg[j]));
                if (prev_alpha != alpha)
                    av_bprintf(buf, "{\\3a&H%s&}", alpha_str[alpha]);
                if (flash && (!prev_flash || t0 != prev_t0)) {
                    const int64_t flashed = t_start == AV_NOPTS_VALUE || t0 == AV_NOPTS_VALUE ? 0 : av_sat_sub64(t_start, t0);
                    flash_tag(buf, flashed);
                } else if (!flash && prev_flash) {
                    av_bprintf(buf, "{\\1a&H00&}");
                }

                prev_font = font[j];
                prev_color = color[j];
                prev_bg_color = bg[j];
                prev_alpha = alpha;
                prev_flash = !!flash;
                prev_t0 = t0;
                override = charset_overrides[(int)charset[j]][(int)row[j]];
                if (override[0]) {
                    av_bprintf(buf, "%s", override);
                    /* a word joiner keeps a backslash from forming an ASS escape (\N, \h) with the next
                     * character, as in ff_ass_bprint_text_event() */
                    if (override[0] == '\\' && !override[1])
                        av_bprintf(buf, "\xe2\x81\xa0");
                    seen_char = 1;
                } else if (row[j] == ' ' && !seen_char) {
                    av_bprintf(buf, NBSP);
                } else {
                    av_bprintf(buf, "%c", row[j]);
                    seen_char = 1;
                }
                ctx->visible_chars++;

            }
            av_bprintf(buf, "\n");
        }
    }
    if (!av_bprint_is_complete(&ctx->buffer)) {
        ctx->capture_error = AVERROR(ENOMEM);
        return AVERROR(ENOMEM);
    }
    if (screen->row_used && ctx->buffer.len >= 1) {
        ctx->buffer.len -= 1;
        ctx->buffer.str[ctx->buffer.len] = 0;
    }
    ctx->buffer_changed = 1;
    return 0;
}

static void update_time(CCaptionSubContext *ctx, int64_t pts)
{
    /* no time to go by: the times of the captures stay, there is nothing to subtract from them */
    if (pts == AV_NOPTS_VALUE)
        return;
    ctx->buffer_time[0] = ctx->buffer_time[1];
    ctx->buffer_time[1] = pts;
}

static void reset_attributes(CCaptionSubContext *ctx)
{
    ctx->cursor_color = CCCOL_WHITE;
    ctx->cursor_font  = CCFONT_REGULAR;
    ctx->bg_color     = CCCOL_BLACK;
    ctx->cursor_attr  = 0;
    ctx->pac_color    = CCCOL_WHITE;
    ctx->pac_font     = CCFONT_REGULAR;
    ctx->pac_row      = -1;
}

static void paint_on_change(CCaptionSubContext *ctx);
static void display_will_change(CCaptionSubContext *ctx);

/* Called before a cell is written (a character or a spacing attribute code; visible if the cell
 * shows something). The text of a roll-up row appears when its first visible cell is written to
 * the row, not when the display was last captured: the state shown until then ends here. */
static void rollup_first_write(CCaptionSubContext *ctx, const struct Screen *screen, int visible)
{
    if (ctx->mode == CCMODE_ROLLUP && visible && !row_visible(screen, ctx->cursor_row))
        display_will_change(ctx);
}

/* Write the cell a spacing attribute code occupies, backing up over the character before
 * it for the codes that carry an automatic backspace (CTA-608-E 6.2). */
static void write_attribute_cell(CCaptionSubContext *ctx, int backspace)
{
    struct Screen *screen = get_writing_screen(ctx);
    int col;

    ctx->inherit = 0;
    paint_on_change(ctx);
    rollup_first_write(ctx, screen, 1);
    touch_row(screen, ctx->cursor_row);
    if (backspace && ctx->cursor_column > 0 && !ctx->margin_prev)
        ctx->cursor_column--;
    col = ctx->cursor_column;
    ctx->writing_cell = 1;
    write_char(ctx, screen, ' ');
    ctx->writing_cell = 0;
    if (col < SCREEN_COLUMNS)
        screen->attrs[ctx->cursor_row][col] |= CC_ATTR_CELL;
    if (ctx->mode != CCMODE_POPON)
        ctx->screen_touched = 1;
}

static void handle_bgattr(CCaptionSubContext *ctx, uint8_t hi, uint8_t lo)
{
    const int i = (lo & 0xf) >> 1;

    ctx->bg_color = bg_attribs[i];
    ctx->cursor_attr = (ctx->cursor_attr & ~CC_BG_MASK) |
                       ((lo & 1 ? CC_BG_SEMI : CC_BG_OPAQUE) << CC_BG_SHIFT);
    write_attribute_cell(ctx, 1);
}

static void handle_textattr(CCaptionSubContext *ctx, uint8_t hi, uint8_t lo)
{
    int i = lo - 0x20;

    if (hi == 0x17) {
        /* 0x17 0x2d: background transparent, 0x2e/0x2f: foreground black (underlined) */
        if (lo == 0x2d) {
            ctx->cursor_attr = (ctx->cursor_attr & ~CC_BG_MASK) | (CC_BG_TRANSPARENT << CC_BG_SHIFT);
        } else {
            ctx->cursor_color = CCCOL_BLACK;
            ctx->cursor_font = lo == 0x2f ? CCFONT_UNDERLINED : CCFONT_REGULAR;
            ctx->cursor_attr &= ~CC_ATTR_FLASH;     /* a foreground colour ends flashing (6.2) */
        }
        write_attribute_cell(ctx, 1);
        return;
    }

    if (i >= 16)
        return;

    /* mid-row code: colour or italics, underline, and it ends flashing */
    /* the italics codes (14, 15) keep the colour: they must follow the colour assignment (15.119(h)(1)(ii)) */
    if (i < 14)
        ctx->cursor_color = pac2_attribs[i][0];
    ctx->cursor_font = pac2_attribs[i][1];
    ctx->cursor_attr &= ~CC_ATTR_FLASH;
    write_attribute_cell(ctx, 0);
}

static void handle_flash_on(CCaptionSubContext *ctx)
{
    ctx->cursor_attr |= CC_ATTR_FLASH;
    write_attribute_cell(ctx, 0);
}

/**
 * Call before a command changes what is displayed (anything other than text,
 * which is accumulated, and the commands that capture the screen themselves).
 * In buffered mode the screen shown until now is emitted as an event first
 * (it ends here); in real-time mode the change is flagged for the next event.
 */
static void display_will_change(CCaptionSubContext *ctx)
{
    if (ctx->real_time) {
        ctx->screen_touched = 1;
    } else {
        capture_screen(ctx);
    }
}

/* Move the displayed roll-up block to a new base row (R07); depth wins over base row (R08). */
static void set_rollup_base(CCaptionSubContext *ctx, int base)
{
    struct Screen *screen = ctx->screen + ctx->active_screen;
    int top = ctx->cursor_row - ctx->rollup + 1;
    int i, n = ctx->rollup;
    uint8_t chars[SCREEN_ROWS][6][SCREEN_COLUMNS + 1];
    int64_t t0s[SCREEN_ROWS][SCREEN_COLUMNS + 1];
    int16_t used = 0;

    if (base == ctx->cursor_row)
        return;

    if (screen->row_used) {
        display_will_change(ctx);
        for (i = 0; i < n; i++) {
            int r = top + i;
            if (r < 0 || r >= SCREEN_ROWS)
                continue;
            memcpy(chars[i][0], screen->characters[r], SCREEN_COLUMNS + 1);
            memcpy(chars[i][1], screen->charsets[r],   SCREEN_COLUMNS + 1);
            memcpy(chars[i][2], screen->colors[r],     SCREEN_COLUMNS + 1);
            memcpy(chars[i][3], screen->bgs[r],        SCREEN_COLUMNS + 1);
            memcpy(chars[i][4], screen->fonts[r],      SCREEN_COLUMNS + 1);
            memcpy(chars[i][5], screen->attrs[r],      SCREEN_COLUMNS + 1);
            memcpy(t0s[i], screen->flash_t0[r], sizeof(t0s[i]));
            if (CHECK_FLAG(screen->row_used, r))
                SET_FLAG(used, i);
        }
        screen->row_used = 0;
        for (i = 0; i < n; i++) {
            int r = base - n + 1 + i;
            if (r < 0 || r >= SCREEN_ROWS || !CHECK_FLAG(used, i))
                continue;
            memcpy(screen->characters[r], chars[i][0], SCREEN_COLUMNS + 1);
            memcpy(screen->charsets[r],   chars[i][1], SCREEN_COLUMNS + 1);
            memcpy(screen->colors[r],     chars[i][2], SCREEN_COLUMNS + 1);
            memcpy(screen->bgs[r],        chars[i][3], SCREEN_COLUMNS + 1);
            memcpy(screen->fonts[r],      chars[i][4], SCREEN_COLUMNS + 1);
            memcpy(screen->attrs[r],      chars[i][5], SCREEN_COLUMNS + 1);
            memcpy(screen->flash_t0[r], t0s[i], sizeof(t0s[i]));
            SET_FLAG(screen->row_used, r);
        }
    }
    ctx->cursor_row = base;
}

/* Is anything of the screen displayed? Allocated rows are not enough: a row of
 * transparent spaces, or one that was erased, shows nothing. */
static int screen_visible(const struct Screen *screen)
{
    int i;

    for (i = 0; i < SCREEN_ROWS; i++)
        if (row_visible(screen, i))
            return 1;
    return 0;
}

/* Resume Caption Loading and Resume Direct Captioning leave the displayed memory alone: a roll-up
 * on display goes on after them, where it was (47 CFR 15.119(f)(1)(x)). Remember where. */
static void leave_rollup(CCaptionSubContext *ctx)
{
    if (ctx->mode == CCMODE_ROLLUP) {
        ctx->rollup_shown = 1;      /* also when the stream began in roll-up, without an RU command */
        ctx->rollup_row = ctx->cursor_row;
        ctx->rollup_col = ctx->cursor_column;
        ctx->rollup_color = ctx->cursor_color;
        ctx->rollup_font = ctx->cursor_font;
        ctx->rollup_bg = ctx->bg_color;
        ctx->rollup_attr = ctx->cursor_attr;
    }
}

/* Roll-Up Captions, 2 to 4 rows (CTA-608-E C.10, C.15) */
static void handle_roll_up_command(CCaptionSubContext *ctx, int depth)
{
    struct Screen *screen = ctx->screen + ctx->active_screen;
    int i;

    /* Text Mode does not erase the caption memories: a roll-up that was displayed goes on */
    if (ctx->mode == CCMODE_TEXT && ctx->mode_before_text == CCMODE_ROLLUP)
        ctx->mode = CCMODE_ROLLUP;

    /* a roll-up that is displayed survives a visit to pop-on loading or paint-on: of the other styles
     * only the captions are erased when roll-up is selected (47 CFR 15.119(f)(1)(x)); it goes on where
     * it was, with the attributes it had */
    if (ctx->mode != CCMODE_ROLLUP && ctx->rollup_shown && screen_visible(screen)) {
        ctx->mode = CCMODE_ROLLUP;
        ctx->cursor_row = ctx->rollup_row;
        ctx->cursor_column = ctx->rollup_col;
        ctx->cursor_color = ctx->rollup_color;
        ctx->cursor_font = ctx->rollup_font;
        ctx->bg_color = ctx->rollup_bg;
        ctx->cursor_attr = ctx->rollup_attr;
    }

    if (ctx->mode != CCMODE_ROLLUP) {
        /* entering roll-up erases both memories; the base row defaults to 15 */
        if (screen->row_used || (ctx->real_time && !ctx->display_empty)) {
            display_will_change(ctx);
            if (ctx->real_time)
                ctx->show_now = 1;      /* the whole display changes: shown at once, not after the latency */
        }
        ctx->screen[0].row_used = 0;
        ctx->screen[1].row_used = 0;
        ctx->cursor_row = SCREEN_ROWS - 1;
        ctx->cursor_column = 0;
        reset_attributes(ctx);
    } else {
        ctx->screen[!ctx->active_screen].row_used = 0;
        if (!screen_visible(screen)) {
            /* nothing displayed: the default base row applies again */
            ctx->cursor_row = SCREEN_ROWS - 1;
            ctx->cursor_column = 0;
            reset_attributes(ctx);
        } else if (depth < ctx->rollup) {
            display_will_change(ctx);
            for (i = 0; i <= ctx->cursor_row - depth; i++)
                UNSET_FLAG(screen->row_used, i);
        } else if (depth > ctx->cursor_row + 1) {
            /* the base row cannot be above row 'depth': the rows on screen go down with it (C.4) */
            set_rollup_base(ctx, depth - 1);
        }
    }
    ctx->rollup = depth;
    ctx->cursor_row = FFMAX(ctx->cursor_row, depth - 1);
    ctx->mode = CCMODE_ROLLUP;
    ctx->rollup_shown = 1;
}

static void handle_pac(CCaptionSubContext *ctx, uint8_t hi, uint8_t lo)
{
    static const int8_t row_map[] = {
        11, -1, 1, 2, 3, 4, 12, 13, 14, 15, 5, 6, 7, 8, 9, 10
    };
    const int index = ( (hi<<1) & 0x0e) | ( (lo>>5) & 0x01 );
    int indent, row, keep_bg, bg_attr;
    uint8_t bg;

    if (row_map[index] <= 0) {
        av_log(ctx->logctx, AV_LOG_DEBUG, "Invalid pac index encountered\n");
        return;
    }

    lo &= 0x1f;

    /* a PAC that positions the cursor in the midst of a row does not alter the attributes the row
     * has been given: the background goes on (6.2, 15.119(h)(1)) */
    row = ctx->mode == CCMODE_ROLLUP ? FFMAX(row_map[index], ctx->rollup) - 1 : row_map[index] - 1;
    keep_bg = row == ctx->cursor_row && CHECK_FLAG(get_writing_screen(ctx)->row_used, row);
    bg = ctx->bg_color;
    bg_attr = ctx->cursor_attr & CC_BG_MASK;

    if (ctx->mode == CCMODE_ROLLUP)
        set_rollup_base(ctx, row);
    else
        ctx->cursor_row = row;
    reset_attributes(ctx);
    if (keep_bg) {
        ctx->bg_color = bg;
        ctx->cursor_attr |= bg_attr;
    }
    ctx->cursor_color =  pac2_attribs[lo][0];
    ctx->cursor_font = pac2_attribs[lo][1];
    ctx->pac_color = ctx->cursor_color;
    ctx->pac_font = ctx->cursor_font;
    ctx->inherit = 1;
    ctx->keep_attr = 0;
    ctx->cursor_charset = CCSET_BASIC_AMERICAN;
    indent = pac2_attribs[lo][2];
    ctx->cursor_column = FFMIN(indent, SCREEN_COLUMNS - 1);
    if (!keep_bg && CHECK_FLAG(get_writing_screen(ctx)->row_used, row)) {
        /* back in a row that holds text, from another row: the background of the text before the
         * cursor goes on, as it does when the cursor never left the row */
        const struct Screen *screen = get_writing_screen(ctx);
        int col;

        for (col = ctx->cursor_column - 1; col >= 0; col--) {
            if (screen->characters[row][col] && screen->characters[row][col] != CC_GAP) {
                ctx->bg_color = screen->bgs[row][col];
                ctx->cursor_attr |= screen->attrs[row][col] & CC_BG_MASK;
                break;
            }
        }
    }
    ctx->pac_row = ctx->cursor_row;
    ctx->pac_col = ctx->cursor_column;
}

static int handle_edm(CCaptionSubContext *ctx)
{
    struct Screen *screen = ctx->screen + ctx->active_screen;
    int ret = 0;

    // In buffered mode, keep writing to screen until it is wiped.
    // Before wiping the display, capture contents to emit subtitle.
    if (!ctx->real_time)
        ret = capture_screen(ctx);

    screen->row_used = 0;
    ctx->bg_color = CCCOL_BLACK;
    ctx->cursor_attr &= ~CC_BG_MASK;

    // In realtime mode, show the empty caption at the end of the packet so
    // the last one doesn't stay on the screen.
    if (ctx->real_time)
        ctx->show_now = 1;

    return ret;
}

/* What flashes starts to do so when it is shown, whether or not it was loaded in a packet with a time. */
static void start_displayed_flash(CCaptionSubContext *ctx)
{
    struct Screen *screen = ctx->screen + ctx->active_screen;

    for (int i = 0; i < SCREEN_ROWS; i++)
        for (int j = 0; j < SCREEN_COLUMNS; j++)
            if (screen->characters[i][j] && screen->characters[i][j] != CC_GAP &&
                (screen->attrs[i][j] & CC_ATTR_FLASH))
                screen->flash_t0[i][j] = ctx->now;
}

static int handle_eoc(CCaptionSubContext *ctx)
{
    int ret = 0;

    // In buffered mode, emit what was displayed until now: its event ends here.
    if (!ctx->real_time)
        ret = capture_screen(ctx);

    ctx->active_screen = !ctx->active_screen;
    ctx->rollup_shown = 0;
    ctx->bg_color = CCCOL_BLACK;
    ctx->cursor_attr &= ~CC_BG_MASK;
    ctx->cursor_column = 0;
    start_displayed_flash(ctx);

    // In realtime mode, we display the buffered contents (after
    // flipping the buffer to active above) as soon as EOC arrives: at
    // the end of the packet, which is the state to show.
    if (ctx->real_time)
        ctx->show_now = 1;

    return ret;
}

static void handle_backspace(CCaptionSubContext *ctx)
{
    struct Screen *screen = get_writing_screen(ctx);
    const int row = ctx->cursor_row;

    if (ctx->cursor_column > 0)
        ctx->cursor_column--;
    if (ctx->cursor_column < SCREEN_COLUMNS && screen->characters[row][ctx->cursor_column]) {
        int col = ctx->cursor_column;
        /* the last character of the row goes away, one in the middle leaves a hole */
        if (col + 1 < SCREEN_COLUMNS && screen->characters[row][col + 1]) {
            screen->characters[row][col] = CC_GAP;
            screen->flash_t0[row][col] = AV_NOPTS_VALUE;
            screen->attrs[row][col] &= ~CC_ATTR_MARK;   /* an attribute code that is erased is gone */
        } else {
            clear_row(screen, row, col);
            while (col > 0 && screen->characters[row][col - 1] == CC_GAP)
                clear_row(screen, row, --col);     /* no transparent tail */
            if (!col)
                UNSET_FLAG(screen->row_used, row);  /* nothing left on the row */
        }
    }
}

/* Whether erasing the cells from column first to last (included) changes what the row shows:
 * backspace and delete to end of row that find nothing visible there (no cell, or only the
 * gaps between characters) leave the display as it was, and must not end the event shown. */
static int erase_changes_row(CCaptionSubContext *ctx, int first, int last)
{
    struct Screen *screen = get_writing_screen(ctx);
    const int row = ctx->cursor_row;
    int col;

    if (!CHECK_FLAG(screen->row_used, row))
        return 0;
    for (col = FFMAX(first, 0); col <= last && col < SCREEN_COLUMNS; col++)
        if (screen->characters[row][col] && screen->characters[row][col] != CC_GAP)
            return 1;
    return 0;
}

static void handle_delete_end_of_row(CCaptionSubContext *ctx)
{
    struct Screen *screen = get_writing_screen(ctx);

    int col = ctx->cursor_column;
    const int row = ctx->cursor_row;

    if (col < SCREEN_COLUMNS) {
        /* the next character takes the attributes of the first one deleted (C.14) if there is a
         * character to the left of it, else those of the last PAC; of a row in use, the cells of an
         * erased one hold stale data */
        const int left = CHECK_FLAG(screen->row_used, row) && col > 0 &&
                         screen->characters[row][col - 1] && screen->characters[row][col - 1] != CC_GAP;

        if (left && screen->characters[row][col] && screen->characters[row][col] != CC_GAP) {
            ctx->cursor_font  = screen->fonts[row][col];
            ctx->cursor_color = screen->colors[row][col];
            ctx->bg_color     = screen->bgs[row][col];
            ctx->cursor_attr  = screen->attrs[row][col] & ~CC_ATTR_MARK;
            ctx->inherit      = 0;
            ctx->keep_attr    = 1;
        } else if (!left) {
            /* no character to the left: the last PAC sets the attributes */
            ctx->cursor_color = ctx->pac_color;
            ctx->cursor_font  = ctx->pac_font;
            ctx->bg_color     = CCCOL_BLACK;
            ctx->cursor_attr  = 0;
        }
        clear_row(screen, ctx->cursor_row, col);
        while (col > 0 && screen->characters[ctx->cursor_row][col - 1] == CC_GAP)
            clear_row(screen, ctx->cursor_row, --col);     /* no transparent tail */
        if (!col)
            UNSET_FLAG(screen->row_used, ctx->cursor_row);  /* nothing left on the row (C.5) */
    }
}

/* Text and attribute cells painted straight onto the displayed memory change the display: emit the state
 * shown until now, so that each painted state starts when its characters arrive. */
static void paint_on_change(CCaptionSubContext *ctx)
{
    if (ctx->mode != CCMODE_PAINTON)
        return;
    ctx->rollup_shown = 0;      /* what is painted on the display is no roll-up any more */
    if (!ctx->real_time)
        display_will_change(ctx);
    ctx->screen_touched = 1;
}

static void handle_char(CCaptionSubContext *ctx, char hi, char lo)
{
    struct Screen *screen = get_writing_screen(ctx);
    const int transparent_space = hi == 0x11 && lo == 0x39;

    /* Text painted straight onto the displayed memory changes the display: emit the state shown
     * until now, so that each painted state starts when its characters arrive. Roll-up text is
     * emitted a line at a time, when the carriage return comes. A transparent space paints
     * nothing unless it covers a character: it leaves a roll-up that is displayed as it is. */
    if (!transparent_space || erase_changes_row(ctx, ctx->cursor_column, ctx->cursor_column))
        paint_on_change(ctx);

    /* a transparent space over a visible cell of a roll-up row erases it: the text it covers is shown
     * until here, not lost from the captions of the row */
    if (transparent_space && ctx->mode == CCMODE_ROLLUP &&
        erase_changes_row(ctx, ctx->cursor_column, ctx->cursor_column))
        display_will_change(ctx);
    else
        rollup_first_write(ctx, screen, !transparent_space && (hi >= 0x20 || lo >= 0x20));
    touch_row(screen, ctx->cursor_row);

    switch (hi) {
      case 0x11:
        ctx->cursor_charset = CCSET_SPECIAL_AMERICAN;
        break;
      case 0x12:
        if (ctx->cursor_column > 0 && !ctx->margin_prev)
            ctx->cursor_column -= 1;
        ctx->cursor_charset = CCSET_EXTENDED_SPANISH_FRENCH_MISC;
        break;
      case 0x13:
        if (ctx->cursor_column > 0 && !ctx->margin_prev)
            ctx->cursor_column -= 1;
        ctx->cursor_charset = CCSET_EXTENDED_PORTUGUESE_GERMAN_DANISH;
        break;
      default:
        ctx->cursor_charset = CCSET_BASIC_AMERICAN;
        write_char(ctx, screen, hi);
        break;
    }

    /* the second byte of a pair of characters is a character or null: other codes are not text */
    if (transparent_space) {
        /* transparent space: a cell that shows the video, not a character (CTA-608-E table 49) */
        write_char(ctx, screen, CC_GAP);
    } else if (lo >= 0x20) {
        write_char(ctx, screen, lo);
    }

    if (ctx->mode != CCMODE_POPON)
        ctx->screen_touched = 1;

    if (lo)
       ff_dlog(ctx->logctx, "(%c,%c)\n", hi, lo);
    else
       ff_dlog(ctx->logctx, "(%c)\n", hi);
}

static int process_cc608(CCaptionSubContext *ctx, uint8_t hi, uint8_t lo)
{
    int ret = 0;

    if (hi == ctx->prev_cmd[0] && lo == ctx->prev_cmd[1]) {
        /* The second of two identical control codes is a redundant copy (CTA-608-E D.2);
         * a third one is a new command. */
        if (hi >= 0x10 && hi <= 0x1f)
            ctx->prev_cmd[0] = ctx->prev_cmd[1] = 0;
        return 0;
    }

    /* set prev command */
    ctx->prev_cmd[0] = hi;
    ctx->prev_cmd[1] = lo;

    /* Bit 3 of a control code's first byte selects data channel 1 or 2;
     * the characters that follow belong to the channel last addressed. */
    if (hi >= 0x10 && hi <= 0x1f) {
        ctx->cur_channel = (hi & 0x08) ? 2 : 1;
        hi &= ~0x08;
    }
    if (ctx->cur_channel != ctx->data_channel)
        return 0;

    /* Text Mode data (characters, positioning, BS, DER, attributes) belongs to the text memory and
     * does not touch the caption: only the commands that leave Text Mode, or that address the caption
     * memories, are acted on (CTA-608-E 7.4). */
    if (ctx->mode == CCMODE_TEXT &&
        !((hi == 0x14 || hi == 0x15) &&
          (lo == 0x20 || (lo >= 0x25 && lo <= 0x27) || lo == 0x29 || lo == 0x2c || lo == 0x2e || lo == 0x2f)))
        return 0;

    /* the cursor stays on the last column after a character written there: what an extended
     * character or a code with an automatic backspace replaces is that character. Data of the
     * other data channel does not change it. */
    ctx->margin_prev = ctx->margin;
    ctx->margin = 0;

    if ( (hi == 0x10 && (lo >= 0x40 && lo <= 0x5f)) ||
       ( (hi >= 0x11 && hi <= 0x17) && (lo >= 0x40 && lo <= 0x7f) ) ) {
        handle_pac(ctx, hi, lo);
    } else if ( ( hi == 0x11 && lo >= 0x20 && lo <= 0x2f ) ||
                ( hi == 0x17 && lo >= 0x2d && lo <= 0x2f) ) {
        handle_textattr(ctx, hi, lo);
    } else if ((hi == 0x10 && lo >= 0x20 && lo <= 0x2f)) {
        handle_bgattr(ctx, hi, lo);
    } else if (hi == 0x14 || hi == 0x15) {
        ctx->inherit = 0;       /* a command ends the run of the last PAC */
        ctx->keep_attr = 0;
        switch (lo) {
        case 0x20:
            /* resume caption loading */
            leave_rollup(ctx);
            ctx->mode = CCMODE_POPON;
            break;
        case 0x21:
            /* backspace: at the first column there is nothing to back up over (C.13) */
            if (ctx->cursor_column > 0) {
                if (ctx->mode != CCMODE_POPON && erase_changes_row(ctx, ctx->cursor_column - 1, ctx->cursor_column - 1))
                    display_will_change(ctx);
                handle_backspace(ctx);
            }
            break;
        case 0x24:
            if (ctx->mode != CCMODE_POPON && erase_changes_row(ctx, ctx->cursor_column, SCREEN_COLUMNS - 1))
                display_will_change(ctx);
            handle_delete_end_of_row(ctx);
            break;
        case 0x25:
        case 0x26:
        case 0x27:
            handle_roll_up_command(ctx, lo - 0x23);
            break;
        case 0x29:
            /* resume direct captioning */
            leave_rollup(ctx);
            ctx->mode = CCMODE_PAINTON;
            break;
        case 0x28:
            /* flash on */
            if (ctx->mode != CCMODE_POPON)
                display_will_change(ctx);
            handle_flash_on(ctx);
            break;
        case 0x2a:
            /* text restart */
        case 0x2b:
            /* resume text display */
            if (ctx->mode != CCMODE_TEXT) {
                leave_rollup(ctx);
                ctx->mode_before_text = ctx->mode;
            }
            ctx->mode = CCMODE_TEXT;
            break;
        case 0x2c:
            /* erase display memory */
            ret = handle_edm(ctx);
            break;
        case 0x2d:
            /* carriage return: it does nothing outside roll-up (47 CFR 15.119(f)(2)(i), (f)(3)(i)) */
            ff_dlog(ctx->logctx, "carriage return\n");
            if (ctx->mode != CCMODE_ROLLUP)
                break;
            if (!ctx->real_time)
                ret = capture_screen(ctx);
            roll_up(ctx);
            reset_attributes(ctx);
            if (ctx->real_time)
                ctx->screen_touched = 1;
            ctx->cursor_column = 0;
            break;
        case 0x2e:
            /* erase buffered (non displayed) memory */
            ctx->screen[!ctx->active_screen].row_used = 0;
            break;
        case 0x2f:
            /* end of caption */
            ff_dlog(ctx->logctx, "handle_eoc\n");
            /* end of caption selects pop-on loading again, from any other style (C.10) */
            ctx->mode = CCMODE_POPON;
            ret = handle_eoc(ctx);
            break;
        default:
            ff_dlog(ctx->logctx, "Unknown command 0x%hhx 0x%hhx\n", hi, lo);
            break;
        }
    } else if (hi >= 0x11 && hi <= 0x13) {
        /* Special characters */
        handle_char(ctx, hi, lo);
    } else if (hi >= 0x20) {
        /* Standard characters (always in pairs) */
        handle_char(ctx, hi, lo);
        ctx->prev_cmd[0] = ctx->prev_cmd[1] = 0;
    } else if (hi == 0x17 && lo >= 0x21 && lo <= 0x23) {
        /* Tab offsets (spacing) */
        ctx->cursor_column = FFMIN(ctx->cursor_column + lo - 0x20, SCREEN_COLUMNS - 1);
    } else {
        /* Ignoring all other non data code */
        ff_dlog(ctx->logctx, "Unknown command 0x%hhx 0x%hhx\n", hi, lo);
    }

    return ret;
}

/**
 * Add a caption to the subtitle as one ASS event per row: libass honours only
 * the first \\pos of an event, so the rows of a caption (separated by '\n' in
 * the buffer) cannot share one.
 */
static int add_rows(CCaptionSubContext *ctx, AVSubtitle *sub, const char *str,
                    unsigned *nb_rect_allocated)
{
    int ret;

    do {
        const char *end = strchr(str, '\n');
        /* a line break after every row but the last keeps the text of
         * the event the same for converters that join the events */
        char *row = end ? av_asprintf("%.*s\\N", (int)(end - str), str) : av_strdup(str);

        if (!row)
            return AVERROR(ENOMEM);
        ret = ff_ass_add_rect2(sub, row, ctx->readorder++, 0, NULL, NULL, nb_rect_allocated);
        av_free(row);
        if (ret < 0)
            return ret;
        str = end ? end + 1 : NULL;
    } while (str);

    return 0;
}

/* CTA-608-E C.21: after 45 frames without valid data the display is erased and disabled; it is
 * enabled again after n consecutive valid frames, n between 12 and 18. */
#define CC_LOSS_OF_DATA_PAIRS 45
#define CC_ENABLE_PAIRS 15

static int handle_loss_of_data(CCaptionSubContext *ctx)
{
    int ret = 0;

    /* what was displayed ends here; what was loaded while the display was disabled never was */
    if (!ctx->disabled) {
        if (ctx->real_time)
            ctx->show_now = 1;
        else
            ret = capture_screen(ctx);
    }
    ctx->screen[0].row_used = 0;
    ctx->screen[1].row_used = 0;
    ctx->bg_color = CCCOL_BLACK;
    ctx->cursor_attr &= ~CC_BG_MASK;
    ctx->disabled = 1;
    ctx->good_pairs = 0;
    return ret;
}

static int decode(AVCodecContext *avctx, AVSubtitle *sub,
                  int *got_sub, const AVPacket *avpkt)
{
    CCaptionSubContext *ctx = avctx->priv_data;
    int64_t in_time = sub->pts;
    int64_t start_time;
    int64_t end_time;
    const uint8_t *bptr = avpkt->data;
    int len = avpkt->size - avpkt->size % 3;    /* a partial triplet at the end is not a pair */
    int ret = 0;
    int i;
    unsigned nb_rect_allocated = 0;

    ctx->capture_error = 0;     /* an error of an earlier call was reported then */
    if (in_time != AV_NOPTS_VALUE)
        ctx->last_pts = in_time;
    /* a packet without a time is at the time of the last one that had one (the flashing needs it) */
    ctx->now = in_time != AV_NOPTS_VALUE ? in_time : ctx->last_pts;
    /* at the start and after a flush the times of the captures before mean nothing: the timeline
     * starts with the first packet that has a time, and what is shown began when it was written */
    if (ctx->time_reset && in_time != AV_NOPTS_VALUE) {
        ctx->buffer_time[1] = in_time;
        start_displayed_flash(ctx);
        ctx->time_reset = 0;
    }

    /* cc_valid is not a validity flag: what a triplet means depends on where it is in cc_data()
     * (CTA-708-E 4.3.1, figure 2). The field triplets that begin the structure are the CEA-608
     * segment, and there cc_valid 0 means that no waveform is generated for the field. After the
     * first DTVCC triplet or padding, cc_valid 0 is padding whatever its cc_type. */
    int in_608_segment = 1;

    for (i = 0; i < len; i += 3) {
        uint8_t hi, cc_type = bptr[i] & 1;
        int invalid, lost = 0, loss_now = 0;

        if ((bptr[i] & 3) >= 2)
            in_608_segment = 0;
        else if (!in_608_segment && !(bptr[i] & 4))
            continue;       /* padding */

        if (ctx->data_field < 0)
            ctx->data_field = cc_type;

        invalid = validate_cc_data_pair(bptr + i, &hi);

        if ((bptr[i] & 3) < 2 && cc_type == ctx->data_field) {
            /* a pair of the selected field whose data failed the check between two identical
             * control codes makes the second one a command of its own (D.2). One that carries no
             * data at all (cc_valid 0: a filler between the pictures that carry the codes, as when
             * a stream with a higher frame rate sends a pair every other picture) does not: the
             * two copies are still consecutive pairs of the field. Both count towards a loss of
             * data (C.21), as does a parity error in either byte; a bad first byte is shown as a
             * solid block like before, and the pair is processed unless the data was lost. */
            if (invalid && (bptr[i] & 4))
                ctx->prev_cmd[0] = ctx->prev_cmd[1] = 0;
            if (!(bptr[i] & 4) || !av_parity(bptr[i + 1]) || !av_parity(bptr[i + 2])) {
                ctx->good_pairs = 0;
                if (ctx->invalid_pairs < CC_LOSS_OF_DATA_PAIRS &&
                    ++ctx->invalid_pairs == CC_LOSS_OF_DATA_PAIRS) {
                    ret = handle_loss_of_data(ctx);
                    if (ret < 0)
                        return ret;
                    loss_now = 1;
                }
            } else {
                ctx->invalid_pairs = 0;
                /* the data of the pairs that are counted is kept, the display waits */
                if (ctx->disabled && ++ctx->good_pairs >= CC_ENABLE_PAIRS) {
                    ctx->disabled = 0;
                    start_displayed_flash(ctx);     /* what was loaded meanwhile flashes from when it is shown */
                    if (ctx->real_time)
                        ctx->show_now = 1;
                    else if (ctx->last_pts != AV_NOPTS_VALUE)
                        ctx->buffer_time[1] = ctx->last_pts;     /* the time of this packet */
                }
            }
            /* nothing of a run of invalid pairs is processed */
            lost = ctx->invalid_pairs >= CC_LOSS_OF_DATA_PAIRS;
        }

        /* the pair that completes a loss of data is not processed: the display was erased */
        if (!lost && !invalid && cc_type == ctx->data_field) {
            /* The copy of a control code whose first byte fails the parity check is still the copy
             * (47 CFR 15.119(i)(4)): its second byte is the one of the command before. It is not
             * text, and a third copy is a new command, as for a copy that passes. */
            if (!av_parity(bptr[i + 1]) && ctx->prev_cmd[0] >= 0x10 && ctx->prev_cmd[0] <= 0x1f &&
                (bptr[i + 2] & 0x7f) == ctx->prev_cmd[1]) {
                ctx->prev_cmd[0] = ctx->prev_cmd[1] = 0;
            } else {
                ret = process_cc608(ctx, hi & 0x7f, bptr[i + 2] & 0x7f);
                if (ret < 0)
                    return ret;
            }
        }
        if (ctx->capture_error) {
            ret = ctx->capture_error;
            ctx->capture_error = 0;
            return ret;
        }

        if (!ctx->buffer_changed)
            continue;
        ctx->buffer_changed = 0;

        /* while the display is disabled nothing is shown: the loss of data itself is */
        if (ctx->disabled && !loss_now)
            continue;

        /* a packet without a time ends the states it changes at the last time there was: they are not
         * given an interval that was emitted already */
        update_time(ctx, in_time != AV_NOPTS_VALUE ? in_time : ctx->last_pts);

        if (ctx->buffer.str[0]) {
            ff_dlog(avctx, "cdp writing data (%s)\n", ctx->buffer.str);
            /* buffered events start when the previous one ended */
            start_time = ctx->buffer_time[0];
            end_time = ctx->buffer_time[1];
            /* several changes in one packet: the states in between lasted no time and are not shown */
            if (end_time <= start_time)
                continue;
            /* the states that last an instant (text typed after a carriage return) say nothing
             * about how long a caption stays */
            if (av_sat_sub64(end_time, start_time) >= CC_MIN_DURATION_US)
                ctx->last_dur = av_sat_sub64(end_time, start_time);
            sub->pts = start_time;
            sub->end_display_time = FFMIN(av_rescale_q(av_sat_sub64(end_time, start_time),
                                                       AV_TIME_BASE_Q, ms_tb), UINT32_MAX);
            ret = add_rows(ctx, sub, ctx->buffer.str, &nb_rect_allocated);
            if (ret < 0)
                return ret;
        }
    }

    if (!bptr && !ctx->real_time && !ctx->disabled) {
        /* end of stream: what is still displayed */
        ret = capture_screen(ctx);
        if (ret < 0)
            return ret;
        ctx->buffer_changed = 0;
        if (ctx->buffer.str[0]) {
            ret = add_rows(ctx, sub, ctx->buffer.str, &nb_rect_allocated);
            if (ret < 0)
                return ret;
            sub->pts = ctx->buffer_time[1];
            if (ctx->last_dur)
                sub->end_display_time = FFMIN(av_rescale_q(ctx->last_dur, AV_TIME_BASE_Q, ms_tb), UINT32_MAX);
            else if (ctx->buffer_time[0] != AV_NOPTS_VALUE && ctx->buffer_time[1] > ctx->buffer_time[0])
                sub->end_display_time = FFMIN(av_rescale_q(av_sat_sub64(ctx->buffer_time[1], ctx->buffer_time[0]),
                                                           AV_TIME_BASE_Q, ms_tb), UINT32_MAX);
            else    /* no later time: 20 ms per character shown, whatever the markup around them */
                sub->end_display_time = ctx->visible_chars * 20;
            /* once only, however often the decoder is drained */
            av_bprint_clear(&ctx->buffer);
            ctx->screen[0].row_used = 0;
            ctx->screen[1].row_used = 0;
        }
    }

    if (ctx->real_time) {
        /* end of stream: an update that is still held back by the latency is shown with the last packet's time */
        const int drain = !bptr && ctx->screen_touched && ctx->last_pts != AV_NOPTS_VALUE;

        /* A packet without a time (the end of the stream, or a demuxer or filter that left it out) is shown at the
         * time of the last packet that had one; before any there is no time to show the screen at, so it waits
         * for the first packet that has one. */
        if (in_time == AV_NOPTS_VALUE)
            ctx->now = in_time = ctx->last_pts;
        /* The screen is serialised once, as the packet leaves it: the states in between lasted no time.
         * The commands that change it for good (EDM, EOC, loss of data) ask for it at once, typing
         * waits for the latency. While the display is disabled it shows nothing. */
        if (in_time != AV_NOPTS_VALUE &&
            (ctx->show_now ||
             (!ctx->disabled && ctx->screen_touched &&
              (drain || in_time >= av_sat_add64(ctx->last_real_time,
                                                av_rescale_q(ctx->real_time_latency_msec, ms_tb, AV_TIME_BASE_Q)))))) {
            const char *shown = "";

            ctx->show_now = 0;
            ctx->screen_touched = 0;
            if (!ctx->disabled) {
                ret = capture_screen(ctx);
                if (ret < 0)
                    return ret;
                ctx->buffer_changed = 0;
                shown = ctx->buffer.str;
            }
            if (*shown || !ctx->display_empty) {
                ctx->display_empty = !*shown;
                ret = add_rows(ctx, sub, shown, &nb_rect_allocated);
                if (ret < 0)
                    return ret;
                sub->pts = in_time;
                sub->end_display_time = -1;
                /* the periodic updates are spaced from the last event, not from a check that
                 * found nothing to emit */
                ctx->last_real_time = in_time;
            }
        }
    }

    *got_sub = sub->num_rects > 0;
    return avpkt->size;
}

#define OFFSET(x) offsetof(CCaptionSubContext, x)
#define SD AV_OPT_FLAG_SUBTITLE_PARAM | AV_OPT_FLAG_DECODING_PARAM
static const AVOption options[] = {
    { "real_time", "emit subtitle events as they are decoded for real-time display", OFFSET(real_time), AV_OPT_TYPE_BOOL, { .i64 = 0 }, 0, 1, SD },
    { "real_time_latency_msec", "minimum elapsed time between periodic real-time subtitle updates", OFFSET(real_time_latency_msec), AV_OPT_TYPE_INT, { .i64 = 200 }, 0, 500, SD },
    { "data_field", "select data field", OFFSET(data_field), AV_OPT_TYPE_INT, { .i64 = -1 }, -1, 1, SD, .unit = "data_field" },
    { "auto",   "pick first one that appears", 0, AV_OPT_TYPE_CONST, { .i64 =-1 }, 0, 0, SD, .unit = "data_field" },
    { "first",  NULL, 0, AV_OPT_TYPE_CONST, { .i64 = 0 }, 0, 0, SD, .unit = "data_field" },
    { "second", NULL, 0, AV_OPT_TYPE_CONST, { .i64 = 1 }, 0, 0, SD, .unit = "data_field" },
    { "data_channel", "select data channel (1: CC1/CC3, 2: CC2/CC4)", OFFSET(data_channel), AV_OPT_TYPE_INT, { .i64 = 1 }, 1, 2, SD },
    {NULL}
};

static const AVClass ccaption_dec_class = {
    .class_name = "Closed Captions Decoder",
    .item_name  = av_default_item_name,
    .option     = options,
    .version    = LIBAVUTIL_VERSION_INT,
};

const FFCodec ff_ccaption_decoder = {
    .p.name         = "cc_dec",
    CODEC_LONG_NAME("Closed Captions (EIA-608 / CEA-708)"),
    .p.type         = AVMEDIA_TYPE_SUBTITLE,
    .p.id           = AV_CODEC_ID_EIA_608,
    .p.priv_class   = &ccaption_dec_class,
    .p.capabilities = AV_CODEC_CAP_DELAY,
    .priv_data_size = sizeof(CCaptionSubContext),
    .init           = init_decoder,
    .close          = close_decoder,
    .flush          = flush_decoder,
    FF_CODEC_DECODE_SUB_CB(decode),
};
