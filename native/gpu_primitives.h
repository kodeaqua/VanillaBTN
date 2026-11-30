#ifndef VANILLABTN_GPU_PRIMITIVES_H
#define VANILLABTN_GPU_PRIMITIVES_H

#include <psyz/types.h>

static inline int vanillabtn_model_overlaps_draw_band(int x0, int x1, int x2, int x3) {
    enum { DRAW_BAND_LEFT = -19, DRAW_BAND_RIGHT = 320 };
    const int right_of_left_edge =
        x0 >= DRAW_BAND_LEFT || x1 >= DRAW_BAND_LEFT || x2 >= DRAW_BAND_LEFT || x3 >= DRAW_BAND_LEFT;
    const int left_of_right_edge =
        x0 < DRAW_BAND_RIGHT || x1 < DRAW_BAND_RIGHT || x2 < DRAW_BAND_RIGHT || x3 < DRAW_BAND_RIGHT;
    return right_of_left_edge && left_of_right_edge;
}

int vanillabtn_gpu_push_prim(u_long *packet, int available_words);
int Draw_PushPrim(u_long *packet, int available_words);

#endif
