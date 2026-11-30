#include "geometry_precision.h"
#include <string.h>

enum {
    MAX_POLYGON_VERTICES = 4,
    GTE_FRACTION_BITS = 16,
    PACKET_WORD_BITS = 32,
    GPU_POLYGON_MASK = 0xe0,
    GPU_POLYGON = 0x20,
    GPU_GOURAUD = 0x10,
    GPU_QUAD = 0x08,
    GPU_TEXTURED = 0x04,
    GPU_COMMAND_SHIFT = 24,
};

typedef struct {
    u32 xy, projection;
} ProjectedVertex;

typedef struct {
    const OT_TYPE *packet;
    u32 tag, header;
    ProjectedVertex points[MAX_POLYGON_VERTICES];
} ProjectedPacket;

static ProjectedVertex projected_fifo[MAX_POLYGON_VERTICES];
static ProjectedPacket projected_packets[VANILLABTN_PROJECTION_RECORDS];
static u32 next_tag;

_Static_assert(sizeof(u_long) * 8 == PACKET_WORD_BITS * 2, "projection uses native GPU words");
_Static_assert(offsetof(DR_ENV, code) == sizeof(OT_TYPE), "native ordering table header");

static u32 pack_fraction(int ratio, int coordinate) {
    const unsigned shift = GTE_FRACTION_BITS - PROJECTION_FRACTION_BITS;
    return ((uint64_t)((int64_t)ratio * coordinate) >> shift) & PROJECTION_FRACTION_MASK;
}

void vanillabtn_capture_projection(int x, int y, int z, int ratio, int ir1, int ir2, bool valid) {
    memmove(projected_fifo, projected_fifo + 1, sizeof(projected_fifo) - sizeof(projected_fifo[0]));
    const u32 xy = (u32)(u16)x | (u32)(u16)y << GTE_FRACTION_BITS;
    const u32 projection = valid && z > 0 && z <= UINT16_MAX
                               ? (u32)z << PROJECTION_DEPTH_SHIFT |
                                     pack_fraction(ratio, ir2) << PROJECTION_FRACTION_BITS |
                                     pack_fraction(ratio, ir1)
                               : 0;
    projected_fifo[MAX_POLYGON_VERTICES - 1] = (ProjectedVertex){xy, projection};
}

static int subpixel_axis(ProjectedVertex vertex, unsigned axis) {
    const int whole = (s16)(vertex.xy >> (axis * GTE_FRACTION_BITS));
    const int fraction = (vertex.projection >> (axis * PROJECTION_FRACTION_BITS)) &
                         PROJECTION_FRACTION_MASK;
    return whole * (1 << PROJECTION_FRACTION_BITS) + fraction;
}

bool vanillabtn_model_is_front_facing(int winding) {
    const ProjectedVertex *v = projected_fifo + 1;
    if (!v[0].projection || !v[1].projection || !v[2].projection) {
        return winding > 0;
    }

    const int x = subpixel_axis(v[0], 0), y = subpixel_axis(v[0], 1);
    const int dx1 = subpixel_axis(v[1], 0) - x, dy1 = subpixel_axis(v[1], 1) - y;
    const int dx2 = subpixel_axis(v[2], 0) - x, dy2 = subpixel_axis(v[2], 1) - y;
    return (int64_t)dx1 * dy2 > (int64_t)dy1 * dx2;
}

static unsigned polygon_layout(unsigned opcode, unsigned count, unsigned *stride) {
    if ((opcode & GPU_POLYGON_MASK) != GPU_POLYGON) {
        return 0;
    }
    const unsigned vertices = (opcode & GPU_QUAD) ? 4 : 3;
    const unsigned gouraud = (opcode & GPU_GOURAUD) != 0;
    *stride = 1 + ((opcode & GPU_TEXTURED) != 0) + gouraud;
    return count == vertices * *stride + !gouraud ? vertices : 0;
}

void vanillabtn_tag_projected_model(OT_TYPE *packet) {
    const u8 *payload = (const u8 *)(packet + 1);
    u32 header;
    if (!packet->len) {
        return;
    }
    memcpy(&header, payload, sizeof(header));
    unsigned stride;
    const unsigned vertices =
        polygon_layout(header >> GPU_COMMAND_SHIFT, (u32)packet->len, &stride);
    if (!vertices) {
        return;
    }
    const ProjectedVertex *source = projected_fifo + MAX_POLYGON_VERTICES - vertices;
    for (unsigned i = 0; i < vertices; ++i) {
        u32 xy;
        memcpy(&xy, payload + (1 + i * stride) * sizeof(u32), sizeof(xy));
        if (!source[i].projection || xy != source[i].xy) {
            return;
        }
    }

    if (++next_tag == 0) {
        ++next_tag;
    }
    ProjectedPacket *record = &projected_packets[next_tag % VANILLABTN_PROJECTION_RECORDS];
    record->packet = packet;
    record->tag = next_tag;
    record->header = header;
    memcpy(record->points, source, vertices * sizeof(*source));
    /* Keep the SDK length in the low word and use the native padding for identity. */
    packet->len |= (u_long)next_tag << PACKET_WORD_BITS;
}

void vanillabtn_queue_projection(const OT_TYPE *packet, u_long *words, unsigned count) {
    const u32 tag = packet->len >> PACKET_WORD_BITS;
    if (!tag || !count) {
        return;
    }
    const ProjectedPacket *record = &projected_packets[tag % VANILLABTN_PROJECTION_RECORDS];
    if (record->tag != tag || record->packet != packet || record->header != (u32)words[0]) {
        return;
    }
    unsigned stride;
    const unsigned vertices = polygon_layout((u32)words[0] >> GPU_COMMAND_SHIFT, count, &stride);
    /* Check every corner before carrying precision into the copied command. */
    for (unsigned i = 0; i < vertices; ++i) {
        if ((u32)words[1 + i * stride] != record->points[i].xy) {
            return;
        }
    }
    for (unsigned i = 0; i < vertices; ++i) {
        words[1 + i * stride] |= (u_long)record->points[i].projection << PACKET_WORD_BITS;
    }
}
