#include "geometry_precision.h"
#include <math.h>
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
    u16 uv_fraction;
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
    projected_fifo[MAX_POLYGON_VERTICES - 1] =
        (ProjectedVertex){.xy = xy, .projection = projection};
}

static int subpixel_axis(ProjectedVertex vertex, unsigned axis) {
    const int whole = (s16)(vertex.xy >> (axis * GTE_FRACTION_BITS));
    const int fraction = (vertex.projection >> (axis * PROJECTION_FRACTION_BITS)) &
                         PROJECTION_FRACTION_MASK;
    return whole * (1 << PROJECTION_FRACTION_BITS) + fraction;
}

static bool triangle_front_facing(const ProjectedVertex v[3]) {
    const int x = subpixel_axis(v[0], 0), y = subpixel_axis(v[0], 1);
    const int dx1 = subpixel_axis(v[1], 0) - x, dy1 = subpixel_axis(v[1], 1) - y;
    const int dx2 = subpixel_axis(v[2], 0) - x, dy2 = subpixel_axis(v[2], 1) - y;
    return (int64_t)dx1 * dy2 > (int64_t)dy1 * dx2;
}

bool vanillabtn_model_is_front_facing(int winding) {
    const ProjectedVertex *v = projected_fifo + 1;
    return v[0].projection && v[1].projection && v[2].projection
               ? triangle_front_facing(v)
               : winding > 0;
}

bool vanillabtn_model_needs_clipping(u32 flags) {
    enum {
        SCREEN_X_SATURATION = 1u << 14,
        SCREEN_Y_SATURATION = 1u << 13,
        DIVIDE_OVERFLOW = 1u << 17,
        TRANSFORM_OVERFLOW = 0x7e000000u,
    };
    return (flags & (SCREEN_X_SATURATION | SCREEN_Y_SATURATION | DIVIDE_OVERFLOW)) &&
           !(flags & TRANSFORM_OVERFLOW);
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

static void tag_projected_packet(OT_TYPE *packet, u32 header, const ProjectedVertex *points,
                                 unsigned count) {
    if (++next_tag == 0) {
        ++next_tag;
    }
    ProjectedPacket *record = &projected_packets[next_tag % VANILLABTN_PROJECTION_RECORDS];
    record->packet = packet;
    record->tag = next_tag;
    record->header = header;
    memcpy(record->points, points, count * sizeof(*points));
    /* Keep the SDK length in the low word and use the native padding for identity. */
    packet->len |= (u_long)next_tag << PACKET_WORD_BITS;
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

    tag_projected_packet(packet, header, source, vertices);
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
        const unsigned xy = 1 + i * stride;
        words[xy] |= (u_long)record->points[i].projection << PACKET_WORD_BITS;
        if ((words[0] >> GPU_COMMAND_SHIFT) & GPU_TEXTURED) {
            words[xy + 1] |= (u_long)record->points[i].uv_fraction << PACKET_WORD_BITS;
        }
    }
}

enum {
    CLIP_X, CLIP_Y, CLIP_Z, CLIP_R, CLIP_G, CLIP_B, CLIP_U, CLIP_V, CLIP_ATTRIBUTES,
    CLIP_PLANES = 6,
    CLIP_MAX_POINTS = 3 + CLIP_PLANES,
    CLIP_MAX_TRIANGLES = (CLIP_MAX_POINTS - 2) * 2,
    SCREEN_COORD_MIN = -1024,
    SCREEN_COORD_MAX = 1023,
    MATRIX_SCALE = 4096,
};

typedef struct {
    double value[CLIP_ATTRIBUTES];
    const ProjectedVertex *original;
} ClipVertex;

typedef struct {
    double x, y, z, offset;
} ModelClipPlane;

static double plane_distance(ClipVertex point, ModelClipPlane plane) {
    return plane.x * point.value[CLIP_X] + plane.y * point.value[CLIP_Y] +
           plane.z * point.value[CLIP_Z] + plane.offset;
}

static unsigned clip_triangle(ClipVertex points[CLIP_MAX_POINTS], const ModelClipPlane *planes) {
    unsigned count = 3;
    for (unsigned plane = 0; plane < CLIP_PLANES && count; ++plane) {
        ClipVertex clipped[CLIP_MAX_POINTS];
        unsigned kept = 0;
        ClipVertex previous = points[count - 1];
        double before = plane_distance(previous, planes[plane]);
        for (unsigned i = 0; i < count; ++i) {
            ClipVertex current = points[i];
            double after = plane_distance(current, planes[plane]);
            if ((before < 0 && after > 0) || (before > 0 && after < 0)) {
                /* Use the same endpoint order on both sides of a shared edge. */
                const ClipVertex *outside = before < 0 ? &previous : &current;
                const ClipVertex *inside = before < 0 ? &current : &previous;
                const double ratio = (before < 0 ? before : -after) / (before - after);
                for (unsigned j = 0; j < CLIP_ATTRIBUTES; ++j) {
                    clipped[kept].value[j] =
                        outside->value[j] + ratio * (inside->value[j] - outside->value[j]);
                }
                clipped[kept].original = NULL;
                ++kept;
            }
            if (after >= 0) {
                clipped[kept++] = current;
            }
            previous = current;
            before = after;
        }
        memcpy(points, clipped, kept * sizeof(*points));
        count = kept;
    }
    return count;
}

static ProjectedVertex clip_project(ClipVertex vertex) {
    if (vertex.original && vertex.original->projection) {
        return *vertex.original;
    }
    const double z = vertex.value[CLIP_Z];
    const double scale = 1 << PROJECTION_FRACTION_BITS;
    const double x_coord =
        fmin(fmax(vertex.value[CLIP_X] / z, SCREEN_COORD_MIN), SCREEN_COORD_MAX);
    const double y_coord =
        fmin(fmax(vertex.value[CLIP_Y] / z, SCREEN_COORD_MIN), SCREEN_COORD_MAX);
    const int x = (int)floor(x_coord * scale);
    const int y = (int)floor(y_coord * scale);
    const unsigned depth = (unsigned)fmin(z + 0.5, UINT16_MAX);
    const unsigned u = (unsigned)(vertex.value[CLIP_U] * scale);
    const unsigned v = (unsigned)(vertex.value[CLIP_V] * scale);
    return (ProjectedVertex){
        .xy = (u32)(u16)(x >> PROJECTION_FRACTION_BITS) |
              (u32)(u16)(y >> PROJECTION_FRACTION_BITS) << GTE_FRACTION_BITS,
        .projection = (depth << PROJECTION_DEPTH_SHIFT) |
                      ((y & PROJECTION_FRACTION_MASK) << PROJECTION_FRACTION_BITS) |
                      (x & PROJECTION_FRACTION_MASK),
        .uv_fraction = (u & PROJECTION_FRACTION_MASK) |
                       ((v & PROJECTION_FRACTION_MASK) << PROJECTION_FRACTION_BITS),
    };
}

size_t vanillabtn_clip_model_tmd(const SVECTOR *vertices, unsigned vertex_count,
                                const u8 *source, const DRAWENV *draw, OT_TYPE *slot,
                                void *output, size_t available) {
    const unsigned code = source[3] & ~(GPU_QUAD | 1u);
    const bool textured = (code & GPU_TEXTURED) != 0;
    const bool gouraud = (code & GPU_GOURAUD) != 0;
    const unsigned corners = (source[3] & GPU_QUAD) ? 4 : 3;
    const u8 *uv = source + sizeof(u32);
    const u8 *colors = uv + (textured ? corners * sizeof(u32) : 0);
    const u8 *indices = colors + (gouraud ? corners : 1) * sizeof(u32);

    MATRIX matrix;
    int center_x, center_y;
    ReadRotMatrix(&matrix);
    ReadGeomOffset(&center_x, &center_y);
    const unsigned focal = (u16)ReadGeomScreen();
    const int left = draw->clip.x - draw->ofs[0];
    const int top = draw->clip.y - draw->ofs[1];
    const ModelClipPlane planes[CLIP_PLANES] = {
        {0, 0, 1, -(double)(focal / 2 + 1)},
        {0, 0, -1, UINT16_MAX},
        {1, 0, -fmax(left - 1, SCREEN_COORD_MIN), 0},
        {-1, 0, fmin(left + draw->clip.w, SCREEN_COORD_MAX), 0},
        {0, 1, -fmax(top - 1, SCREEN_COORD_MIN), 0},
        {0, -1, fmin(top + draw->clip.h, SCREEN_COORD_MAX), 0},
    };
    const ProjectedVertex *original = projected_fifo + MAX_POLYGON_VERTICES - corners;
    ClipVertex transformed[MAX_POLYGON_VERTICES] = {0};
    for (unsigned i = 0; i < corners; ++i) {
        u16 index;
        memcpy(&index, indices + i * sizeof(index), sizeof(index));
        if (index >= vertex_count) {
            return 0;
        }
        const SVECTOR *v = &vertices[index];
        transformed[i].original = &original[i];
        double *p = transformed[i].value;
        for (unsigned axis = 0; axis < 3; ++axis) {
            const short *row = matrix.m[axis];
            const int64_t rotated =
                (int64_t)row[0] * v->vx + (int64_t)row[1] * v->vy + (int64_t)row[2] * v->vz;
            p[axis] = matrix.t[axis] + floor((double)rotated / MATRIX_SCALE);
        }
        p[CLIP_X] = p[CLIP_X] * focal + p[CLIP_Z] * center_x;
        p[CLIP_Y] = p[CLIP_Y] * focal + p[CLIP_Z] * center_y;
        const u8 *rgb = colors + (gouraud ? i * sizeof(u32) : 0);
        p[CLIP_R] = rgb[0];
        p[CLIP_G] = rgb[1];
        p[CLIP_B] = rgb[2];
        if (textured) {
            p[CLIP_U] = uv[i * sizeof(u32)];
            p[CLIP_V] = uv[i * sizeof(u32) + 1];
        }
    }

    OT_TYPE *packets[CLIP_MAX_TRIANGLES];
    ProjectedVertex packet_points[CLIP_MAX_TRIANGLES][3];
    unsigned packet_count = 0;
    const unsigned stride = 1 + textured + gouraud;
    const unsigned length = 3 * stride + !gouraud;
    const size_t alignment = _Alignof(OT_TYPE);
    const size_t packet_bytes =
        (sizeof(OT_TYPE) + length * sizeof(u32) + alignment - 1) & ~(alignment - 1);
    for (unsigned half = 0; half < corners - 2; ++half) {
        ClipVertex points[CLIP_MAX_POINTS] = {transformed[0], transformed[1], transformed[2]};
        if (half) {
            points[0] = transformed[2];
            points[2] = transformed[3];
        }
        unsigned count = clip_triangle(points, planes);
        for (unsigned i = 1; i + 1 < count; ++i) {
            ClipVertex triangle[3] = {points[0], points[i], points[i + 1]};
            ProjectedVertex projected[3] = {
                clip_project(triangle[0]), clip_project(triangle[1]), clip_project(triangle[2])};
            if (!triangle_front_facing(projected)) {
                continue;
            }
            if (packet_count == CLIP_MAX_TRIANGLES || packet_count >= available / packet_bytes) {
                return 0;
            }
            OT_TYPE *packet = (OT_TYPE *)((u8 *)output + packet_count * packet_bytes);
            u32 *words = (u32 *)(packet + 1);
            for (unsigned j = 0; j < 3; ++j) {
                const double *p = triangle[j].value;
                const unsigned xy = 1 + j * stride;
                words[xy] = projected[j].xy;
                if (gouraud || j == 0) {
                    words[xy - 1] = (u32)(p[CLIP_R] + 0.5) |
                                    (u32)(p[CLIP_G] + 0.5) << 8 |
                                    (u32)(p[CLIP_B] + 0.5) << 16;
                }
                if (textured) {
                    // Preserve the original CLUT and tpage in the first two UV words.
                    u16 texture = 0;
                    memcpy(&texture, uv + j * sizeof(u32) + sizeof(u16), sizeof(texture));
                    words[xy + 1] = (u32)p[CLIP_U] | (u32)p[CLIP_V] << 8 | (u32)texture << 16;
                }
            }
            words[0] |= code << GPU_COMMAND_SHIFT;
            setlen(packet, length);
            memcpy(packet_points[packet_count], projected, sizeof(projected));
            packets[packet_count++] = packet;
        }
    }
    for (unsigned i = packet_count; i > 0; --i) {
        OT_TYPE *packet = packets[i - 1];
        tag_projected_packet(packet, *(const u32 *)(packet + 1), packet_points[i - 1], 3);
        addPrim(slot, packet);
    }
    return packet_count * packet_bytes;
}
