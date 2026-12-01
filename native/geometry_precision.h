#ifndef VANILLABTN_GEOMETRY_PRECISION_H
#define VANILLABTN_GEOMETRY_PRECISION_H

#include <libgpu.h>
#include <libgte.h>
#include <stdbool.h>
#include <stddef.h>

enum {
    VANILLABTN_PROJECTION_RECORDS = 32768,
    PROJECTION_FRACTION_BITS = 8,
    PROJECTION_FRACTION_MASK = (1 << PROJECTION_FRACTION_BITS) - 1,
    PROJECTION_DEPTH_SHIFT = PROJECTION_FRACTION_BITS * 2,
};

void vanillabtn_capture_projection(int x, int y, int z, int ratio, int ir1, int ir2, bool valid);
bool vanillabtn_model_is_front_facing(int winding);
bool vanillabtn_model_needs_clipping(u32 flags);
void vanillabtn_tag_projected_model(OT_TYPE *packet);
void vanillabtn_queue_projection(const OT_TYPE *packet, u_long *words, unsigned count);
/* The projection FIFO must still contain this primitive's original corners. */
size_t vanillabtn_clip_model_tmd(const SVECTOR *vertices, unsigned vertex_count,
                                const u8 *source, const DRAWENV *draw, OT_TYPE *slot,
                                void *output, size_t available);

#endif
