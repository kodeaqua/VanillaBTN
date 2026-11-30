#include <psyz.h>
#include <libetc.h>
#include <libgpu.h>
#include <psyz/gte.h>
#include <SDL3/SDL_video.h>
#include <stdio.h>
#include <string.h>
#include "geometry_precision.h"

enum {
    DRAW_SIZE = 256,
    TILE_SIZE = 4,
    TILE_PIXELS = TILE_SIZE * TILE_SIZE,
    TILE_ORIGIN = 32,
    COLOR_MAX = 31,
    COLOR_MASK = 0x7fff,
    PIXEL_MASK_BIT = 0x8000,
    FORCE_MASK = 1,
    CHECK_MASK = 2,
    RGB888_MAX = 255,
    RGB888_SHIFT = 3,
    DITHER_RED = 64,
    DITHER_GREEN = 65,
    DITHER_BLUE = 66,
    INDEXED_TEXTURE = 0,
    INDEXED_8_BIT_TEXTURE = 1,
    DIRECT_COLOR_TEXTURE = 2,
    TEXTURE_PAGE_SIZE = 256,
    SPRITE_FLIP_X = 0x1000,
    SPRITE_FLIP_Y = 0x2000,
    VRAM_WIDTH = 1024,
    VRAM_HEIGHT = 512,
    TEXTURE_PAGE_X_STEP = 64,
    LAST_TEXTURE_PAGE_X = VRAM_WIDTH - TEXTURE_PAGE_X_STEP,
    LAST_CLUT_X = VRAM_WIDTH - 16,
    WORD_BLOCK_SIZE = 2,
    COPY_SAMPLE_X = DRAW_SIZE - TILE_ORIGIN,
};

static unsigned rgb555(unsigned r, unsigned g, unsigned b) { return r | (g << 5) | (b << 10); }

static void select_draw_mode(int tpage, int dither) {
    DR_MODE mode;
    SetDrawMode(&mode, 1, dither, tpage, NULL);
    termPrim(&mode);
    DrawOTag((OT_TYPE *)&mode);
}

static void draw_gp0(u32 word) {
    DR_ENV command = {0};
    setlen(&command, 1);
    command.code[0] = word;
    termPrim(&command);
    DrawOTag((OT_TYPE *)&command);
}

static void select_mask(unsigned flags) { draw_gp0(0xe6000000u | flags); }

static void draw_tile(int x, int y, unsigned r, unsigned g, unsigned b, int semi_transparent) {
    POLY_G4 quad = {0};
    SetPolyG4(&quad);
    setXY4(&quad, x, y, x + TILE_SIZE, y, x, y + TILE_SIZE, x + TILE_SIZE, y + TILE_SIZE);
    setRGB0(&quad, r, g, b);
    setRGB1(&quad, r, g, b);
    setRGB2(&quad, r, g, b);
    setRGB3(&quad, r, g, b);
    setSemiTrans(&quad, semi_transparent);
    termPrim(&quad);
    DrawOTag((OT_TYPE *)&quad);
}

static void read_tile(int x, int y, u16 pixels[TILE_PIXELS]) {
    RECT rect = {x, y, TILE_SIZE, TILE_SIZE};
    u_long transfer[TILE_PIXELS * sizeof(u16) / sizeof(u_long)] = {0};
    StoreImage(&rect, transfer);
    DrawSync(0);
    memcpy(pixels, transfer, sizeof(transfer));
}

static const int dither_offsets[TILE_SIZE][TILE_SIZE] = {
    {-4, 0, -3, 1},
    {2, -2, 3, -1},
    {-3, 1, -4, 0},
    {3, -1, 2, -2},
};

static int check_dither_pixels(int x, int y, int r, int g, int b, int enabled) {
    u16 pixels[TILE_PIXELS];
    read_tile(x, y, pixels);
    for (int row = 0; row < TILE_SIZE; ++row) {
        for (int col = 0; col < TILE_SIZE; ++col) {
            int delta = enabled ? dither_offsets[(y + row) % TILE_SIZE][(x + col) % TILE_SIZE] : 0;
            unsigned expected = rgb555((r + delta) >> RGB888_SHIFT, (g + delta) >> RGB888_SHIFT,
                                       (b + delta) >> RGB888_SHIFT);
            unsigned actual = pixels[row * TILE_SIZE + col] & COLOR_MASK;
            if (actual != expected) {
                fprintf(stderr, "dither %d at (%d,%d): got %04x, expected %04x\n", enabled, x + col,
                        y + row, actual, expected);
                return 1;
            }
        }
    }
    return 0;
}

static int check_dither(int x, int y, int enabled) {
    select_draw_mode(0, enabled);
    draw_tile(x, y, DITHER_RED, DITHER_GREEN, DITHER_BLUE, 0);
    return check_dither_pixels(x, y, DITHER_RED, DITHER_GREEN, DITHER_BLUE, enabled);
}

static int check_flat_line(int vertical, int reverse, int dither) {
    enum { FIRST_PIXEL = 1, LAST_PIXEL = TILE_SIZE - 1, RED = 8 };
    const unsigned line_pixels[TILE_SIZE] = {0, RED, RED - dither, RED};
    const int start = TILE_ORIGIN + (reverse ? LAST_PIXEL : FIRST_PIXEL);
    const int end = TILE_ORIGIN + (reverse ? FIRST_PIXEL : LAST_PIXEL);
    LINE_F2 line = {0};
    SetLineF2(&line);
    setXY2(&line, vertical ? TILE_ORIGIN : start, vertical ? start : TILE_ORIGIN,
           vertical ? TILE_ORIGIN : end, vertical ? end : TILE_ORIGIN);
    setRGB0(&line, RED << RGB888_SHIFT, 0, 0);
    termPrim(&line);

    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
    select_draw_mode(0, dither);
    DrawOTag((OT_TYPE *)&line);
    u16 pixels[TILE_PIXELS];
    read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
    for (int row = 0; row < TILE_SIZE; ++row) {
        for (int col = 0; col < TILE_SIZE; ++col) {
            int along = vertical ? row : col;
            int across = vertical ? col : row;
            unsigned expected = across == 0 ? line_pixels[along] : 0;
            unsigned actual = pixels[row * TILE_SIZE + col] & COLOR_MASK;
            if (actual != expected) {
                fprintf(stderr, "line vertical=%d reverse=%d at (%d,%d): got %04x, expected %04x\n",
                        vertical, reverse, col, row, actual, expected);
                return 1;
            }
        }
    }
    return 0;
}

static int check_point_line(void) {
    enum { POINT_OFFSET = 1, POINT = TILE_ORIGIN + POINT_OFFSET };
    LINE_G2 line = {0};
    SetLineG2(&line);
    setXY2(&line, POINT, POINT, POINT, POINT);
    setRGB0(&line, RGB888_MAX, 0, 0);
    setRGB1(&line, 0, 0, RGB888_MAX);
    termPrim(&line);

    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
    DrawOTag((OT_TYPE *)&line);
    u16 pixels[TILE_PIXELS];
    read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        unsigned expected = i == POINT_OFFSET * (TILE_SIZE + 1) ? COLOR_MAX : 0;
        unsigned actual = pixels[i] & COLOR_MASK;
        if (actual != expected) {
            fprintf(stderr, "single-point Gouraud line at pixel %d: got %04x, expected %04x\n", i,
                    actual, expected);
            return 1;
        }
    }
    return 0;
}

static int check_large_line(int vertical, int oversized) {
    enum { WIDTH_LIMIT = 1023, HEIGHT_LIMIT = 511 };
    const int length = (vertical ? HEIGHT_LIMIT : WIDTH_LIMIT) + oversized;
    const int start = -(length + 1) / 2;
    const int end = start + length;
    LINE_F2 line = {0};
    SetLineF2(&line);
    setXY2(&line, vertical ? TILE_ORIGIN : start, vertical ? start : TILE_ORIGIN,
           vertical ? TILE_ORIGIN : end, vertical ? end : TILE_ORIGIN);
    setRGB0(&line, RGB888_MAX, 0, 0);
    termPrim(&line);

    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
    DrawOTag((OT_TYPE *)&line);
    u16 pixels[TILE_PIXELS];
    read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        int across = vertical ? i % TILE_SIZE : i / TILE_SIZE;
        unsigned expected = !oversized && across == 0 ? COLOR_MAX : 0;
        unsigned actual = pixels[i] & COLOR_MASK;
        if (actual != expected) {
            fprintf(stderr, "line length %d vertical=%d at pixel %d: got %04x, expected %04x\n",
                    length, vertical, i, actual, expected);
            return 1;
        }
    }
    return 0;
}

static int check_sloped_and_shaded_lines(void) {
    enum {
        FLAT_RED = 0x400000ff,
        SHADED_RED = 0x500000ff,
        SHADED_BLUE = 0x50ff0000,
        SHADED_RED_POLYLINE = 0x580000ff,
        FLAT_RED_POLYLINE = 0x480000ff,
        ADDITIVE_RED_POLYLINE = 0x4a000040,
        POLYLINE_END = 0x50005000,
    };
#define LINE_XY(x, y) ((TILE_ORIGIN + (x)) | ((TILE_ORIGIN + (y)) << 16))
    /* RGB555 words read from the same GP0 packets in Beetle PSX software. */
    static const struct {
        const char *name;
        int count;
        int dither;
        u32 words[10];
        u16 expected[TILE_PIXELS];
    } cases[] = {
        {"shallow +",
         3,
         0,
         {FLAT_RED, LINE_XY(0, 0), LINE_XY(2, 1)},
         {[0] = 31, [5] = 31, [6] = 31}},
        {"shallow - reversed",
         3,
         0,
         {FLAT_RED, LINE_XY(2, 1), LINE_XY(0, 2)},
         {[5] = 31, [6] = 31, [8] = 31}},
        {"steep +", 3, 0, {FLAT_RED, LINE_XY(0, 0), LINE_XY(1, 2)}, {[0] = 31, [4] = 31, [9] = 31}},
        {"steep - reversed",
         3,
         0,
         {FLAT_RED, LINE_XY(1, 0), LINE_XY(0, 2)},
         {[1] = 31, [4] = 31, [8] = 31}},
        {"Gouraud horizontal",
         4,
         0,
         {SHADED_RED, LINE_XY(0, 0), 0xff0000, LINE_XY(3, 0)},
         {0x001f, 0x2815, 0x540a, 0x7c00}},
        {"Gouraud vertical reversed",
         4,
         0,
         {SHADED_BLUE, LINE_XY(0, 3), 0x0000ff, LINE_XY(0, 0)},
         {[0] = 0x001f, [4] = 0x2815, [8] = 0x540a, [12] = 0x7c00}},
        {"Gouraud diagonal reversed",
         4,
         0,
         {SHADED_RED, LINE_XY(3, 0), 0xff0000, LINE_XY(0, 3)},
         {[3] = 0x001f, [6] = 0x2815, [9] = 0x540a, [12] = 0x7c00}},
        {"Gouraud dither",
         4,
         1,
         {0x50424140, LINE_XY(0, 0), 0x484643, LINE_XY(3, 2)},
         {[0] = 0x1ce7, [5] = 0x2107, [6] = 0x2508, [11] = 0x2508}},
        {"Gouraud dither disabled",
         4,
         0,
         {0x50424140, LINE_XY(0, 0), 0x484643, LINE_XY(3, 2)},
         {[0] = 0x2108, [5] = 0x2108, [6] = 0x2108, [11] = 0x2508}},
        {"blended polyline join",
         5,
         0,
         {ADDITIVE_RED_POLYLINE, LINE_XY(0, 0), LINE_XY(2, 1), LINE_XY(3, 3), POLYLINE_END},
         {[0] = 8, [5] = 8, [6] = 16, [10] = 8, [15] = 8}},
        {"Gouraud polyline join",
         7,
         0,
         {SHADED_RED_POLYLINE, LINE_XY(0, 0), 0x00ff00, LINE_XY(2, 1), 0xff0000, LINE_XY(3, 3),
          POLYLINE_END},
         {[0] = 0x001f, [5] = 0x0210, [6] = 0x03e0, [10] = 0x4200, [15] = 0x7c00}},
        {"extended polyline followed by a line",
         10,
         0,
         {FLAT_RED_POLYLINE, LINE_XY(0, 0), LINE_XY(1, 0), LINE_XY(1, 1), LINE_XY(2, 1),
          LINE_XY(2, 2), POLYLINE_END, 0x4000ff00, LINE_XY(0, 3), LINE_XY(3, 3)},
         {[0] = 31,
          [1] = 31,
          [5] = 31,
          [6] = 31,
          [10] = 31,
          [12] = 0x03e0,
          [13] = 0x03e0,
          [14] = 0x03e0,
          [15] = 0x03e0}},
    };
#undef LINE_XY
    int failures = 0;
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        DR_ENV command = {0};
        setlen(&command, cases[c].count);
        memcpy(command.code, cases[c].words, cases[c].count * sizeof(u32));
        termPrim(&command);

        select_draw_mode(0, 0);
        draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
        select_draw_mode(getTPage(0, 1, 0, 0), cases[c].dither);
        DrawOTag((OT_TYPE *)&command);
        u16 words[TILE_PIXELS];
        read_tile(TILE_ORIGIN, TILE_ORIGIN, words);
        for (int i = 0; i < TILE_PIXELS; ++i) {
            if (words[i] != cases[c].expected[i]) {
                fprintf(stderr, "%s at (%d,%d): got %04x, expected %04x\n", cases[c].name,
                        i % TILE_SIZE, i / TILE_SIZE, words[i], cases[c].expected[i]);
                ++failures;
                break;
            }
        }
    }
    return failures;
}

static int check_sdk_polyline(void) {
    const int o = TILE_ORIGIN;
    LINE_F4 line = {0};
    SetLineF4(&line);
    setXY4(&line, o + 1, o + 1, o + 2, o + 1, o + 2, o + 2, o + 3, o + 2);
    setRGB0(&line, RGB888_MAX, 0, 0);
    termPrim(&line);

    select_draw_mode(0, 0);
    draw_tile(o, o, 0, 0, 0, 0);
    DrawOTag((OT_TYPE *)&line);
    draw_tile(o, o + 3, 0, RGB888_MAX, 0, 0);
    u16 words[TILE_PIXELS];
    read_tile(o, o, words);
    const u16 expected[TILE_PIXELS] = {
        [5] = COLOR_MAX,       [6] = COLOR_MAX,       [10] = COLOR_MAX,      [11] = COLOR_MAX,
        [12] = COLOR_MAX << 5, [13] = COLOR_MAX << 5, [14] = COLOR_MAX << 5, [15] = COLOR_MAX << 5,
    };
    for (int i = 0; i < TILE_PIXELS; ++i) {
        if (words[i] != expected[i]) {
            fprintf(stderr, "SDK polyline and next draw at word %d: got %04x, expected %04x\n", i,
                    words[i], expected[i]);
            return 1;
        }
    }
    return 0;
}

static int check_blend(int blend, unsigned expected) {
    u16 pixels[TILE_PIXELS];
    select_draw_mode(getTPage(0, blend, 0, 0), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 5 << RGB888_SHIFT, 19 << RGB888_SHIFT, 28 << RGB888_SHIFT,
              0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 7 << RGB888_SHIFT, 11 << RGB888_SHIFT, 9 << RGB888_SHIFT,
              1);
    read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
    for (unsigned i = 0; i < TILE_PIXELS; ++i) {
        unsigned actual = pixels[i] & COLOR_MASK;
        if (actual != expected) {
            fprintf(stderr, "blend %d at pixel %u: got %04x, expected %04x\n", blend, i, actual,
                    expected);
            return 1;
        }
    }
    return 0;
}

static void sample_texture(int x, int clut, int u, int v) {
    SPRT sprite = {0};
    SetSprt(&sprite);
    setXY0(&sprite, x, TILE_ORIGIN);
    setWH(&sprite, TILE_SIZE, TILE_SIZE);
    setUV0(&sprite, u, v);
    setShadeTex(&sprite, 1);
    sprite.clut = clut;
    termPrim(&sprite);
    DrawOTag((OT_TYPE *)&sprite);
}

static void sample_vram_row(int x, int y, int row, int width) {
    SPRT sprite = {0};
    SetSprt(&sprite);
    setXY0(&sprite, COPY_SAMPLE_X, TILE_ORIGIN + row);
    setWH(&sprite, width, 1);
    setUV0(&sprite, x % TEXTURE_PAGE_X_STEP, y % TEXTURE_PAGE_SIZE);
    setShadeTex(&sprite, 1);
    termPrim(&sprite);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, x, y), 0);
    DrawOTag((OT_TYPE *)&sprite);
}

static int check_uniform_tile(int x, unsigned expected, unsigned mask, const char *source) {
    u16 pixels[TILE_PIXELS];
    read_tile(x, TILE_ORIGIN, pixels);
    for (unsigned i = 0; i < TILE_PIXELS; ++i) {
        unsigned actual = pixels[i] & mask;
        if (actual != expected) {
            fprintf(stderr, "%s at pixel %u: got %04x, expected %04x\n", source, i, actual,
                    expected);
            return 1;
        }
    }
    return 0;
}

static int check_texture(int x, unsigned expected, const char *source) {
    return check_uniform_tile(x, expected, COLOR_MASK, source);
}

static int check_primitive_masks(void) {
    enum { NEXT_X = TILE_ORIGIN + TILE_SIZE, WORD_MASK = COLOR_MASK | PIXEL_MASK_BIT };
    select_draw_mode(0, 0);
    select_mask(0);
    draw_tile(NEXT_X, TILE_ORIGIN, 0, 0, 0, 0);
    select_mask(FORCE_MASK);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    select_mask(CHECK_MASK);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, RGB888_MAX, 0);
    draw_tile(NEXT_X, TILE_ORIGIN, 0, 0, RGB888_MAX, 0);

    int failures = check_uniform_tile(TILE_ORIGIN, PIXEL_MASK_BIT | COLOR_MAX, WORD_MASK,
                                      "mask protection follows the preceding draw");
    failures += check_uniform_tile(NEXT_X, rgb555(0, 0, COLOR_MAX), WORD_MASK,
                                   "unmasked draw leaves bit 15 clear");
    select_mask(FORCE_MASK | CHECK_MASK);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, RGB888_MAX, 0, 0);
    draw_tile(NEXT_X, TILE_ORIGIN, 0, RGB888_MAX, 0, 0);
    failures += check_uniform_tile(TILE_ORIGIN, PIXEL_MASK_BIT | COLOR_MAX, WORD_MASK,
                                   "force and check preserve a protected pixel");
    failures += check_uniform_tile(NEXT_X, PIXEL_MASK_BIT | rgb555(0, COLOR_MAX, 0), WORD_MASK,
                                   "force and check mark an unprotected pixel");
    select_mask(0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 1);
    failures += check_uniform_tile(TILE_ORIGIN, COLOR_MAX / 2, WORD_MASK,
                                   "untextured blend clears the previous mask bit");
    return failures;
}

static int check_vram_fill_mask(void) {
    enum { FILL_WIDTH = 16, WORD_MASK = COLOR_MASK | PIXEL_MASK_BIT };
    TILE fill = {0};
    SetTile(&fill);
    setcode(&fill, 0x02);
    setXY0(&fill, TILE_ORIGIN, TILE_ORIGIN);
    setWH(&fill, FILL_WIDTH, TILE_SIZE);
    setRGB0(&fill, 0, RGB888_MAX, 0);
    termPrim(&fill);

    select_draw_mode(0, 0);
    select_mask(FORCE_MASK);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    select_mask(FORCE_MASK | CHECK_MASK);
    DrawOTag((OT_TYPE *)&fill);
    int failures = check_uniform_tile(TILE_ORIGIN, rgb555(0, COLOR_MAX, 0), WORD_MASK,
                                      "VRAM fill ignores both mask settings");
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    failures += check_uniform_tile(TILE_ORIGIN, PIXEL_MASK_BIT | COLOR_MAX, WORD_MASK,
                                   "VRAM fill leaves the mask setting active");
    select_mask(0);
    return failures;
}

static int check_blend_precision(void) {
    enum {
        HALF = 0,
        ADD = 1,
        SUBTRACT = 2,
        QUARTER = 3,
        LOW_RED = 1 << RGB888_SHIFT,
        SECOND_X = TILE_ORIGIN + 2 * TILE_SIZE,
    };
    select_draw_mode(getTPage(0, HALF, 0, 0), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
    draw_tile(SECOND_X, TILE_ORIGIN, 0, 0, 0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 5 << RGB888_SHIFT, 0, 0, 1);
    draw_tile(SECOND_X, TILE_ORIGIN, 7 << RGB888_SHIFT, 0, 0, 1);
    int failures = check_texture(TILE_ORIGIN, 2, "truncate odd half blend");
    failures += check_texture(SECOND_X, 3, "disjoint half blend");

    select_draw_mode(getTPage(0, ADD, 0, 0), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
    for (int i = 0; i < COLOR_MAX; ++i) {
        draw_tile(TILE_ORIGIN, TILE_ORIGIN, LOW_RED, 0, 0, 1);
    }
    failures += check_texture(TILE_ORIGIN, COLOR_MAX, "add one 31 times");

    select_draw_mode(getTPage(0, SUBTRACT, 0, 0), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, LOW_RED, 0, 0, 1);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, LOW_RED, 0, 0, 1);
    select_draw_mode(getTPage(0, QUARTER, 0, 0), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 7 << RGB888_SHIFT, 0, 0, 1);
    failures += check_texture(TILE_ORIGIN, COLOR_MAX - 1, "mixed subtraction and quarter add");
    return failures;
}

static void load_striped_tile(int x, int y, const u16 row[TILE_SIZE]) {
    RECT rect = {x, y, TILE_SIZE, TILE_SIZE};
    u16 image[TILE_PIXELS];
    u_long transfer[TILE_PIXELS * sizeof(u16) / sizeof(u_long)];
    for (int i = 0; i < TILE_SIZE; ++i) {
        memcpy(&image[i * TILE_SIZE], row, TILE_SIZE * sizeof(*row));
    }
    memcpy(transfer, image, sizeof(image));
    LoadImage(&rect, transfer);
}

static int check_striped_tile(int x, const u16 expected[TILE_SIZE], const char *source) {
    u16 pixels[TILE_PIXELS];
    read_tile(x, TILE_ORIGIN, pixels);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        if (pixels[i] != expected[i % TILE_SIZE]) {
            fprintf(stderr, "%s at pixel %d: got %04x, expected %04x\n", source, i, pixels[i],
                    expected[i % TILE_SIZE]);
            return 1;
        }
    }
    return 0;
}

static int check_masked_transfers(void) {
    enum { SOURCE_X = 448, SOURCE_Y = 256, ALL_MASKS = FORCE_MASK | CHECK_MASK };
    const u16 base[TILE_SIZE] = {PIXEL_MASK_BIT | 3, 6, 9, PIXEL_MASK_BIT | 12};
    const u16 source[TILE_SIZE] = {5, PIXEL_MASK_BIT | 7, 0, 11};
    RECT source_rect = {SOURCE_X, SOURCE_Y, TILE_SIZE, TILE_SIZE};
    RECT self = {TILE_ORIGIN, TILE_ORIGIN, TILE_SIZE, TILE_SIZE};
    select_mask(0);
    load_striped_tile(SOURCE_X, SOURCE_Y, source);

    int failures = 0;
    for (unsigned flags = 0; flags <= ALL_MASKS; ++flags) {
        u16 expected[TILE_SIZE];
        for (int i = 0; i < TILE_SIZE; ++i) {
            expected[i] = (flags & CHECK_MASK) && (base[i] & PIXEL_MASK_BIT)
                              ? base[i]
                              : source[i] | ((flags & FORCE_MASK) ? PIXEL_MASK_BIT : 0);
        }
        select_mask(0);
        load_striped_tile(TILE_ORIGIN, TILE_ORIGIN, base);
        select_mask(flags);
        load_striped_tile(TILE_ORIGIN, TILE_ORIGIN, source);
        failures += check_striped_tile(TILE_ORIGIN, expected, "mask on CPU to VRAM transfer");

        select_mask(0);
        load_striped_tile(TILE_ORIGIN, TILE_ORIGIN, base);
        select_mask(flags);
        MoveImage(&source_rect, TILE_ORIGIN, TILE_ORIGIN);
        failures += check_striped_tile(TILE_ORIGIN, expected, "mask on VRAM to VRAM transfer");
    }
    const u16 marked[TILE_SIZE] = {PIXEL_MASK_BIT | 3, PIXEL_MASK_BIT | 6, PIXEL_MASK_BIT | 9,
                                   PIXEL_MASK_BIT | 12};
    select_mask(0);
    load_striped_tile(TILE_ORIGIN, TILE_ORIGIN, base);
    select_mask(FORCE_MASK);
    MoveImage(&self, TILE_ORIGIN, TILE_ORIGIN);
    failures += check_striped_tile(TILE_ORIGIN, marked, "mask on self-copy");

    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    select_mask(CHECK_MASK);
    MoveImage(&source_rect, TILE_ORIGIN, TILE_ORIGIN);
    failures += check_uniform_tile(TILE_ORIGIN, PIXEL_MASK_BIT | COLOR_MAX,
                                   PIXEL_MASK_BIT | COLOR_MASK, "copy sees a pending mask write");
    select_mask(0);
    return failures;
}

static int check_copy_overlap(int x, unsigned flags) {
    enum {
        COPY_BLOCK = 128,
        COPY_WIDTH = COPY_BLOCK + TILE_SIZE,
        SHIFT = 2,
        PROTECTED = 4,
        FIRST_SPILLED = COPY_BLOCK + SHIFT,
    };
    RECT region = {x, TILE_ORIGIN, COPY_WIDTH + SHIFT, 1};
    RECT source = {x, TILE_ORIGIN, COPY_WIDTH, 1};
    u16 words[COPY_WIDTH + SHIFT];
    u_long transfer[(sizeof(words) + sizeof(u_long) - 1) / sizeof(u_long)] = {0};
    for (int i = 0; i < COPY_WIDTH + SHIFT; ++i) {
        words[i] = i + 1;
    }
    words[PROTECTED] |= PIXEL_MASK_BIT;
    memcpy(transfer, words, sizeof(words));
    select_mask(0);
    LoadImage(&region, transfer);
    select_mask(flags);
    MoveImage(&source, x + SHIFT, TILE_ORIGIN);
    select_mask(0);
    sample_vram_row((x + COPY_BLOCK) % VRAM_WIDTH, TILE_ORIGIN, 0, TILE_SIZE);
    u16 sampled[TILE_PIXELS];
    read_tile(COPY_SAMPLE_X, TILE_ORIGIN, sampled);
    StoreImage(&region, transfer);
    DrawSync(0);
    memcpy(words, transfer, sizeof(words));
    for (int i = SHIFT; i < COPY_WIDTH + SHIFT; ++i) {
        unsigned color = i - 1;
        if (i == PROTECTED && (flags & CHECK_MASK)) {
            color = 5;
        } else if (i == FIRST_SPILLED || i == FIRST_SPILLED + 1) {
            color -= SHIFT;
        }
        const unsigned expected = (flags & FORCE_MASK ? PIXEL_MASK_BIT : 0) | color |
                                  (i == PROTECTED + SHIFT ? PIXEL_MASK_BIT : 0);
        if (words[i] != expected) {
            fprintf(stderr, "overlapping copy from %d at pixel %d: got %04x, expected %04x\n", x, i,
                    words[i], expected);
            return 1;
        }
        if (i >= COPY_BLOCK && i < COPY_BLOCK + TILE_SIZE && sampled[i - COPY_BLOCK] != expected) {
            fprintf(stderr, "overlapping copy sampled from %d at word %d: got %04x, expected %04x\n",
                    x, i, sampled[i - COPY_BLOCK], expected);
            return 1;
        }
    }
    return 0;
}

enum { EDGE_SIZE = 3, EDGE_WORDS = EDGE_SIZE * EDGE_SIZE, TRANSFER_PAD = 0x55aa };

static void load_edge_words(RECT *rect, const u16 words[EDGE_WORDS]) {
    u_long data[(EDGE_WORDS * sizeof(u16) + sizeof(u_long) - 1) / sizeof(u_long)] = {0};
    memcpy(data, words, EDGE_WORDS * sizeof(u16));
    LoadImage(rect, data);
}

static int check_edge_words(RECT *rect, const u16 expected[EDGE_WORDS], const char *source) {
    u16 words[EDGE_WORDS + 1];
    u_long data[(sizeof(words) + sizeof(u_long) - 1) / sizeof(u_long)] = {0};
    words[EDGE_WORDS] = TRANSFER_PAD;
    memcpy((u8 *)data + EDGE_WORDS * sizeof(u16), &words[EDGE_WORDS], sizeof(u16));
    StoreImage(rect, data);
    DrawSync(0);
    memcpy(words, data, sizeof(words));
    for (int i = 0; i < EDGE_WORDS; ++i) {
        if (words[i] != expected[i]) {
            fprintf(stderr, "%s (%d,%d) at word %d: got %04x, expected %04x\n", source, rect->x,
                    rect->y, i, words[i], expected[i]);
            return 1;
        }
    }
    if (words[EDGE_WORDS] != TRANSFER_PAD) {
        fprintf(stderr, "%s overwrote the word after an odd-sized readback\n", source);
        return 1;
    }
    return 0;
}

static int check_edge_placement(const RECT *rect, const u16 expected[EDGE_WORDS]) {
    for (int i = 0; i < EDGE_WORDS; ++i) {
        RECT pixel = {(rect->x + i % EDGE_SIZE) % VRAM_WIDTH,
                      (rect->y + i / EDGE_SIZE) % VRAM_HEIGHT, 1, 1};
        u_long data = 0;
        u16 word;
        StoreImage(&pixel, &data);
        DrawSync(0);
        memcpy(&word, &data, sizeof(word));
        if (word != expected[i]) {
            fprintf(stderr, "physical VRAM (%d,%d): got %04x, expected %04x\n", pixel.x, pixel.y,
                    word, expected[i]);
            return 1;
        }
    }
    return 0;
}

static int check_edge_sample(const RECT *edge, const u16 expected[EDGE_WORDS]) {
    for (int row = 0; row < EDGE_SIZE; ++row) {
        sample_vram_row(edge->x, (edge->y + row) % VRAM_HEIGHT, row, EDGE_SIZE);
    }
    u16 drawn[TILE_PIXELS];
    read_tile(COPY_SAMPLE_X, TILE_ORIGIN, drawn);
    for (int row = 0; row < TILE_SIZE; ++row) {
        for (int col = 0; col < TILE_SIZE; ++col) {
            const u16 word = row < EDGE_SIZE && col < EDGE_SIZE ? expected[row * EDGE_SIZE + col] : 0;
            const u16 actual = drawn[row * TILE_SIZE + col];
            if (actual != word) {
                fprintf(stderr, "wrapped copy sampled from (%d,%d) at (%d,%d): "
                                "got %04x, expected %04x\n",
                        edge->x, edge->y, col, row, actual, word);
                return 1;
            }
        }
    }
    return 0;
}

static int check_transfer_edges(int x, int y) {
    const u16 words[EDGE_WORDS] = {1, 2, PIXEL_MASK_BIT | 3, 4, 5, 6, 7, 8, 9};
    const u16 zero[EDGE_WORDS] = {0};
    RECT edge = {x, y, EDGE_SIZE, EDGE_SIZE};
    RECT source = {128, 144, EDGE_SIZE, EDGE_SIZE};
    RECT dest = {192, 160, EDGE_SIZE, EDGE_SIZE};
    RECT sampled = {COPY_SAMPLE_X, TILE_ORIGIN, TILE_SIZE, TILE_SIZE};
    select_mask(0);
    load_edge_words(&edge, words);
    int failures = check_edge_words(&edge, words, "wrapped upload and readback");
    MoveImage(&edge, dest.x, dest.y);
    failures += check_edge_words(&dest, words, "wrapped copy source");

    load_edge_words(&source, words);
    load_edge_words(&edge, zero);
    ClearImage(&sampled, 0, 0, 0);
    MoveImage(&source, edge.x, edge.y);
    failures += check_edge_sample(&edge, words);
    failures += check_edge_words(&edge, words, "wrapped copy destination");
    u16 protected[EDGE_WORDS] = {0};
    protected[EDGE_WORDS - 1] = PIXEL_MASK_BIT | 31;
    load_edge_words(&edge, protected);
    ClearImage(&sampled, 0, 0, 0);
    select_mask(FORCE_MASK | CHECK_MASK);
    MoveImage(&source, edge.x, edge.y);
    u16 masked[EDGE_WORDS];
    for (int i = 0; i < EDGE_WORDS - 1; ++i) {
        masked[i] = words[i] | PIXEL_MASK_BIT;
    }
    masked[EDGE_WORDS - 1] = protected[EDGE_WORDS - 1];
    select_mask(0);
    failures += check_edge_sample(&edge, masked);
    failures += check_edge_words(&edge, masked, "mask follows wrapped destination");
    load_edge_words(&edge, protected);
    select_mask(FORCE_MASK | CHECK_MASK);
    load_edge_words(&edge, words);
    failures += check_edge_words(&edge, masked, "mask follows wrapped upload");
    failures += check_edge_placement(&edge, masked);
    select_mask(0);
    return failures;
}

static int check_queued_texture_uploads(void) {
    enum { BAND_HEIGHT = VRAM_HEIGHT / 2, TOP_COLOR = 0x001f, BOTTOM_COLOR = 0x03e0 };
    _Alignas(u_long) static u16 transfer[VRAM_WIDTH * BAND_HEIGHT];
    RECT top = {0, 0, VRAM_WIDTH, BAND_HEIGHT};
    RECT bottom = {0, BAND_HEIGHT, VRAM_WIDTH, BAND_HEIGHT};
    RECT corner = {VRAM_WIDTH - 2, VRAM_HEIGHT - 1, EDGE_SIZE, EDGE_SIZE};
    const u16 marker[EDGE_WORDS] = {1, 2, PIXEL_MASK_BIT | 3, 4, 5, 6, 7, 8, 9};

    select_mask(0);
    for (size_t i = 0; i < sizeof(transfer) / sizeof(*transfer); ++i) {
        transfer[i] = TOP_COLOR;
    }
    LoadImage(&top, (u_long *)transfer);
    for (size_t i = 0; i < sizeof(transfer) / sizeof(*transfer); ++i) {
        transfer[i] = BOTTOM_COLOR;
    }
    LoadImage(&bottom, (u_long *)transfer);
    load_edge_words(&corner, marker);

    u16 top_pixels[TILE_PIXELS];
    u16 bottom_pixels[TILE_PIXELS];
    read_tile(TILE_ORIGIN, TILE_ORIGIN, top_pixels);
    read_tile(TILE_ORIGIN, BAND_HEIGHT + TILE_ORIGIN, bottom_pixels);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        if (top_pixels[i] != TOP_COLOR || bottom_pixels[i] != BOTTOM_COLOR) {
            fprintf(stderr, "queued uploads at word %d: top %04x, bottom %04x\n",
                    i, top_pixels[i], bottom_pixels[i]);
            return 1;
        }
    }
    return check_edge_words(&corner, marker, "wrapped upload after filling the transfer buffer");
}

static int check_textured_blend(void) {
    enum { PAGE_X = 448, PAGE_Y = 256, SUBTRACT = 2, DST_RED = 17, SRC_RED = 7 };
    const u16 texels[TILE_SIZE] = {0, SRC_RED, PIXEL_MASK_BIT | SRC_RED, PIXEL_MASK_BIT};
    const u16 expected[TILE_SIZE] = {DST_RED, SRC_RED, PIXEL_MASK_BIT | (DST_RED - SRC_RED),
                                     PIXEL_MASK_BIT | DST_RED};
    load_striped_tile(PAGE_X, PAGE_Y, texels);

    SPRT sprite = {0};
    SetSprt(&sprite);
    setXY0(&sprite, TILE_ORIGIN, TILE_ORIGIN);
    setWH(&sprite, TILE_SIZE, TILE_SIZE);
    setUV0(&sprite, 0, 0);
    setShadeTex(&sprite, 1);
    setSemiTrans(&sprite, 1);
    termPrim(&sprite);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, SUBTRACT, PAGE_X, PAGE_Y), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, DST_RED << RGB888_SHIFT, 0, 0, 0);
    DrawOTag((OT_TYPE *)&sprite);

    int failures = check_striped_tile(TILE_ORIGIN, expected, "textured subtraction");
    const u16 opaque[TILE_SIZE] = {DST_RED, SRC_RED, PIXEL_MASK_BIT | SRC_RED, PIXEL_MASK_BIT};
    setSemiTrans(&sprite, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, DST_RED << RGB888_SHIFT, 0, 0, 0);
    DrawOTag((OT_TYPE *)&sprite);
    failures += check_striped_tile(TILE_ORIGIN, opaque, "opaque black and transparent texels");
    return failures;
}

static int check_blend_channel_range(void) {
    enum {
        COLOR_COUNT = COLOR_MAX + 1,
        PIXELS = COLOR_COUNT * COLOR_COUNT,
        PAGE_X = 448,
        PAGE_Y = 256,
        SEMI = 0x8000,
        MODE_COUNT = 4
    };
    RECT source = {PAGE_X, PAGE_Y, COLOR_COUNT, COLOR_COUNT};
    RECT dest = {TILE_ORIGIN, TILE_ORIGIN, COLOR_COUNT, COLOR_COUNT};
    u16 words[PIXELS];
    u_long transfer[PIXELS * sizeof(u16) / sizeof(u_long)];
    for (int i = 0; i < PIXELS; ++i) {
        words[i] = SEMI | (i % COLOR_COUNT);
    }
    memcpy(transfer, words, sizeof(words));
    LoadImage(&source, transfer);

    SPRT sprite = {0};
    SetSprt(&sprite);
    setXY0(&sprite, dest.x, dest.y);
    setWH(&sprite, COLOR_COUNT, COLOR_COUNT);
    setUV0(&sprite, 0, 0);
    setShadeTex(&sprite, 1);
    setSemiTrans(&sprite, 1);
    termPrim(&sprite);

    for (int mode = 0; mode < MODE_COUNT; ++mode) {
        for (int i = 0; i < PIXELS; ++i) {
            words[i] = i / COLOR_COUNT;
        }
        memcpy(transfer, words, sizeof(words));
        LoadImage(&dest, transfer);
        select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, mode, PAGE_X, PAGE_Y), 0);
        DrawOTag((OT_TYPE *)&sprite);
        StoreImage(&dest, transfer);
        DrawSync(0);
        memcpy(words, transfer, sizeof(words));
        for (int i = 0; i < PIXELS; ++i) {
            const int b = i / COLOR_COUNT;
            const int f = i % COLOR_COUNT;
            const int mixed[MODE_COUNT] = {(b + f) / 2, b + f, b - f, b + f / 4};
            const int value = mixed[mode];
            const int expected = value < 0 ? 0 : value > COLOR_MAX ? COLOR_MAX : value;
            const int actual = words[i] & COLOR_MASK;
            if (actual != expected) {
                fprintf(stderr, "blend %d, B=%d F=%d: got %04x, expected %04x\n", mode, b, f,
                        actual, expected);
                return 1;
            }
        }
    }
    return 0;
}

static int check_shifted_canvas_dither(void) {
    enum { DISPLAY_X = 10, DISPLAY_Y = 9, DRAW_OFFSET_X = 1, DRAW_OFFSET_Y = 2, HEIGHT = 240 };
    DISPENV display;
    SetDefDispEnv(&display, DISPLAY_X, DISPLAY_Y, DRAW_SIZE, HEIGHT);
    PutDispEnv(&display);

    DRAWENV draw;
    SetDefDrawEnv(&draw, DISPLAY_X, DISPLAY_Y, DRAW_SIZE, HEIGHT);
    draw.ofs[0] += DRAW_OFFSET_X;
    draw.ofs[1] += DRAW_OFFSET_Y;
    PutDrawEnv(&draw);

    int window_count = 0;
    SDL_Window **windows = SDL_GetWindows(&window_count);
    SDL_Window *window = windows && window_count == 1 ? windows[0] : NULL;
    SDL_free(windows);
    if (!window) {
        fputs("Could not find the canvas test window\n", stderr);
        return 1;
    }

    const PsyzSize window_sizes[] = {{320, 240}, {640, 480}};
    int failures = 0;
    for (size_t i = 0; i < SDL_arraysize(window_sizes); ++i) {
        const PsyzSize size = window_sizes[i];
        int w, h;
        if (!SDL_SetWindowSize(window, size.w, size.h) || !SDL_SyncWindow(window) ||
            !SDL_GetWindowSize(window, &w, &h) || w != size.w || h != size.h) {
            fprintf(stderr, "Could not resize the canvas test window to %dx%d\n", size.w, size.h);
            return 1;
        }
        VSync(0);
        select_draw_mode(0, 1);
        draw_tile(TILE_ORIGIN, TILE_ORIGIN, DITHER_RED, DITHER_GREEN, DITHER_BLUE, 0);
        failures += check_dither_pixels(TILE_ORIGIN + DISPLAY_X + DRAW_OFFSET_X,
                                        TILE_ORIGIN + DISPLAY_Y + DRAW_OFFSET_Y, DITHER_RED,
                                        DITHER_GREEN, DITHER_BLUE, 1);
    }
    return failures;
}

static int check_scaled_canvas_blend(void) {
    enum { DISPLAY_HEIGHT = 240, CANVAS_WIDTH = 480, CANVAS_HEIGHT = 272, SCALE = 2 };
    DISPENV display;
    SetDefDispEnv(&display, 0, 0, DRAW_SIZE, DISPLAY_HEIGHT);
    PutDispEnv(&display);
    if (Psyz_VideoSetResolution((PsyzSize){CANVAS_WIDTH, CANVAS_HEIGHT}) != 0 ||
        Psyz_VideoSetInternalResolution(SCALE) != 0 || Psyz_VideoGetInternalResolution() != SCALE) {
        fputs("Could not configure the 2x native canvas\n", stderr);
        return 1;
    }
    int failures = check_blend_precision() + check_textured_blend() + check_primitive_masks() +
                   check_masked_transfers() + check_sloped_and_shaded_lines() +
                   check_transfer_edges(VRAM_WIDTH - 2, VRAM_HEIGHT - 1);
    failures += check_dither(TILE_ORIGIN, TILE_ORIGIN, 0);
    failures += check_dither(TILE_ORIGIN + 1, TILE_ORIGIN + 2, 1);
    failures += check_shifted_canvas_dither();
    return failures;
}

static int check_clear_draw_order(void) {
    enum {
        FILL_WIDTH = 16,
        AFTER_X = TILE_ORIGIN + TILE_SIZE,
        OUTSIDE_X = TILE_ORIGIN + FILL_WIDTH
    };
    RECT fill = {TILE_ORIGIN, TILE_ORIGIN, FILL_WIDTH, TILE_SIZE};
    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    draw_tile(OUTSIDE_X, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    ClearImage(&fill, 0, RGB888_MAX, 0);
    draw_tile(AFTER_X, TILE_ORIGIN, 0, 0, RGB888_MAX, 0);

    int failures = check_texture(TILE_ORIGIN, rgb555(0, COLOR_MAX, 0), "clear after polygon");
    failures += check_texture(AFTER_X, rgb555(0, 0, COLOR_MAX), "polygon after clear");
    failures += check_texture(OUTSIDE_X, COLOR_MAX, "polygon outside clear");
    return failures;
}

static int check_mesh_upload_wrap(void) {
    enum { ROWS = 18, COLUMNS = DRAW_SIZE / TILE_SIZE, CLEAR_Y = DRAW_SIZE - TILE_SIZE };
    select_draw_mode(0, 0);
    for (int row = 0; row < ROWS; ++row) {
        const int y = TILE_ORIGIN + row * TILE_SIZE;
        const unsigned red = row < ROWS / 2 ? RGB888_MAX : 0;
        const unsigned blue = RGB888_MAX - red;
        for (int col = 0; col < COLUMNS; ++col) {
            draw_tile(col * TILE_SIZE, y, red, 0, blue, 0);
        }
        /* A clear flushes the mesh while keeping previous uploads in flight. */
        RECT fill = {row * TILE_SIZE, CLEAR_Y, TILE_SIZE, TILE_SIZE};
        ClearImage(&fill, 0, RGB888_MAX, 0);
    }

    u16 first[TILE_PIXELS], last[TILE_PIXELS], clear[TILE_PIXELS];
    read_tile(0, TILE_ORIGIN, first);
    read_tile(DRAW_SIZE - TILE_SIZE, TILE_ORIGIN + (ROWS - 1) * TILE_SIZE, last);
    read_tile((ROWS - 1) * TILE_SIZE, CLEAR_Y, clear);
    if (first[0] != rgb555(COLOR_MAX, 0, 0) || last[0] != rgb555(0, 0, COLOR_MAX) ||
        clear[0] != rgb555(0, COLOR_MAX, 0)) {
        fprintf(stderr, "mesh buffer wrap: got %04x, %04x, %04x\n", first[0], last[0], clear[0]);
        return 1;
    }
    return 0;
}

static int check_copy_visibility(void) {
    enum { COPY_X = 64, COPY_Y = 256, SAMPLE_X = TILE_ORIGIN + TILE_SIZE };
    RECT source = {TILE_ORIGIN, TILE_ORIGIN, TILE_SIZE, TILE_SIZE};
    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, COLOR_MAX << RGB888_SHIFT, 0, 0, 0);
    MoveImage(&source, COPY_X, COPY_Y);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, COPY_X, COPY_Y), 0);
    sample_texture(SAMPLE_X, 0, 0, 0);
    return check_texture(SAMPLE_X, rgb555(COLOR_MAX, 0, 0), "same-frame copy");
}

static int check_alternating_canvas_reads(void) {
    enum { DISPLAY_HEIGHT = 240, SECOND_Y = 256, FIRST_SAMPLE_X = 80 };
    DISPENV display;
    DRAWENV draw;
    if (Psyz_VideoSetResolution((PsyzSize){DRAW_SIZE, DISPLAY_HEIGHT}) != 0 ||
        Psyz_VideoSetInternalResolution(1) != 0) {
        fputs("Could not configure two framebuffers\n", stderr);
        return 1;
    }
    SetDefDispEnv(&display, 0, 0, DRAW_SIZE, DISPLAY_HEIGHT);
    PutDispEnv(&display);
    SetDefDispEnv(&display, 0, SECOND_Y, DRAW_SIZE, DISPLAY_HEIGHT);
    PutDispEnv(&display);

    SetDefDrawEnv(&draw, 0, 0, DRAW_SIZE, DISPLAY_HEIGHT);
    PutDrawEnv(&draw);
    select_mask(FORCE_MASK);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, RGB888_MAX, 0, 0, 0);
    select_mask(0);
    SetDefDrawEnv(&draw, 0, SECOND_Y, DRAW_SIZE, DISPLAY_HEIGHT);
    PutDrawEnv(&draw);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, RGB888_MAX, 0, 0);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, 0, 0), 0);
    sample_texture(FIRST_SAMPLE_X, 0, TILE_ORIGIN, TILE_ORIGIN);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, 0, SECOND_Y), 0);
    sample_texture(FIRST_SAMPLE_X + TILE_SIZE, 0, TILE_ORIGIN, TILE_ORIGIN);

    u16 first[TILE_PIXELS], second[TILE_PIXELS];
    read_tile(FIRST_SAMPLE_X, SECOND_Y + TILE_ORIGIN, first);
    read_tile(FIRST_SAMPLE_X + TILE_SIZE, SECOND_Y + TILE_ORIGIN, second);
    if (first[0] != (PIXEL_MASK_BIT | rgb555(COLOR_MAX, 0, 0)) ||
        second[0] != rgb555(0, COLOR_MAX, 0)) {
        fprintf(stderr, "alternating canvas reads produced %04x, %04x\n", first[0], second[0]);
        return 1;
    }
    return 0;
}

static int check_clut_visibility(void) {
    enum {
        TEXTURE_X = 128,
        TEXTURE_Y = 256,
        COPY_X = 64,
        CLUT_X = 512,
        CLUT_COLORS = 16,
        CLUT_INDEX = 1,
        INDEXED_TEXELS = 0x1111,
        UPDATED_X = TILE_ORIGIN + TILE_SIZE,
        FIRST_COPY_X = UPDATED_X + TILE_SIZE,
        SECOND_COPY_X = FIRST_COPY_X + TILE_SIZE,
    };
    RECT texture = {TEXTURE_X, TEXTURE_Y, 1, TILE_SIZE};
    RECT clut = {CLUT_X, TEXTURE_Y, CLUT_COLORS, 1};
    RECT rendered_tile = {UPDATED_X, TILE_ORIGIN, TILE_SIZE, TILE_SIZE};
    const u16 indices[TILE_SIZE] = {INDEXED_TEXELS, INDEXED_TEXELS, INDEXED_TEXELS, INDEXED_TEXELS};
    const u16 updated_colors[] = {PIXEL_MASK_BIT | rgb555(0, COLOR_MAX, 0),
                                  rgb555(0, 0, COLOR_MAX)};
    const int indexed_page = getTPage(INDEXED_TEXTURE, 0, TEXTURE_X, TEXTURE_Y);
    const int copy_page = getTPage(DIRECT_COLOR_TEXTURE, 0, COPY_X, TEXTURE_Y);
    const int palette_id = getClut(CLUT_X, TEXTURE_Y);
    u_long texture_data[TILE_SIZE * sizeof(u16) / sizeof(u_long)];
    u16 palette[CLUT_COLORS] = {[CLUT_INDEX] = COLOR_MAX};
    u_long palette_data[CLUT_COLORS * sizeof(u16) / sizeof(u_long)];
    memcpy(texture_data, indices, sizeof(indices));
    memcpy(palette_data, palette, sizeof(palette));
    select_mask(0);
    LoadImage(&texture, texture_data);
    LoadImage(&clut, palette_data);
    select_draw_mode(indexed_page, 0);
    sample_texture(TILE_ORIGIN, palette_id, 0, 0);

    /* Reuse both VRAM regions to detect a stale palette or a stale copied tile. */
    for (unsigned i = 0; i < sizeof(updated_colors) / sizeof(updated_colors[0]); ++i) {
        DR_LOAD upload = {0};
        palette[CLUT_INDEX] = updated_colors[i];
        SetDrawLoad(&upload, &clut);
        memcpy(upload.p, palette, sizeof(palette));
        termPrim(&upload);
        DrawOTag((OT_TYPE *)&upload);
        select_draw_mode(indexed_page, 0);
        sample_texture(UPDATED_X, palette_id, 0, 0);
        MoveImage(&rendered_tile, COPY_X, TEXTURE_Y);
        select_draw_mode(copy_page, 0);
        sample_texture(FIRST_COPY_X + i * TILE_SIZE, 0, 0, 0);
    }
    const unsigned word_mask = COLOR_MASK | PIXEL_MASK_BIT;
    int failures = check_uniform_tile(TILE_ORIGIN, COLOR_MAX, word_mask, "original CLUT");
    failures += check_uniform_tile(UPDATED_X, updated_colors[1], word_mask, "updated CLUT");
    failures += check_uniform_tile(FIRST_COPY_X, updated_colors[0], word_mask, "first CLUT copy");
    failures += check_uniform_tile(SECOND_COPY_X, updated_colors[1], word_mask, "second CLUT copy");
    return failures;
}

static void load_word_block(int x, int y, u16 word) {
    enum { BLOCK_PIXELS = WORD_BLOCK_SIZE * WORD_BLOCK_SIZE };
    RECT block = {x, y, WORD_BLOCK_SIZE, WORD_BLOCK_SIZE};
    const u16 pixels[BLOCK_PIXELS] = {word, word, word, word};
    u_long transfer[BLOCK_PIXELS * sizeof(u16) / sizeof(u_long)];
    memcpy(transfer, pixels, sizeof(pixels));
    LoadImage(&block, transfer);
}

static void set_test_projection(void) {
    enum { GTE_ONE = 4096, SCREEN_DISTANCE = 256 };
    MATRIX identity = {.m = {{GTE_ONE, 0, 0}, {0, GTE_ONE, 0}, {0, 0, GTE_ONE}}};
    InitGeom();
    SetRotMatrix(&identity);
    SetTransMatrix(&identity);
    SetGeomOffset(TILE_ORIGIN, TILE_ORIGIN);
    SetGeomScreen(SCREEN_DISTANCE);
}

static void copy_test_model_packet(const OT_TYPE *packet, u_long *words, unsigned count) {
    const u8 *payload = (const u8 *)(packet + 1);
    for (unsigned i = 0; i < count; ++i) {
        u32 word;
        memcpy(&word, payload + i * sizeof(word), sizeof(word));
        words[i] = word;
    }
    vanillabtn_queue_projection(packet, words, count);
}

static int check_clipped_model(void) {
    enum { FLAT_WORDS = 4, TEXTURED_WORDS = 7, CORNER_COUNT = 3 };
    enum {
        TEX_X = 64, TEX_Y = 256, TEXELS = 8, FAR_V = 7, INSIDE_X = 42, INSIDE_Y = 58,
        EXPECTED_V = 4, PACKET_SPACE = 256, COLOR_NEUTRAL = 0x00808080,
    };
    set_test_projection();
    select_mask(0);
    select_draw_mode(0, 0);
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, DRAW_SIZE, DRAW_SIZE);
    ClearImage(&draw.clip, 0, 0, 0);
    RECT texture = {TEX_X, TEX_Y, 1, TEXELS};
    u16 colors[TEXELS];
    for (unsigned i = 0; i < TEXELS; ++i) {
        colors[i] = (u16)rgb555(i + 1, 0, 0);
    }
    u_long transfer[TEXELS * sizeof(u16) / sizeof(u_long)];
    memcpy(transfer, colors, sizeof(colors));
    LoadImage(&texture, transfer);
    const u32 page = GetTPage(DIRECT_COLOR_TEXTURE, 0, TEX_X, TEX_Y);
    const u32 source[] = {
        0x25010000, 0, page << 16 | FAR_V << 8, FAR_V << 8, COLOR_NEUTRAL, 0x00010000, 2,
    };
    SVECTOR vertices[] = {{0, -8, 64, 0}, {45, 34, 240, 0}, {-15, 34, 240, 0}};
    POLY_F3 neighbor = {0};
    SetPolyF3(&neighbor);
    Psyz_GteLdv3(&vertices[1], &vertices[2], &vertices[1]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F3(&neighbor);
    vanillabtn_tag_projected_model((OT_TYPE *)&neighbor);
    u_long normal[FLAT_WORDS];
    copy_test_model_packet((OT_TYPE *)&neighbor, normal, FLAT_WORDS);

    Psyz_GteLdv3(&vertices[0], &vertices[1], &vertices[2]);
    Psyz_GteRtpt();
    _Alignas(OT_TYPE) u8 packets[PACKET_SPACE];
    OT_TYPE slot;
    ClearOTagR(&slot, 1);
    if (!vanillabtn_clip_model_tmd(vertices, SDL_arraysize(vertices), (const u8 *)source, &draw,
                                  &slot, packets, sizeof(packets))) {
        fputs("near-plane clipping dropped a visible textured triangle\n", stderr);
        return 1;
    }
    bool shared[2] = {false};
    for (const OT_TYPE *packet = nextPrim(&slot);;) {
        u_long words[TEXTURED_WORDS];
        copy_test_model_packet(packet, words, TEXTURED_WORDS);
        for (unsigned i = 0; i < CORNER_COUNT; ++i) {
            const u_long corner = words[1 + 2 * i];
            shared[0] |= corner == normal[1];
            shared[1] |= corner == normal[2];
        }
        if (isendprim(packet)) {
            break;
        }
        packet = nextPrim(packet);
    }
    if (!shared[0] || !shared[1]) {
        fputs("near-plane clipping moved the edge shared with the unclipped mesh\n", stderr);
        return 1;
    }
    DrawOTag(&slot);

    u16 sample[TILE_PIXELS], outside[TILE_PIXELS];
    read_tile(INSIDE_X, INSIDE_Y, sample);
    read_tile(INSIDE_X, TILE_ORIGIN, outside);
    if (sample[0] != colors[EXPECTED_V] || outside[0] != 0) {
        fprintf(stderr, "clipped model: got %04x, %04x; expected %04x, 0000\n",
                sample[0], outside[0], colors[EXPECTED_V]);
        return 1;
    }
    return 0;
}

static int check_saturated_model_clip(void) {
    enum { DEPTH = 256, OFFSCREEN = 1200, PACKET_SPACE = 256, FLAT_RED = 0x000000ff };
    const u32 source[] = {0x21010000, FLAT_RED, 0x00010000, 2};
    SVECTOR vertices[] = {{0, 0, DEPTH, 0}, {OFFSCREEN, 0, DEPTH, 0}, {0, OFFSCREEN, DEPTH, 0}};
    set_test_projection();
    select_draw_mode(0, 0);
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, DRAW_SIZE, DRAW_SIZE);
    ClearImage(&draw.clip, 0, 0, 0);
    Psyz_GteLdv3(&vertices[0], &vertices[1], &vertices[2]);
    Psyz_GteRtpt();
    _Alignas(OT_TYPE) u8 packets[PACKET_SPACE];
    OT_TYPE slot;
    ClearOTagR(&slot, 1);
    if (!vanillabtn_model_needs_clipping(Psyz_GteReadflg()) ||
        !vanillabtn_clip_model_tmd(vertices, SDL_arraysize(vertices), (const u8 *)source, &draw,
                                  &slot, packets, sizeof(packets))) {
        fputs("screen-edge clipping dropped a saturated model triangle\n", stderr);
        return 1;
    }
    DrawOTag(&slot);

    u16 inside[TILE_PIXELS], outside[TILE_PIXELS];
    read_tile(DRAW_SIZE - TILE_SIZE, DRAW_SIZE - TILE_SIZE, inside);
    read_tile(0, 0, outside);
    if (inside[0] != rgb555(COLOR_MAX, 0, 0) || outside[0] != 0) {
        fprintf(stderr, "screen-edge clipping produced %04x, %04x\n", inside[0], outside[0]);
        return 1;
    }
    return 0;
}

static int check_oversized_projected_model(void) {
    enum { DEPTH = 256, SAMPLE_X = DRAW_SIZE / 2, SAMPLE_Y = DRAW_SIZE / 2 };
    SVECTOR vertices[] = {{-40, -300, DEPTH, 0}, {224, -300, DEPTH, 0}, {96, 356, DEPTH, 0}};
    set_test_projection();
    select_draw_mode(0, 0);
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, DRAW_SIZE, DRAW_SIZE);
    ClearImage(&draw.clip, 0, 0, 0);

    POLY_F3 triangle = {0};
    SetPolyF3(&triangle);
    setRGB0(&triangle, 0, 0, RGB888_MAX);
    termPrim(&triangle);
    Psyz_GteLdv3(&vertices[0], &vertices[1], &vertices[2]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F3(&triangle);
    if (vanillabtn_model_needs_clipping(Psyz_GteReadflg())) {
        fputs("oversized model fixture should fit the GTE coordinate range\n", stderr);
        return 1;
    }
    DrawOTag((OT_TYPE *)&triangle);
    u16 pixels[TILE_PIXELS];
    read_tile(SAMPLE_X, SAMPLE_Y, pixels);
    if (pixels[0] != 0) {
        fputs("untagged oversized triangle should obey PS1 GPU limits\n", stderr);
        return 1;
    }

    vanillabtn_tag_projected_model((OT_TYPE *)&triangle);
    DrawOTag((OT_TYPE *)&triangle);
    read_tile(SAMPLE_X, SAMPLE_Y, pixels);
    if (pixels[0] != rgb555(0, 0, COLOR_MAX)) {
        fputs("oversized projected model lost its visible pixels\n", stderr);
        return 1;
    }
    return 0;
}

static int check_gte_near_plane(void) {
    enum {
        DIV_OVERFLOW = 1u << 17,
        DEPTH_SATURATION = 1u << 18,
        XY_SATURATION = (1u << 14) | (1u << 13),
        IR3_SATURATION = 1u << 22,
        IR0_SATURATION = 1u << 12,
        RED_SATURATION = 1u << 21,
        CUE_BITS = 12,
        CUE_ONE = 1 << CUE_BITS,
        DQA = 27,
        DQB = 28,
        IR0 = 8,
        RGBC = 6,
        RGB2 = 22,
    };
    const unsigned error_flag = 1u << 31;
    // Recorded with a synthetic PS-X EXE in Beetle PSX software mode.
    const struct {
        SVECTOR vertex;
        int camera_z;
        unsigned flag, xy, z, cue, color, color_flag;
        int winding;
    } cases[] = {
        {{-8, -8, -1, 0},
         0,
         error_flag | DIV_OVERFLOW | DEPTH_SATURATION,
         0x00100010,
         0,
         1023,
         0x349134ff,
         RED_SATURATION,
         432},
        {{-8, -8, 0, 0},
         0,
         error_flag | DIV_OVERFLOW,
         0x00100010,
         0,
         1023,
         0x349134ff,
         RED_SATURATION,
         432},
        {{-8, -8, 128, 0},
         0,
         error_flag | DIV_OVERFLOW,
         0x00100010,
         128,
         1023,
         0x349134ff,
         RED_SATURATION,
         432},
        {{-8, -8, 129, 0}, 0, 0, 0x00100010, 129, 1016, 0x349134ff, RED_SATURATION, 432},
        {{-8, -8, 256, 0}, 0, 0, 0x00180018, 256, 512, 0x34893aff, RED_SATURATION, 240},
        {{1200, -1200, 256, 0},
         0,
         error_flag | XY_SATURATION,
         0xfc0003ff,
         256,
         512,
         0x34893aff,
         RED_SATURATION,
         828},
        {{-8, -8, 256, 0},
         65536,
         error_flag | IR3_SATURATION | DEPTH_SATURATION,
         0x001f001f,
         65535,
         2,
         0x34803fe0,
         0,
         1},
    };
    SVECTOR corner_b = {16, -8, 512, 0}, corner_c = {-8, 16, 512, 0};
    set_test_projection();
    Psyz_GteCtrlWrite(DQA, 32);
    Psyz_GteCtrlWrite(DQB, 0);
    SetFarColor(512, 16, 200);

    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        MATRIX view = {.t = {0, 0, cases[i].camera_z}};
        SetTransMatrix(&view);
        SVECTOR vertex = cases[i].vertex;
        Psyz_GteLdv3(&vertex, &corner_b, &corner_c);
        Psyz_GteRtpt();
        const unsigned flag = Psyz_GteReadflg();
        unsigned xy, z, depths[3];
        Psyz_GteStsxy0(&xy);
        Psyz_GteStsz3c(depths);
        Psyz_GteNclip();
        int winding;
        Psyz_GteStopz(&winding);
        if (flag != cases[i].flag || xy != cases[i].xy || depths[0] != cases[i].z ||
            winding != cases[i].winding) {
            fprintf(stderr, "GTE RTPT case %u: flags=%08x XY=%08x Z=%u winding=%d\n", i, flag, xy,
                    depths[0], winding);
            return 1;
        }

        Psyz_GteLdv0(&vertex);
        Psyz_GteRtps();
        const unsigned single_flag = Psyz_GteReadflg();
        const unsigned cue = Psyz_GteDataRead(IR0);
        Psyz_GteStsxy(&xy);
        Psyz_GteStsz(&z);
        Psyz_GteDataWrite(RGBC, 0x348040e0);
        Psyz_GteDpcs();
        const unsigned color = Psyz_GteDataRead(RGB2);
        const unsigned color_flag = Psyz_GteReadflg();
        if (single_flag != cases[i].flag || xy != cases[i].xy || z != cases[i].z ||
            cue != cases[i].cue || color != cases[i].color || color_flag != cases[i].color_flag) {
            fprintf(stderr,
                    "GTE RTPS/DPCS case %u: flags=%08x XY=%08x Z=%u IR0=%u RGB=%08x flags=%08x\n",
                    i, single_flag, xy, z, cue, color, color_flag);
            return 1;
        }
    }

    MATRIX identity_translation = {0};
    SetTransMatrix(&identity_translation);
    Psyz_GteCtrlWrite(DQA, 0);
    SVECTOR vertex = {-8, -8, 256, 0};
    const unsigned substeps[] = {1, CUE_ONE - 1, CUE_ONE};
    for (unsigned i = 0; i < sizeof(substeps) / sizeof(substeps[0]); ++i) {
        Psyz_GteCtrlWrite(DQB, (CUE_ONE << CUE_BITS) + substeps[i]);
        Psyz_GteLdv0(&vertex);
        Psyz_GteRtps();
        const unsigned flag = Psyz_GteReadflg();
        const unsigned expected = substeps[i] == CUE_ONE ? IR0_SATURATION : 0;
        if (flag != expected || Psyz_GteDataRead(IR0) != CUE_ONE) {
            fprintf(stderr, "GTE depth cue at +%u/4096: flags=%08x, expected %08x\n", substeps[i],
                    flag, expected);
            return 1;
        }
    }
    return 0;
}

static void copy_test_triangle(POLY_F3 *triangle, u_long words[4]) {
    copy_test_model_packet((const OT_TYPE *)triangle, words, 4);
}

static int check_subpixel_model_winding(void) {
    enum { DEPTH = 1024 };
    SVECTOR origin = {0, 0, DEPTH, 0}, right = {3, 0, DEPTH, 0}, bottom = {0, 4, DEPTH, 0};
    set_test_projection();
    Psyz_GteLdv3(&origin, &right, &bottom);
    Psyz_GteRtpt();
    Psyz_GteNclip();
    int winding;
    Psyz_GteStopz(&winding);
    if (winding != 0 || !vanillabtn_model_is_front_facing(winding)) {
        fputs("Subpixel model winding lost a front-facing triangle\n", stderr);
        return 1;
    }

    Psyz_GteLdv3(&origin, &bottom, &right);
    Psyz_GteRtpt();
    Psyz_GteNclip();
    Psyz_GteStopz(&winding);
    if (winding != 0 || vanillabtn_model_is_front_facing(winding)) {
        fputs("Subpixel model winding accepted a back-facing triangle\n", stderr);
        return 1;
    }
    return 0;
}

static int check_projection_transport(void) {
    enum { NEAR_Z = 1024, FAR_Z = NEAR_Z * 2, CLOSE_Z = 64, WORD_BITS = 32 };
    SVECTOR points[] = {
        {3, 0, NEAR_Z, 0}, {3, 0, FAR_Z, 0}, {3, 16, NEAR_Z, 0}, {-1, 16, NEAR_Z, 0}};
    POLY_F3 first = {0}, second = {0};
    SetPolyF3(&first);
    SetPolyF3(&second);
    set_test_projection();
    Psyz_GteLdv3(&points[0], &points[1], &points[2]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F3(&first);
    vanillabtn_tag_projected_model((OT_TYPE *)&first);

    Psyz_GteLdv3(&points[2], &points[0], &points[3]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F3(&second);
    vanillabtn_tag_projected_model((OT_TYPE *)&second);

    u_long a[4], b[4];
    copy_test_triangle(&first, a);
    copy_test_triangle(&second, b);
    const u32 near_projection = (NEAR_Z << PROJECTION_DEPTH_SHIFT) | 192;
    const u32 far_projection = (FAR_Z << PROJECTION_DEPTH_SHIFT) | 96;
    if ((u32)a[1] != (u32)a[2] || a[1] >> WORD_BITS != near_projection ||
        a[2] >> WORD_BITS != far_projection || a[1] != b[2] || a[3] != b[1] ||
        b[3] >> WORD_BITS != near_projection || second.x2 != TILE_ORIGIN - 1) {
        fputs("Model packet projection lost a vertex, fraction, or depth\n", stderr);
        return 1;
    }

    SetPolyF3(&first);
    copy_test_triangle(&first, a);
    if ((a[1] | a[2] | a[3]) >> WORD_BITS) {
        fputs("An untagged packet reused previous projection data\n", stderr);
        return 1;
    }

    points[0].vz = CLOSE_Z;
    Psyz_GteLdv3(&points[0], &points[1], &points[2]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F3(&first);
    vanillabtn_tag_projected_model((OT_TYPE *)&first);
    copy_test_triangle(&first, a);
    if ((a[1] | a[2] | a[3]) >> WORD_BITS) {
        fputs("A projection with GTE divide overflow should use original coordinates\n", stderr);
        return 1;
    }
    return 0;
}

static int check_subpixel_model_draw(void) {
    enum { DEPTH = 1024, RIGHT = 19, BOTTOM = 16, PAGE_X = 448, PAGE_Y = 256 };
    SVECTOR points[] = {
        {3, 0, DEPTH, 0}, {RIGHT, 0, DEPTH, 0}, {3, BOTTOM, DEPTH, 0}, {RIGHT, BOTTOM, DEPTH, 0}};
    union {
        POLY_F4 quad;
        SPRT sprite;
    } packet = {0};
    SetPolyF4(&packet.quad);
    setRGB0(&packet.quad, RGB888_MAX, 0, 0);
    set_test_projection();
    Psyz_GteLdv3(&points[0], &points[1], &points[2]);
    Psyz_GteRtpt();
    Psyz_GteStsxy3F4(&packet.quad);
    Psyz_GteLdv0(&points[3]);
    Psyz_GteRtps();
    u32 last_xy;
    Psyz_GteStsxy(&last_xy);
    packet.quad.x3 = (s16)last_xy;
    packet.quad.y3 = (s16)(last_xy >> 16);
    vanillabtn_tag_projected_model((OT_TYPE *)&packet.quad);
    termPrim(&packet.quad);

    const unsigned green = COLOR_MAX << 5;
    for (int y = 0; y < TILE_SIZE; y += WORD_BLOCK_SIZE) {
        for (int x = 0; x < TILE_SIZE; x += WORD_BLOCK_SIZE) {
            load_word_block(PAGE_X + x, PAGE_Y + y, green);
        }
    }
    const int o = TILE_ORIGIN;
    const int sprite_x = o + TILE_SIZE * 2;
    RECT region = {o, o, TILE_SIZE * 3, TILE_SIZE};
    ClearImage(&region, 0, 0, 0);
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, PAGE_X, PAGE_Y), 0);
    DrawOTag((OT_TYPE *)&packet.quad);

    SetSprt(&packet.sprite);
    setShadeTex(&packet.sprite, 1);
    setXY0(&packet.sprite, sprite_x, o);
    setUV0(&packet.sprite, 0, 0);
    setWH(&packet.sprite, TILE_SIZE, TILE_SIZE);
    termPrim(&packet.sprite);
    DrawOTag((OT_TYPE *)&packet.sprite);

    u16 pixels[TILE_PIXELS];
    read_tile(o, o, pixels);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        const u16 expected = i % TILE_SIZE ? COLOR_MAX : 0;
        if (pixels[i] != expected) {
            fprintf(stderr, "subpixel model pixel %d: got %04x, expected %04x\n", i, pixels[i],
                    expected);
            return 1;
        }
    }
    int failures = check_texture(sprite_x, green, "sprite reusing the queued model packet");
    RECT sprite = {sprite_x, o, TILE_SIZE, TILE_SIZE};
    ClearImage(&sprite, 0, 0, 0);
    DrawOTag((OT_TYPE *)&packet.sprite);
    failures += check_texture(sprite_x, green, "sprite reusing the model vertex buffer");
    return failures;
}

static int check_integer_quad_seams(void) {
    enum {
        ADDITIVE_PAGE = 1 << 5,
        RED = 8,
        GREEN = 3,
        NEAR_HEIGHT = TILE_SIZE * 2,
        JOINT_HEIGHT = TILE_SIZE,
        FAR_HEIGHT = TILE_SIZE / 2,
        FAR_X = TILE_ORIGIN + TILE_SIZE + 1,
    };
    /* Integer PS1 coordinates produce the same coverage on every row in Beetle PSX. */
    static const unsigned coverage[] = {0x1f, 0x0f, 0x07};
    const u16 background = rgb555(0, GREEN, 0);
    for (int additive = 0; additive <= 1; ++additive) {
        const u16 drawn = rgb555(RED, additive ? GREEN : 0, 0);
        for (int pan = 0; pan < (int)(sizeof(coverage) / sizeof(coverage[0])); ++pan) {
            const int x = TILE_ORIGIN + pan;
            const int y = TILE_ORIGIN;
            const int joint = TILE_ORIGIN + TILE_SIZE + pan / 2;
            POLY_F4 quads[2] = {0};
            for (int i = 0; i < 2; ++i) {
                SetPolyF4(&quads[i]);
                setRGB0(&quads[i], RED << RGB888_SHIFT, 0, 0);
                setSemiTrans(&quads[i], additive);
                termPrim(&quads[i]);
            }
            setXY4(&quads[0], x, y, joint, y, x, y + NEAR_HEIGHT, joint, y + JOINT_HEIGHT);
            setXY4(&quads[1], joint, y, FAR_X, y, joint, y + JOINT_HEIGHT, FAR_X, y + FAR_HEIGHT);
            catPrim(&quads[0], &quads[1]);
            RECT dest = {x, y, 2 * TILE_SIZE, TILE_SIZE};
            ClearImage(&dest, 0, GREEN << RGB888_SHIFT, 0);
            select_draw_mode(ADDITIVE_PAGE, 0);
            DrawOTag((OT_TYPE *)quads);

            for (int tile = 0; tile < dest.w; tile += TILE_SIZE) {
                u16 pixels[TILE_PIXELS];
                read_tile(x + tile, y, pixels);
                for (int i = 0; i < TILE_PIXELS; ++i) {
                    const int column = tile + i % TILE_SIZE;
                    const u16 expected = (coverage[pan] & (1u << column)) ? drawn : background;
                    if (pixels[i] != expected) {
                        fprintf(stderr, "integer quad seam pan=%d additive=%d at (%d,%d): "
                                        "got %04x, expected %04x\n",
                                pan, additive, column, i / TILE_SIZE, pixels[i], expected);
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
}

static int check_perspective_model_uv(void) {
    enum {
        PAGE_X = 448,
        PAGE_Y = 256,
        INDEXED_PAGE_X = 512,
        CLUT_X = 704,
        ADDITIVE = 1,
        NEAR_Z = 1024,
        FAR_Z = NEAR_Z * 2,
        TEX_W = 16,
        TEX_H = 8,
        NEAR_UNITS_PER_PIXEL = 4,
        QUADS = 2,
        ATLAS_W = QUADS * TEX_W,
        READ_WIDTH = QUADS * TILE_SIZE,
        READ_PIXELS = READ_WIDTH * TILE_SIZE,
        CAMERA_POSITIONS = 3,
    };
    u16 texels[TEXTURE_PAGE_SIZE] = {0};
    for (int y = 0; y < TEX_H; ++y) {
        for (int x = 0; x < ATLAS_W; ++x) {
            texels[y * ATLAS_W + x] =
                PIXEL_MASK_BIT | rgb555(1 + x % TEX_W, y + 1, ((x ^ y) & 1) * COLOR_MAX);
        }
    }
    u_long upload[TEXTURE_PAGE_SIZE * sizeof(u16) / sizeof(u_long)];
    memcpy(upload, texels, sizeof(texels));
    RECT texture = {PAGE_X, PAGE_Y, ATLAS_W, TEX_H};
    LoadImage(&texture, upload);
    RECT clut = {CLUT_X, PAGE_Y, TEXTURE_PAGE_SIZE, 1};
    LoadImage(&clut, upload);

    enum { INDEX_BITS = 8, INDICES_PER_WORD = 2 };
    u16 indices[ATLAS_W * TEX_H / INDICES_PER_WORD];
    for (int i = 0; i < ATLAS_W * TEX_H; i += INDICES_PER_WORD) {
        indices[i / INDICES_PER_WORD] = i | ((i + 1) << INDEX_BITS);
    }
    memcpy(upload, indices, sizeof(indices));
    RECT indexed = {INDEXED_PAGE_X, PAGE_Y, ATLAS_W / INDICES_PER_WORD, TEX_H};
    LoadImage(&indexed, upload);

    enum { RIGHT = TILE_SIZE * NEAR_UNITS_PER_PIXEL * 2, BOTTOM = TEX_H * NEAR_UNITS_PER_PIXEL };
    SVECTOR columns[][2] = {
        {{0, 0, NEAR_Z, 0}, {0, BOTTOM, NEAR_Z, 0}},
        {{RIGHT, 0, FAR_Z, 0}, {RIGHT, BOTTOM, FAR_Z, 0}},
        {{RIGHT * 2, 0, FAR_Z + NEAR_Z, 0}, {RIGHT * 2, BOTTOM, FAR_Z + NEAR_Z, 0}},
    };
    for (int sample = 0; sample < 2 * CAMERA_POSITIONS; ++sample) {
        const int pan = sample % CAMERA_POSITIONS;
        const bool blend_indexed = sample >= CAMERA_POSITIONS;
        set_test_projection();
        MATRIX view = {.t = {pan * NEAR_UNITS_PER_PIXEL, 0, 0}};
        SetTransMatrix(&view);
        POLY_FT4 quads[QUADS] = {0};
        for (int i = 0; i < QUADS; ++i) {
            POLY_FT4 *quad = &quads[i];
            SetPolyFT4(quad);
            setShadeTex(quad, 1);
            setSemiTrans(quad, blend_indexed);
            if (blend_indexed) {
                setTPage(quad, INDEXED_8_BIT_TEXTURE, ADDITIVE, INDEXED_PAGE_X, PAGE_Y);
                setClut(quad, CLUT_X, PAGE_Y);
            } else {
                setTPage(quad, DIRECT_COLOR_TEXTURE, 0, PAGE_X, PAGE_Y);
            }
            const int u0 = i * TEX_W;
            const int u1 = u0 + TEX_W;
            setUV4(quad, u0, 0, u1, 0, u0, TEX_H, u1, TEX_H);
            termPrim(quad);
            Psyz_GteLdv3(&columns[i][0], &columns[i + 1][0], &columns[i][1]);
            Psyz_GteRtpt();
            Psyz_GteStsxy3Ft4(quad);
            Psyz_GteLdv0(&columns[i + 1][1]);
            Psyz_GteRtps();
            u32 last_xy;
            Psyz_GteStsxy(&last_xy);
            quad->x3 = (s16)last_xy;
            quad->y3 = (s16)(last_xy >> 16);
            vanillabtn_tag_projected_model((OT_TYPE *)quad);
        }
        catPrim(&quads[0], &quads[1]);
        RECT dest = {TILE_ORIGIN + pan, TILE_ORIGIN, READ_WIDTH, TILE_SIZE};
        ClearImage(&dest, 0, 0, 0);
        select_draw_mode(0, 0);
        DrawOTag((OT_TYPE *)quads);
        u_long readback[READ_PIXELS * sizeof(u16) / sizeof(u_long)];
        StoreImage(&dest, readback);
        DrawSync(0);
        u16 pixels[READ_PIXELS];
        memcpy(pixels, readback, sizeof(pixels));
        /* Invert projection on the plane so both quads share the same UV mapping. */
        const int span = TILE_SIZE * 2 - pan;
        for (int y = 0; y < TILE_SIZE; ++y) {
            for (int x = 0; x < READ_WIDTH; ++x) {
                const int denominator = span - x;
                u16 expected = 0;
                if (TEX_W * x < ATLAS_W * denominator && span * y < TEX_H * denominator) {
                    expected = texels[(span * y / denominator) * ATLAS_W + TEX_W * x / denominator];
                }
                const u16 actual = pixels[y * READ_WIDTH + x];
                if (actual != expected) {
                    fprintf(stderr,
                            "model UV pan=%d indexed=%d at (%d,%d): got %04x, expected %04x\n", pan,
                            blend_indexed, x, y, actual, expected);
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int check_flat_dither_eligibility(int tpage, unsigned texel) {
    enum { NEUTRAL = 128, MIDDLE_X = TILE_ORIGIN + TILE_SIZE, UV_END = TILE_SIZE - 1 };
    const int o = TILE_ORIGIN;
    const unsigned flat_color = rgb555(DITHER_RED >> RGB888_SHIFT, DITHER_GREEN >> RGB888_SHIFT,
                                       DITHER_BLUE >> RGB888_SHIFT);
    POLY_F4 flat = {0};
    SetPolyF4(&flat);
    setXY4(&flat, o, o, MIDDLE_X, o, o, MIDDLE_X, MIDDLE_X, MIDDLE_X);
    setRGB0(&flat, DITHER_RED, DITHER_GREEN, DITHER_BLUE);
    termPrim(&flat);

    TILE rectangle = {0};
    SetTile(&rectangle);
    setXY0(&rectangle, MIDDLE_X, o);
    setWH(&rectangle, TILE_SIZE, TILE_SIZE);
    setRGB0(&rectangle, DITHER_RED, DITHER_GREEN, DITHER_BLUE);
    termPrim(&rectangle);

    POLY_FT4 textured = {0};
    SetPolyFT4(&textured);
    setXY4(&textured, o, o, MIDDLE_X, o, o, MIDDLE_X, MIDDLE_X, MIDDLE_X);
    setUV4(&textured, 0, 0, UV_END, 0, 0, UV_END, UV_END, UV_END);
    setRGB0(&textured, NEUTRAL, NEUTRAL, NEUTRAL);
    textured.tpage = tpage;
    termPrim(&textured);

    SPRT sprite = {0};
    SetSprt(&sprite);
    setXY0(&sprite, MIDDLE_X, o);
    setWH(&sprite, TILE_SIZE, TILE_SIZE);
    setRGB0(&sprite, NEUTRAL, NEUTRAL, NEUTRAL);
    termPrim(&sprite);

    /* Beetle PSX applies dither only to the modulated polygon in this set. */
    int failures = 0;
    for (int dither = 0; dither <= 1; ++dither) {
        select_draw_mode(tpage, dither);
        DrawOTag((OT_TYPE *)&flat);
        DrawOTag((OT_TYPE *)&rectangle);
        failures += check_texture(o, flat_color, "flat polygon color");
        failures += check_texture(MIDDLE_X, flat_color, "flat rectangle color");
        for (int raw = 0; raw <= 1; ++raw) {
            setShadeTex(&textured, raw);
            setShadeTex(&sprite, raw);
            draw_tile(o, o, 0, 0, 0, 0);
            draw_tile(MIDDLE_X, o, 0, 0, 0, 0);
            DrawOTag((OT_TYPE *)&textured);
            DrawOTag((OT_TYPE *)&sprite);
            failures +=
                check_dither_pixels(o, o, (texel & COLOR_MAX) << RGB888_SHIFT,
                                    ((texel >> 5) & COLOR_MAX) << RGB888_SHIFT,
                                    ((texel >> 10) & COLOR_MAX) << RGB888_SHIFT, dither && !raw);
            failures += check_texture(MIDDLE_X, texel, raw ? "raw sprite" : "modulated sprite");
        }
    }
    return failures;
}

static int check_textured_polygon_dither(void) {
    enum {
        PAGE_X = 256,
        PAGE_Y = 256,
        UV_END = TILE_SIZE - 1,
        NEUTRAL = 128,
        RED = 8,
        GREEN = 9,
        BLUE = 10,
        ADDITIVE_BLEND = 1,
        SAMPLE_X = TILE_ORIGIN + TILE_SIZE,
        OVERSIZED_LEFT = -512,
        OVERSIZED_RIGHT = 512,
    };
    const u16 texel = rgb555(RED, GREEN, BLUE);
    for (int y = 0; y < TILE_SIZE; y += WORD_BLOCK_SIZE) {
        for (int x = 0; x < TILE_SIZE; x += WORD_BLOCK_SIZE) {
            load_word_block(PAGE_X + x, PAGE_Y + y, texel);
        }
    }

    POLY_GT4 quad = {0};
    const int x = TILE_ORIGIN;
    const int end = x + TILE_SIZE;
    SetPolyGT4(&quad);
    setShadeTex(&quad, 1);
    setXY4(&quad, x, x, end, x, x, end, end, end);
    setUV4(&quad, 0, 0, UV_END, 0, 0, UV_END, UV_END, UV_END);
    quad.tpage = getTPage(DIRECT_COLOR_TEXTURE, ADDITIVE_BLEND, PAGE_X, PAGE_Y);
    int failures = check_flat_dither_eligibility(quad.tpage, texel);
    termPrim(&quad);
    select_draw_mode(0, 0);
    draw_tile(x, x, 0, 0, 0, 0);
    DrawOTag((OT_TYPE *)&quad);
    failures += check_texture(x, texel, "raw Gouraud polygon with dithering disabled");

    select_draw_mode(0, 1);
    draw_tile(x, x, 0, 0, 0, 0);
    DrawOTag((OT_TYPE *)&quad);
    failures += check_texture(x, texel, "raw Gouraud polygon with dithering enabled");
    draw_tile(SAMPLE_X, TILE_ORIGIN, 0, 0, 0, 0);
    sample_texture(SAMPLE_X, 0, 0, 0);
    failures += check_texture(SAMPLE_X, texel, "texture page inherited from polygon");

    draw_tile(SAMPLE_X, TILE_ORIGIN, 0, 0, 0, 0);
    draw_tile(SAMPLE_X, TILE_ORIGIN, RGB888_MAX, 0, 0, 1);
    failures += check_texture(SAMPLE_X, COLOR_MAX, "blend mode inherited from polygon");

    setShadeTex(&quad, 0);
    setRGB0(&quad, NEUTRAL, NEUTRAL, NEUTRAL);
    setRGB1(&quad, NEUTRAL, NEUTRAL, NEUTRAL);
    setRGB2(&quad, NEUTRAL, NEUTRAL, NEUTRAL);
    setRGB3(&quad, NEUTRAL, NEUTRAL, NEUTRAL);
    select_draw_mode(0, 0);
    DrawOTag((OT_TYPE *)&quad);
    failures += check_texture(x, texel, "modulated Gouraud polygon with dithering disabled");

    select_draw_mode(0, 1);
    DrawOTag((OT_TYPE *)&quad);
    failures += check_dither_pixels(x, x, RED << RGB888_SHIFT, GREEN << RGB888_SHIFT,
                                    BLUE << RGB888_SHIFT, 1);

    select_draw_mode(0, 0);
    draw_tile(SAMPLE_X, TILE_ORIGIN, 0, 0, 0, 0);
    setXY4(&quad, OVERSIZED_LEFT, x, OVERSIZED_RIGHT, x, OVERSIZED_LEFT, end, OVERSIZED_RIGHT, end);
    DrawOTag((OT_TYPE *)&quad);
    failures += check_dither_pixels(x, x, RED << RGB888_SHIFT, GREEN << RGB888_SHIFT,
                                    BLUE << RGB888_SHIFT, 1);
    sample_texture(SAMPLE_X, 0, 0, 0);
    failures += check_texture(SAMPLE_X, texel, "texture page inherited from rejected polygon");
    return failures;
}

static unsigned modulated_channel(unsigned texel, unsigned shade, int dither) {
    int value = (int)(texel * shade / (1 << (RGB888_SHIFT + 1))) + dither;
    if (value < 0) {
        return 0;
    }
    if (value > RGB888_MAX) {
        return COLOR_MAX;
    }
    return (unsigned)value >> RGB888_SHIFT;
}

static int check_color_arithmetic(void) {
    enum {
        PAGE_X = 448,
        PAGE_Y = 256,
        WIDTH = (COLOR_MAX + 1) * TILE_SIZE,
        HEIGHT = DRAW_SIZE,
        SHADES_PER_BATCH = HEIGHT / TILE_SIZE,
        BLUE_TEXEL_XOR = 10,
        BLUE_SHADE_XOR = 0x5a,
    };
    u16 texels[WIDTH * TILE_SIZE];
    for (int i = 0; i < WIDTH * TILE_SIZE; ++i) {
        unsigned r = i % WIDTH / TILE_SIZE;
        texels[i] = PIXEL_MASK_BIT | rgb555(r, COLOR_MAX - r, r ^ BLUE_TEXEL_XOR);
    }
    RECT texture = {PAGE_X, PAGE_Y, WIDTH, TILE_SIZE};
    u_long upload[WIDTH * TILE_SIZE * sizeof(u16) / sizeof(u_long)];
    memcpy(upload, texels, sizeof(texels));
    select_mask(0);
    LoadImage(&texture, upload);

    POLY_FT4 quad = {0};
    SetPolyFT4(&quad);
    quad.tpage = getTPage(DIRECT_COLOR_TEXTURE, 0, PAGE_X, PAGE_Y);
    setUV4(&quad, 0, 0, WIDTH, 0, 0, TILE_SIZE, WIDTH, TILE_SIZE);
    termPrim(&quad);
    RECT dest = {0, 0, WIDTH, HEIGHT};
    u_long readback[WIDTH * HEIGHT * sizeof(u16) / sizeof(u_long)];
    for (int mode = 0; mode < 3; ++mode) {
        const int raw = mode == 2;
        setShadeTex(&quad, raw);
        select_draw_mode(0, mode != 0);
        const int shade_count = raw ? SHADES_PER_BATCH : RGB888_MAX + 1;
        for (int start = 0; start < shade_count; start += SHADES_PER_BATCH) {
            ClearImage(&dest, 0, 0, 0);
            for (int row = 0; row < HEIGHT; row += TILE_SIZE) {
                int shade = start + row / TILE_SIZE;
                setXY4(&quad, 0, row, WIDTH, row, 0, row + TILE_SIZE, WIDTH, row + TILE_SIZE);
                setRGB0(&quad, shade, RGB888_MAX - shade, shade ^ BLUE_SHADE_XOR);
                DrawOTag((OT_TYPE *)&quad);
            }
            StoreImage(&dest, readback);
            DrawSync(0);
            for (int y = 0; y < HEIGHT; ++y) {
                unsigned shade = start + y / TILE_SIZE;
                for (int x = 0; x < WIDTH; ++x) {
                    unsigned r = x / TILE_SIZE;
                    const int delta = mode == 1 ? dither_offsets[y % TILE_SIZE][x % TILE_SIZE] : 0;
                    const unsigned expected =
                        raw ? texels[x]
                            : PIXEL_MASK_BIT |
                                  rgb555(
                                      modulated_channel(r, shade, delta),
                                      modulated_channel(COLOR_MAX - r, RGB888_MAX - shade, delta),
                                      modulated_channel(r ^ BLUE_TEXEL_XOR, shade ^ BLUE_SHADE_XOR,
                                                        delta));
                    u16 actual;
                    memcpy(&actual, (const u8 *)readback + (y * WIDTH + x) * sizeof(actual),
                           sizeof(actual));
                    if (actual != expected) {
                        fprintf(stderr,
                                "color arithmetic mode=%d texel=%u shade=%u phase=%d,%d: "
                                "got %04x, expected %04x\n",
                                mode, r, shade, x % TILE_SIZE, y % TILE_SIZE, actual, expected);
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
}

static int check_sprite_uv_wrap(void) {
    enum { PAGE_X = 512, PAGE_Y = 256, UV = TEXTURE_PAGE_SIZE - TILE_SIZE / 2 };
    const u16 colors[] = {COLOR_MAX, rgb555(0, COLOR_MAX, 0), rgb555(0, 0, COLOR_MAX),
                          rgb555(COLOR_MAX, COLOR_MAX, 0)};
    u16 pixels[TILE_PIXELS];
    load_word_block(PAGE_X + UV, PAGE_Y + UV, colors[0]);
    load_word_block(PAGE_X, PAGE_Y + UV, colors[1]);
    load_word_block(PAGE_X + UV, PAGE_Y, colors[2]);
    load_word_block(PAGE_X, PAGE_Y, colors[3]);
    int failures = 0;
    for (int mode = 0; mode < 4; ++mode) {
        const int flip_x = mode & 1, flip_y = (mode >> 1) & 1;
        const int tpage = getTPage(DIRECT_COLOR_TEXTURE, 0, PAGE_X, PAGE_Y);
        draw_gp0(0xe1000000u | tpage | (flip_x ? SPRITE_FLIP_X : 0) | (flip_y ? SPRITE_FLIP_Y : 0));
        draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, 0, 0);
        sample_texture(TILE_ORIGIN, 0, flip_x ? 0 : UV, flip_y ? 1 : UV);
        read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
        for (int i = 0; i < TILE_PIXELS; ++i) {
            const int row = i / TILE_SIZE, col = i % TILE_SIZE;
            const int quadrant =
                2 * ((row >= TILE_SIZE / 2) ^ flip_y) + ((col >= TILE_SIZE / 2) ^ flip_x);
            if (pixels[i] != colors[quadrant]) {
                fprintf(stderr, "sprite UV wrap flip=%d at (%d,%d): got %04x, expected %04x\n",
                        mode, col, row, pixels[i], colors[quadrant]);
                ++failures;
                break;
            }
        }
    }
    select_draw_mode(0, 0);
    return failures;
}

static int check_sprite_texture_window(void) {
    enum { PAGE_X = 448, PAGE_Y = 256, ATLAS_SIZE = 16, CELL_SIZE = 8 };
    u16 texels[ATLAS_SIZE * ATLAS_SIZE];
    for (int i = 0; i < ATLAS_SIZE * ATLAS_SIZE; ++i) {
        texels[i] = i + 1;
    }
    u_long data[ATLAS_SIZE * ATLAS_SIZE * sizeof(u16) / sizeof(u_long)];
    memcpy(data, texels, sizeof(texels));
    RECT atlas = {PAGE_X, PAGE_Y, ATLAS_SIZE, ATLAS_SIZE};
    LoadImage(&atlas, data);

    const int tpage = getTPage(DIRECT_COLOR_TEXTURE, 0, PAGE_X, PAGE_Y);
    const int o = TILE_ORIGIN;
    select_draw_mode(tpage, 0);
    sample_texture(o, 0, CELL_SIZE - 2, CELL_SIZE - 2);
    draw_gp0(0xe2000000u | 1 | (1 << 5) | (1 << 10) | (1 << 15));
    sample_texture(o + TILE_SIZE, 0, CELL_SIZE - 2, CELL_SIZE - 2);
    draw_gp0(0xe1000000u | tpage | SPRITE_FLIP_X | SPRITE_FLIP_Y);
    sample_texture(o + 2 * TILE_SIZE, 0, CELL_SIZE, CELL_SIZE + 1);
    draw_gp0(0xe2000000u);
    select_draw_mode(0, 0);

    static const int coords[][TILE_SIZE] = {{6, 7, 8, 9}, {14, 15, 8, 9}, {9, 8, 15, 14}};
    int failures = 0;
    for (int mode = 0; mode < (int)SDL_arraysize(coords); ++mode) {
        u16 pixels[TILE_PIXELS];
        read_tile(o + mode * TILE_SIZE, o, pixels);
        for (int i = 0; i < TILE_PIXELS; ++i) {
            const int u = coords[mode][i % TILE_SIZE], v = coords[mode][i / TILE_SIZE];
            const u16 expected = texels[v * ATLAS_SIZE + u];
            if (pixels[i] != expected) {
                fprintf(stderr, "sprite texture window mode=%d word=%d: got %04x, expected %04x\n",
                        mode, i, pixels[i], expected);
                ++failures;
                break;
            }
        }
    }
    return failures;
}

static int check_direct_page_wrap(void) {
    enum { UV = VRAM_WIDTH - LAST_TEXTURE_PAGE_X };
    select_draw_mode(getTPage(DIRECT_COLOR_TEXTURE, 0, LAST_TEXTURE_PAGE_X, 0), 0);
    draw_tile(0, 0, 0, 0, COLOR_MAX << RGB888_SHIFT, 0);
    DrawSync(0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, COLOR_MAX << RGB888_SHIFT, 0);
    draw_tile(0, 0, COLOR_MAX << RGB888_SHIFT, 0, 0, 0);
    sample_texture(TILE_ORIGIN, 0, UV, 0);
    return check_texture(TILE_ORIGIN, COLOR_MAX, "same-frame direct page wrap");
}

static int check_indexed_page_and_clut_wrap(void) {
    enum {
        PAGE_Y = 256,
        CLUT_Y = 64,
        TEXELS_PER_WORD = 2,
        UV = (VRAM_WIDTH - LAST_TEXTURE_PAGE_X) * TEXELS_PER_WORD,
        CLUT_INDEX = VRAM_WIDTH - LAST_CLUT_X,
        INDICES = CLUT_INDEX | (CLUT_INDEX << 8)
    };
    load_word_block(0, PAGE_Y, INDICES);
    load_word_block(0, PAGE_Y + WORD_BLOCK_SIZE, INDICES);
    select_draw_mode(getTPage(INDEXED_8_BIT_TEXTURE, 0, LAST_TEXTURE_PAGE_X, PAGE_Y), 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, 0, COLOR_MAX << RGB888_SHIFT, 0);
    draw_tile(0, CLUT_Y, 0, COLOR_MAX << RGB888_SHIFT, 0, 0);
    sample_texture(TILE_ORIGIN, getClut(LAST_CLUT_X, CLUT_Y), UV, 0);
    return check_texture(TILE_ORIGIN, rgb555(0, COLOR_MAX, 0),
                         "same-frame 8-bit page and CLUT wrap");
}

static int check_indexed_page_and_palette_edges(void) {
    enum {
        PAGE_Y = 256,
        PALETTE_Y = 96,
        MAX_PALETTE_SIZE = 256,
        EDGE_ROWS = 2,
        UV = TEXTURE_PAGE_SIZE - EDGE_ROWS,
    };
    static const struct {
        int format, texels_per_word, palette_size;
        u16 words[4][EDGE_ROWS];
        u8 indices[TILE_PIXELS];
    } cases[] = {
        {INDEXED_TEXTURE,
         4,
         16,
         {{0x4321, 0x8765}, {0x8765, 0xcba9}, {0xcba9, 0xfedc}, {0x0fed, 0x4321}},
         {3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 14, 15, 1, 2}},
        {INDEXED_8_BIT_TEXTURE,
         2,
         MAX_PALETTE_SIZE,
         {{0x100f, 0x807f}, {0x3231, 0xa0a1}, {0x0222, 0xfefe}, {0xe1e0, 0xffff}},
         {15, 16, 49, 50, 127, 128, 161, 160, 34, 2, 224, 225, 254, 254, 255, 255}},
    };
    u16 palette[MAX_PALETTE_SIZE];
    for (int i = 0; i < MAX_PALETTE_SIZE; ++i) {
        palette[i] = rgb555(i & COLOR_MAX, i >> 5, COLOR_MAX - (i & COLOR_MAX));
    }
    u_long palette_words[MAX_PALETTE_SIZE * sizeof(u16) / sizeof(u_long)];
    memcpy(palette_words, palette, sizeof(palette));
    int failures = 0;
    for (size_t c = 0; c < SDL_arraysize(cases); ++c) {
        RECT pal = {LAST_CLUT_X, PALETTE_Y, cases[c].palette_size, 1};
        LoadImage(&pal, palette_words);
        const int right = (LAST_TEXTURE_PAGE_X + UV / cases[c].texels_per_word) % VRAM_WIDTH;
        for (size_t i = 0; i < SDL_arraysize(cases[c].words); ++i) {
            RECT tex = {i % 2 ? LAST_TEXTURE_PAGE_X : right,
                        i < 2 ? VRAM_HEIGHT - EDGE_ROWS : PAGE_Y, 1, EDGE_ROWS};
            u_long data = 0;
            memcpy(&data, cases[c].words[i], sizeof(cases[c].words[i]));
            LoadImage(&tex, &data);
        }
        select_draw_mode(getTPage(cases[c].format, 0, LAST_TEXTURE_PAGE_X, PAGE_Y), 0);
        sample_texture(TILE_ORIGIN, getClut(LAST_CLUT_X, PALETTE_Y), UV, UV);
        u16 pixels[TILE_PIXELS];
        read_tile(TILE_ORIGIN, TILE_ORIGIN, pixels);
        for (int i = 0; i < TILE_PIXELS; ++i) {
            const u16 expected = palette[cases[c].indices[i]];
            if (pixels[i] != expected) {
                fprintf(stderr, "indexed page edge format=%d word=%d: got %04x, expected %04x\n",
                        cases[c].format, i, pixels[i], expected);
                ++failures;
                break;
            }
        }
    }
    return failures;
}

static int check_many_dirty_regions(void) {
    enum { REGIONS = 12, SAMPLE_WIDTH = 2, PAGE_Y = 256 };
    u16 expected[REGIONS];
    select_mask(0);
    load_word_block(0, PAGE_Y, COLOR_MAX);
    sample_vram_row(0, PAGE_Y, 0, SAMPLE_WIDTH);
    DrawSync(0);

    /* The disjoint writes exceed the dirty-region list before the first sample. */
    for (int i = 0; i < REGIONS; ++i) {
        expected[i] = rgb555(0, i + 1, COLOR_MAX - i);
        load_word_block(i * TEXTURE_PAGE_X_STEP, PAGE_Y, expected[i]);
    }
    for (int i = 0; i < REGIONS; ++i) {
        sample_vram_row(i * TEXTURE_PAGE_X_STEP, PAGE_Y, i, SAMPLE_WIDTH);
    }
    RECT result = {COPY_SAMPLE_X, TILE_ORIGIN, SAMPLE_WIDTH, REGIONS};
    u16 pixels[REGIONS * SAMPLE_WIDTH];
    u_long transfer[REGIONS * SAMPLE_WIDTH * sizeof(u16) / sizeof(u_long)] = {0};
    StoreImage(&result, transfer);
    DrawSync(0);
    memcpy(pixels, transfer, sizeof(pixels));
    for (int i = 0; i < REGIONS * SAMPLE_WIDTH; ++i) {
        if (pixels[i] != expected[i / SAMPLE_WIDTH]) {
            fprintf(stderr, "dirty VRAM region %d: got %04x, expected %04x\n", i / SAMPLE_WIDTH,
                    pixels[i], expected[i / SAMPLE_WIDTH]);
            return 1;
        }
    }
    return 0;
}

static void set_area_start(int x, int y) { draw_gp0(0xe3000000u | x | (y << 10)); }

static void set_area_end(int x, int y) { draw_gp0(0xe4000000u | x | (y << 10)); }

static int check_scaled_draw_area_switch(void) {
    enum { SCALE = 2, NEW_LEFT_EDGE = DRAW_SIZE / 2 };
    if (Psyz_VideoSetResolution((PsyzSize){0}) != 0 ||
        Psyz_VideoSetInternalResolution(SCALE) != 0 ||
        Psyz_VideoGetInternalResolution() != SCALE) {
        fputs("Could not configure scaled VRAM\n", stderr);
        return 1;
    }
    DRAWENV draw;
    SetDefDrawEnv(&draw, 0, 0, DRAW_SIZE, DRAW_SIZE);
    PutDrawEnv(&draw);
    RECT tile = {TILE_ORIGIN, TILE_ORIGIN, TILE_SIZE, TILE_SIZE};
    ClearImage(&tile, 0, 0, 0);
    select_mask(0);
    select_draw_mode(0, 0);
    draw_tile(TILE_ORIGIN, TILE_ORIGIN, 0, RGB888_MAX, 0, 0);
    set_area_start(NEW_LEFT_EDGE, 0);
    int failures = check_texture(TILE_ORIGIN, rgb555(0, COLOR_MAX, 0), "scaled draw area change");
    set_area_start(0, 0);
    Psyz_VideoSetInternalResolution(1);
    return failures;
}

static int check_line_vram_corner(void) {
    enum { X = VRAM_WIDTH - TILE_SIZE, Y = VRAM_HEIGHT - TILE_SIZE, RED = 8, ADDITIVE = 1 };
    const u16 expected[TILE_PIXELS] = {[0] = RED, [5] = RED, [6] = RED * 2, [10] = RED, [15] = RED};
    RECT region = {X, Y, TILE_SIZE, TILE_SIZE};
    LINE_F3 line = {0};
    SetLineF3(&line);
    setXY3(&line, X, Y, X + 2, Y + 1, VRAM_WIDTH - 1, VRAM_HEIGHT - 1);
    setRGB0(&line, RED << RGB888_SHIFT, 0, 0);
    setSemiTrans(&line, 1);
    termPrim(&line);

    ClearImage(&region, 0, 0, 0);
    set_area_end(VRAM_WIDTH - 1, VRAM_HEIGHT - 1);
    select_draw_mode(getTPage(0, ADDITIVE, 0, 0), 0);
    DrawOTag((OT_TYPE *)&line);
    set_area_end(DRAW_SIZE - 1, DRAW_SIZE - 1);
    u16 words[TILE_PIXELS];
    read_tile(X, Y, words);
    for (int i = 0; i < TILE_PIXELS; ++i) {
        if (words[i] != expected[i]) {
            fprintf(stderr, "polyline at the VRAM corner word %d: got %04x, expected %04x\n", i,
                    words[i], expected[i]);
            return 1;
        }
    }
    return 0;
}

static int check_draw_area_registers(void) {
    enum { START = TILE_ORIGIN + 1, END = TILE_ORIGIN + 2, CORNER = TILE_ORIGIN + 3 };
    const int o = TILE_ORIGIN;
    RECT region = {o, o, TILE_SIZE, TILE_SIZE};
    ClearImage(&region, 0, 0, 0);
    select_draw_mode(0, 0);

    set_area_start(START, START);
    set_area_end(END, END);
    draw_tile(o, o, RGB888_MAX, 0, 0, 0);
    set_area_start(END, END);
    draw_tile(o, o, 0, RGB888_MAX, 0, 0);
    set_area_start(CORNER, CORNER);
    draw_tile(o, o, RGB888_MAX, RGB888_MAX, RGB888_MAX, 0);
    set_area_end(CORNER, CORNER);
    draw_tile(o, o, 0, 0, RGB888_MAX, 0);
    set_area_end(END, END);
    draw_tile(o, o, RGB888_MAX, RGB888_MAX, RGB888_MAX, 0);
    set_area_start(0, 0);
    set_area_end(DRAW_SIZE - 1, DRAW_SIZE - 1);
    u16 pixels[TILE_PIXELS];
    read_tile(o, o, pixels);
    const u16 expected[TILE_PIXELS] = {
        [5] = COLOR_MAX,       [6] = COLOR_MAX,        [9] = COLOR_MAX,
        [10] = COLOR_MAX << 5, [15] = COLOR_MAX << 10,
    };
    for (int i = 0; i < TILE_PIXELS; ++i) {
        if (pixels[i] != expected[i]) {
            fprintf(stderr, "draw area command order at word %d: got %04x, expected %04x\n", i,
                    pixels[i], expected[i]);
            return 1;
        }
    }
    return 0;
}

static int check_signed_draw_offsets(void) {
    enum { OFFSET_X = 7, OFFSET_Y = 600, COORD_MASK = 0x7ff, DISPLAY_HEIGHT = 240 };
    int failures = 0;
    for (int frame = 0; frame < 2; ++frame) {
        const int o = TILE_ORIGIN, origin_y = frame * DRAW_SIZE, y = origin_y + o;
        DISPENV display;
        SetDefDispEnv(&display, 0, origin_y, DRAW_SIZE, DISPLAY_HEIGHT);
        PutDispEnv(&display);
        RECT region = {o, y, TILE_SIZE, TILE_SIZE};
        ClearImage(&region, 0, 0, 0);
        const int dy = frame ? OFFSET_Y : -OFFSET_Y;
        set_area_start(0, origin_y);
        set_area_end(DRAW_SIZE - 1, origin_y + DRAW_SIZE - 1);
        draw_gp0(0xe5000000u | OFFSET_X | ((dy & COORD_MASK) << 11));
        draw_tile(o - OFFSET_X, y - dy, RGB888_MAX, 0, 0, 0);
        TILE tile = {0};
        SetTile(&tile);
        setXY0(&tile, o - OFFSET_X + TILE_SIZE / 2, y - dy);
        setWH(&tile, TILE_SIZE / 2, TILE_SIZE);
        setRGB0(&tile, 0, RGB888_MAX, 0);
        termPrim(&tile);
        DrawOTag((OT_TYPE *)&tile);

        u16 pixels[TILE_PIXELS];
        read_tile(o, y, pixels);
        for (int i = 0; i < TILE_PIXELS; ++i) {
            const u16 expected = i % TILE_SIZE < TILE_SIZE / 2 ? COLOR_MAX : COLOR_MAX << 5;
            if (pixels[i] != expected) {
                fprintf(stderr, "signed draw offset %d at word %d: got %04x, expected %04x\n", dy,
                        i, pixels[i], expected);
                ++failures;
                break;
            }
        }
    }
    draw_gp0(0xe5000000u);
    set_area_start(0, 0);
    set_area_end(DRAW_SIZE - 1, DRAW_SIZE - 1);
    return failures;
}

int main(void) {
    DRAWENV env;
    ResetGraph(0);
    VSync(0);
    SetDefDrawEnv(&env, 0, 0, DRAW_SIZE, DRAW_SIZE);
    PutDrawEnv(&env);

    int failures = check_dither(TILE_ORIGIN, TILE_ORIGIN, 0);
    failures += check_dither(TILE_ORIGIN, TILE_ORIGIN, 1);
    failures += check_dither(TILE_ORIGIN + 1, TILE_ORIGIN + 2, 1);
    failures += check_flat_line(0, 0, 0);
    failures += check_flat_line(0, 0, 1);
    failures += check_flat_line(0, 1, 1);
    failures += check_flat_line(1, 0, 1);
    failures += check_flat_line(1, 1, 1);
    failures += check_point_line();
    failures += check_sloped_and_shaded_lines();
    failures += check_sdk_polyline();
    failures += check_line_vram_corner();
    failures += check_large_line(0, 0);
    failures += check_large_line(0, 1);
    failures += check_large_line(1, 0);
    failures += check_large_line(1, 1);
    failures += check_blend(0, rgb555(6, 15, 18));
    failures += check_blend(1, rgb555(12, 30, COLOR_MAX));
    failures += check_blend(2, rgb555(0, 8, 19));
    failures += check_blend(3, rgb555(6, 21, 30));
    failures += check_blend_precision();
    failures += check_textured_blend();
    failures += check_blend_channel_range();
    failures += check_primitive_masks();
    failures += check_vram_fill_mask();
    failures += check_masked_transfers();
    failures += check_copy_overlap(64, FORCE_MASK | CHECK_MASK);
    failures += check_copy_overlap(VRAM_WIDTH - 64, FORCE_MASK | CHECK_MASK);
    failures += check_copy_overlap(VRAM_WIDTH - 64, 0);
    failures += check_transfer_edges(VRAM_WIDTH - 2, 60);
    failures += check_transfer_edges(64, VRAM_HEIGHT - 1);
    failures += check_transfer_edges(VRAM_WIDTH - 2, VRAM_HEIGHT - 1);
    failures += check_clear_draw_order();
    failures += check_copy_visibility();
    failures += check_gte_near_plane();
    failures += check_clipped_model();
    failures += check_saturated_model_clip();
    failures += check_oversized_projected_model();
    failures += check_projection_transport();
    failures += check_subpixel_model_winding();
    failures += check_subpixel_model_draw();
    failures += check_integer_quad_seams();
    failures += check_perspective_model_uv();
    failures += check_clut_visibility();
    failures += check_textured_polygon_dither();
    failures += check_sprite_uv_wrap();
    failures += check_sprite_texture_window();
    failures += check_direct_page_wrap();
    failures += check_indexed_page_and_clut_wrap();
    failures += check_indexed_page_and_palette_edges();
    failures += check_many_dirty_regions();
    failures += check_color_arithmetic();
    failures += check_draw_area_registers();
    failures += check_scaled_draw_area_switch();
    failures += check_signed_draw_offsets();
    failures += check_scaled_canvas_blend();
    failures += check_signed_draw_offsets();
    failures += check_queued_texture_uploads();
    failures += check_mesh_upload_wrap();
    failures += check_alternating_canvas_reads();
    return failures != 0;
}
