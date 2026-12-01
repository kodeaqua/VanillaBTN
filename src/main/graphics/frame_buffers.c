/* The frame records: linking primitives into the OT, the debug hook, and laying out
 * both frames' OTs and primitive buffers. */
#include <sys/types.h>
#include <libgte.h>
#include <libgpu.h>
#include "types.h"
#include "frame_buffers.h"
#include "main.h"

#ifdef __psyz
#include <string.h>
#include "overlay_regions.h"

/* The native entries would overlap the primitive buffers at the PS1 offsets. */
static OT_TYPE frame_main_ots[2][FRAME_OT_DEPTH];
enum { FRONT_LAYER_BITS = 6, BACK_LAYER_BITS = 4, BACKDROP_LAYER_BITS = 1 };
static OT_TYPE frame_layer_ots[2][(1 << FRONT_LAYER_BITS) + (1 << BACK_LAYER_BITS) +
                                 (1 << BACKDROP_LAYER_BITS)];

/* Widened packets need a work area separate from texture scratch space. */
#define FRAME_WORK_SCALE (sizeof(OT_TYPE) / sizeof(u32))
static _Alignas(OT_TYPE) u8 native_frame_work[2][FRAME_WIDE_WORK_BYTES * FRAME_WORK_SCALE];
/* Archive staging can run while an ordering table still refers to these packets. */
static _Alignas(OT_TYPE) u8 native_frame_prims[2][NATIVE_FRAME_PRIM_SIZE];
_Static_assert(sizeof(native_frame_work[0]) % _Alignof(OT_TYPE) == 0, "frame work alignment");
_Static_assert(NATIVE_FRAME_PRIM_SIZE % _Alignof(OT_TYPE) == 0, "frame primitive alignment");
_Static_assert(REGION_PRIM + 2 * FRAME_PRIM_SIZE <= FRAME_REGION_BYTES, "legacy staging fits");

void frame_buffers_set_work(s32 index, u32 bytes) {
    frame_records[index].workBase = native_frame_work[index];
    frame_records[index].workSize = bytes * FRAME_WORK_SCALE;
}

static void frame_layers_layout(FrameState *frame, OT_TYPE *entries) {
    static const s32 lengths[] = {FRONT_LAYER_BITS, BACK_LAYER_BITS, BACKDROP_LAYER_BITS};
    for (s32 layer = 0; layer < 3; layer++) {
        s32 length = lengths[layer];
        s32 count = 1 << length;
        frame->otTags[layer] = entries;
        frame->otTagCounts[layer] = count;
        frame->otLengths[layer] = length;
        frame->ots[layer] = (GsOT){
            .length = length,
            .org = (GsOT_TAG *)entries,
            .tag = (GsOT_TAG *)&entries[count - 1],
        };
        ClearOTagR(entries, count);
        entries += count;
    }
    frame->otTags[3] = 0;
    frame->otTagCounts[3] = 0;
    frame->otLengths[3] = 0;
    frame->ots[3] = (GsOT){0};
}
#else
/* An OT entry is a tag in its top byte and the next entry's address in the other 24 bits. */
#define OT_TAG_MASK 0xFF000000
#define OT_ADDRESS_MASK 0x00FFFFFF
#endif

/* Link a primitive into the ordering table at `index` and advance the primitive cursor. */
void *ot_insert_prim(s32 index, s32 advance) {
    FrameState *state;
#ifdef __psyz
    void *current;
#else
    u_long *current;
#endif
    OT_TYPE *entry;
    s32 limit;

    state = current_frame;
    debug_hook_run(0x80);
    limit = state->otDepth;
#ifdef __psyz
    if (index < 0) {
        index = 0;
    }
#endif
    if (index >= limit) {
        index = limit - 1;
    }
    entry = &state->ot[index];
#ifdef __psyz
    current = state->primCursor.bytes;
    addPrim(entry, current);
#else
    current = state->primCursor.tag;
    *current = (*current & OT_TAG_MASK) | (*entry & OT_ADDRESS_MASK);
    *entry = (u_long)current & OT_ADDRESS_MASK;
#endif
    state->primCursor.bytes += advance;
    return current;
}

void debug_hook_run(s32 unused0) {
    /* Empty hook. */
}

/* Lay out and clear both frame buffers' ordering tables and primitive buffers. */
void frame_buffers_layout(void) {
    s32 i;
#ifndef __psyz
    s32 j;
#endif
    FrameState *fb;
    u8 *region;

    region = region_base;
    for (i = 0; i < 2; i++) {
        fb = &frame_records[i];
        fb->otDepth = FRAME_OT_DEPTH;
        fb->otDepthBits = 11;
#ifdef __psyz
        fb->primSize = sizeof(native_frame_prims[i]);
        fb->primStart = native_frame_prims[i];
        fb->primBuffer = &region[i * FRAME_PRIM_SIZE + REGION_PRIM];
        fb->ot = frame_main_ots[i];
        frame_layers_layout(fb, frame_layer_ots[i]);
        ClearOTagR(fb->ot, FRAME_OT_DEPTH);
        memset(fb->primStart, 0, fb->primSize);
#else
        fb->primSize = FRAME_PRIM_SIZE;
        fb->ot = (OT_TYPE *)&region[i * 0x2000 + REGION_OT];
        fb->primStart = &region[i * FRAME_PRIM_SIZE + REGION_PRIM];
        ClearOTagR(fb->ot, FRAME_OT_DEPTH);
        for (j = 0; j < FRAME_PRIM_SIZE; j++) {
            fb->primStart[j] = 0;
        }
#endif
        fb->primCursor.bytes = fb->primStart;
    }
}
