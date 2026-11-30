# Add projection metadata to the native GPU queue and vertices.
set(gte_path "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz/libgte.c")
set(queue_path "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz/libgpu.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${gte_path}" "${queue_path}")

file(READ "${gte_path}" projection_gte)
string(REPLACE "\r\n" "\n" projection_gte "${projection_gte}")
patch_psyz_renderer(projection_gte "if (dq_m < 0 || dq_m > 0x1000000)"
    "if (dq_m < 0 || (dq_m >> 12) > 0x1000)" "check depth-cue saturation after truncation")
patch_psyz_renderer(projection_gte "        int rv_x = (x), rv_y = (y), rv_z = (z);"
    [=[        const unsigned rv_prior_flags = (f);                                \
        (f) = 0;                                                              \
        int rv_x = (x), rv_y = (y), rv_z = (z);]=] "track flags for each projected vertex")
patch_psyz_renderer(projection_gte "SAT_FLAG(sy, sy, -0x400, 0x3FF, FLAG_SY2_SAT, f);"
    [=[SAT_FLAG(sy, sy, -0x400, 0x3FF, FLAG_SY2_SAT, f);                           \
        vanillabtn_capture_projection(sx, sy, sz, div, ir1, ir2,                   \
            !((f) & (FLAG_DIV_OVF | FLAG_SX2_SAT | FLAG_SY2_SAT |                  \
                     FLAG_IR1_SAT | FLAG_IR2_SAT | FLAG_SZ3_OTZ_SAT)));            \
        (f) |= rv_prior_flags;]=] "capture vertex precision and restore accumulated GTE flags")
file(CONFIGURE OUTPUT "${psyz_gpu_build}/libgte_projection.c"
    CONTENT "#include \"geometry_precision.h\"\n#line 1 \"psyz/src/psyz/libgte.c\"\n${projection_gte}"
    @ONLY)

file(READ "${queue_path}" projection_queue)
string(REPLACE "\r\n" "\n" projection_queue "${projection_queue}")
patch_psyz_renderer(projection_queue "static void GPU_Enqueue(u_long* packets) {" [=[
static void GPU_EnqueueDrawLoad(DR_LOAD* load, u32 words) {
    enum { HEADER_WORDS = 3, CACHE_WORDS = 1, COMMAND_WORDS = HEADER_WORDS + CACHE_WORDS };
    if (words <= COMMAND_WORDS || words > HEADER_WORDS + LEN(load->p)) {
        WARNF("invalid SetDrawLoad packet length");
        return;
    }
    const u32 origin = (u32)load->code[1];
    const u32 size = (u32)load->code[2];
    RECT rect = {
        .x = origin & (VRAM_W - 1),
        .y = (origin >> 16) & (VRAM_H - 1),
        .w = ((size - 1u) & (VRAM_W - 1)) + 1,
        .h = (((size >> 16) - 1u) & (VRAM_H - 1)) + 1,
    };
    const u32 pixels = (u32)rect.w * (u32)rect.h;
    if ((pixels + 1) / 2 != words - COMMAND_WORDS) {
        WARNF("SetDrawLoad payload length does not match its rectangle");
        return;
    }
    // The SDK payload is packed RGB555, even when the packet fields use 64-bit u_long.
    GPU_Flush();
    Draw_LoadImage(&rect, load->p);
}

static void GPU_Enqueue(u_long* packets) {]=] "native SetDrawLoad uploads")
patch_psyz_renderer_section(projection_queue
    "    while (1) {\n        if (queue_len + env->len > LEN(queue_buf)) {"
    "}\n\n// Weird fix due to addque2"
    [=[    while (1) {
        const u32 words = (u32)env->len;
        if (words > LEN(queue_buf)) {
            ERRORF("packet 0x%X long, likely corrupted", words);
            break;
        }
        if (queue_len + words > LEN(queue_buf)) {
            INFOF("GPU queue full, flushing");
            GPU_Flush();
        }
        const int code = words ? getcode(env) : 0;
        if (code == 0xA0) {
            GPU_EnqueueDrawLoad((DR_LOAD*)env, words);
        } else if (words && ((code >= 0x20 && code < 0x80) || code == 0x02)) {
            const u32* prim_data = (const u32*)env->code;
            for (u32 i = 0; i < words; ++i) {
                queue_buf[queue_len + i] = prim_data[i];
            }
            vanillabtn_queue_projection((const OT_TYPE*)env, queue_buf + queue_len, words);
            queue_len += (int)words;
        } else if (words) {
            memcpy(queue_buf + queue_len, env->code, words * sizeof(u_long));
            queue_len += (int)words;
        }
        if (isendprim(env)) {
            break;
        }
        env = (DR_ENV*)nextPrim(env);
    }
]=] "copy projection data before reusing the source packet")
file(CONFIGURE OUTPUT "${psyz_gpu_build}/libgpu_projection.c"
    CONTENT "#include \"geometry_precision.h\"\n#line 1 \"psyz/src/psyz/libgpu.c\"\n${projection_queue}"
    @ONLY)

get_target_property(projection_sources psyz SOURCES)
foreach(source IN ITEMS src/psyz/libgte.c src/psyz/libgpu.c)
    if(NOT source IN_LIST projection_sources)
        message(FATAL_ERROR "Could not replace PsyZ projection source ${source}.")
    endif()
endforeach()
list(REMOVE_ITEM projection_sources src/psyz/libgte.c src/psyz/libgpu.c)
set_property(TARGET psyz PROPERTY SOURCES "${projection_sources};${psyz_gpu_build}/libgte_projection.c;${psyz_gpu_build}/libgpu_projection.c")
target_sources(psyz PRIVATE "${CMAKE_CURRENT_LIST_DIR}/geometry_precision.c")
set_property(SOURCE "${psyz_gpu_build}/libgte_projection.c" "${psyz_gpu_build}/libgpu_projection.c"
    TARGET_DIRECTORY psyz APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_LIST_DIR}" "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz")
set_property(SOURCE "${psyz_gpu_build}/libgpu_projection.c" TARGET_DIRECTORY psyz
    PROPERTY COMPILE_DEFINITIONS Draw_PushPrim=vanillabtn_gpu_push_prim)

patch_psyz_renderer(gpu_draw "    unsigned int twin;"
    "    unsigned int twin;\n    u32 projection;" "native vertex projection field")
patch_psyz_renderer(gpu_draw "    v->x = s11(((short*)packet)[0]);"
    "    v->projection = (u32)(*packet >> 32);\n    v->x = s11(((short*)packet)[0]);"
    "decode projection from the copied polygon coordinate")
patch_psyz_renderer(gpu_draw "        v->v = ((u8*)packet)[1];"
    [=[        v->v = ((u8*)packet)[1];
        if (v->projection) {
            u16 fractional_uv = (u16)(*packet >> 32);
            v->u = (v->u << 8) | (fractional_uv & 255);
            v->v = (v->v << 8) | (fractional_uv >> 8);
        }]=] "keep fractional UVs on clipped model edges")
patch_psyz_renderer(gpu_source "#include \"vanillabtn_sdl3_common.h\""
    "#include \"vanillabtn_sdl3_common.h\"\n#include \"geometry_precision.h\"" "projection declarations")
patch_psyz_renderer(gpu_source "         .offset = offsetof(Vertex, twin)},"
    [=[         .offset = offsetof(Vertex, twin)},
        {.location = 4,
         .buffer_slot = 0,
         .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT,
         .offset = offsetof(Vertex, projection)},]=] "projection vertex attribute")
patch_psyz_renderer(gpu_source "        vertex_cur[0].x = (short)(x);"
    [=[        for (int i = 0; i < 4; ++i) {
            vertex_cur[i].projection = 0;
        }
        vertex_cur[0].x = (short)(x);]=] "clear projection for screen-space rectangles")

# Attach precise vertex data when each native TMD packet joins the ordering table.
function(vanillabtn_attach_model_projection)
    set(model_path "${PROJECT_SOURCE_DIR}/src/main/geometry/model.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${model_path}")
    file(READ "${model_path}" model_source)
    patch_psyz_renderer(model_source
        "#define LINK_MODEL_PRIM(ot, p, type, words) (setlen(p, words), addPrim(ot, p))"
        [=[_Static_assert(VANILLABTN_PROJECTION_RECORDS >= 2 * FRAME_PRIM_SIZE / sizeof(POLY_F3),
               "keep both native frames' model records");
#define LINK_MODEL_PRIM(ot, p, type, words) \
    (setlen(p, words), vanillabtn_tag_projected_model((OT_TYPE *)(p)), addPrim(ot, p))]=]
        "attach projection metadata to linked model packets")
    set(native_model "${psyz_gpu_build}/model_projection.c")
    file(CONFIGURE OUTPUT "${native_model}"
        CONTENT "#include \"geometry_precision.h\"
#define MODEL_FACE_CULLED(winding) (!vanillabtn_model_is_front_facing(winding))
#define VANILLABTN_MODEL_PROJECTION 1
enum { GTE_DIVIDE_OVERFLOW = 1 << 17 };
#define MODEL_RECOVER_NEAR(flags, fourth) \\
    do { \\
        if ((flags) & GTE_DIVIDE_OVERFLOW) { \\
            prim = model_recover_near_tmd(model_frame, prim, object, verts, source, fourth); \\
        } \\
    } while (0)
#line 1 \"src/main/geometry/model.c\"
${model_source}"
        @ONLY)
    get_target_property(model_sources vanillabtn SOURCES)
    if(NOT model_path IN_LIST model_sources)
        message(FATAL_ERROR "Could not replace the native model producer.")
    endif()
    list(REMOVE_ITEM model_sources "${model_path}")
    set_property(TARGET vanillabtn PROPERTY SOURCES "${model_sources};${native_model}")
endfunction()
