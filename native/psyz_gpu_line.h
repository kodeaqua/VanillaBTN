static void EnqueueLineRun(SDL_Point start, SDL_Point end, u32 rgb, u8 alpha, u16 tpage) {
    const int left = SDL_min(start.x, end.x), right = SDL_max(start.x, end.x) + 1;
    const int top = SDL_min(start.y, end.y), bottom = SDL_max(start.y, end.y) + 1;
    const SDL_Point corners[] = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
    Draw_EnsureBufferWillNotOverflow(4, 6);
    const u16 base = n_vertices;
    for (int i = 0; i < 4; ++i) {
        Vertex *v = &vertex_cur[i];
        *v = (Vertex){.x = (short)corners[i].x,
                      .y = (short)corners[i].y,
                      .r = (u8)rgb,
                      .g = (u8)(rgb >> 8),
                      .b = (u8)(rgb >> 16),
                      .a = alpha};
        SET_TC(v, tpage, -1);
    }
    const u16 indices[] = {base, base + 1, base + 2, base, base + 2, base + 3};
    memcpy(index_cur, indices, sizeof(indices));
    Draw_EnqueueBuffer(4, 6);
}

enum { LINE_XY_BITS = 32, LINE_RGB_BITS = 12, LINE_XY_BIAS = 1024, LINE_XY_TIE_BIAS = 1024 };
static const Sint64 line_xy_unit = INT64_C(1) << LINE_XY_BITS;

static Sint64 LineCoordinateStep(int delta, int length) {
    const Sint64 exact = delta * line_xy_unit;
    const int bias = delta < 0 ? 1 - length : length - 1;
    return (exact + bias) / length;
}

static void EnqueueLineSegment(SDL_Point start, SDL_Point end, u32 from, u32 to, u8 alpha,
                               u16 tpage) {
    enum { MAX_LINE_WIDTH = 1023, MAX_LINE_HEIGHT = 511, RGB_UNIT = 1 << LINE_RGB_BITS };
    const int width = abs(end.x - start.x), height = abs(end.y - start.y);
    if (width > MAX_LINE_WIDTH || height > MAX_LINE_HEIGHT) {
        return;
    }
    const int length = SDL_max(width, height);
    if (!length || (from == to && (!width || !height))) {
        EnqueueLineRun(start, end, from, alpha, tpage);
        return;
    }
    if (start.x > end.x) {
        const SDL_Point point = start;
        const u32 color = from;
        start = end;
        from = to;
        end = point;
        to = color;
    }
    const Sint64 dx = LineCoordinateStep(end.x - start.x, length);
    const Sint64 dy = LineCoordinateStep(end.y - start.y, length);
    /* PS1 resolves ties differently for X and for decreasing Y. */
    Sint64 x = (start.x + LINE_XY_BIAS) * line_xy_unit + line_xy_unit / 2 - LINE_XY_TIE_BIAS;
    Sint64 y = (start.y + LINE_XY_BIAS) * line_xy_unit + line_xy_unit / 2;
    if (dy < 0) {
        y -= LINE_XY_TIE_BIAS;
    }
    int color[3], step[3];
    for (int i = 0; i < 3; ++i) {
        const int first = (u8)(from >> (i * 8));
        const int last = (u8)(to >> (i * 8));
        color[i] = first * RGB_UNIT + RGB_UNIT / 2;
        step[i] = (last - first) * RGB_UNIT / length;
    }
    SDL_Point first = start, last = start;
    u32 run_color = from;
    for (int i = 0; i <= length; ++i) {
        const SDL_Point next = {(int)(x >> LINE_XY_BITS) - LINE_XY_BIAS,
                                (int)(y >> LINE_XY_BITS) - LINE_XY_BIAS};
        const u32 rgb = (u32)(color[0] >> LINE_RGB_BITS) | (u32)(color[1] >> LINE_RGB_BITS) << 8 |
                        (u32)(color[2] >> LINE_RGB_BITS) << 16;
        if (rgb != run_color || (width >= height ? next.y != first.y : next.x != first.x)) {
            EnqueueLineRun(first, last, run_color, alpha, tpage);
            first = next;
            run_color = rgb;
        }
        last = next;
        x += dx;
        y += dy;
        for (int channel = 0; channel < 3; ++channel) {
            color[channel] += step[channel];
        }
    }
    EnqueueLineRun(first, last, run_color, alpha, tpage);
}

static SDL_Point UnpackLinePoint(u_long word) {
    const u_long coord_mask = LINE_XY_BIAS * 2 - 1;
    return (SDL_Point){s11((short)(word & coord_mask)), s11((short)((word >> 16) & coord_mask))};
}

static int PushPsxLine(const u_long *packets, int count, int code) {
    const bool shaded = (code & GOURAUD) != 0;
    const bool polyline = (code & EXTRA_VERTEX) != 0;
    const int stride = shaded ? 2 : 1;
    if (count < 2 + stride) {
        return count;
    }
    const u8 alpha = code & SEMITRANSP ? 0x80 : 0xff;
    u16 tpage = cur_tpage | TPAGE_NOTEXTURE;
    if (CanLineDither()) {
        tpage |= TPAGE_DITHER;
    }
    const u32 rgb_mask = 0xffffff;
    u32 last_color = packets[0] & rgb_mask;
    SDL_Point last_point = UnpackLinePoint(packets[1]);
    int i = 2;
    while (count - i >= stride) {
        if (i > 2 && (packets[i] & 0xf000f000u) == 0x50005000u) {
            return i + 1;
        }
        const u32 next_color = shaded ? packets[i++] & rgb_mask : last_color;
        const SDL_Point next_point = UnpackLinePoint(packets[i++]);
        EnqueueLineSegment(last_point, next_point, last_color, next_color, alpha, tpage);
        if (!polyline) {
            return i;
        }
        last_color = next_color;
        last_point = next_point;
    }
    return count;
}
