# Compile PsyZ with the Windows renderer fixes without editing the checkout.
set(psyz_gpu_source "${psyz_platform}/sdl3_gpu.c")
set(psyz_gpu_draw "${psyz_platform}/sdl3_draw.h")
set(psyz_gpu_api "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/include/libgpu.h")
set(psyz_upstream_shader "${psyz_platform}/shaders/psx_frag_dxil.h")
set(psyz_gpu_build "${CMAKE_CURRENT_BINARY_DIR}/psyz-win-gpu")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${psyz_gpu_source}" "${psyz_gpu_draw}" "${psyz_gpu_api}"
    "${psyz_upstream_shader}")

# GP0 consumes the word immediately after the last F4 coordinate as a terminator.
file(READ "${psyz_gpu_api}" gpu_api)
string(REPLACE "\r\n" "\n" gpu_api "${gpu_api}")
patch_psyz_renderer(gpu_api "    u_long pad;\n} LINE_F4;" "    u32 pad;\n} LINE_F4;"
    "the 32-bit flat polyline terminator")
file(CONFIGURE OUTPUT "${psyz_gpu_build}/libgpu.h" CONTENT "${gpu_api}" @ONLY)
target_include_directories(psyz BEFORE PUBLIC "$<BUILD_INTERFACE:${psyz_gpu_build}>")

file(READ "${psyz_upstream_shader}" upstream_shader)
string(REPLACE "\r\n" "\n" upstream_shader "${upstream_shader}")
string(SHA256 upstream_shader_hash "${upstream_shader}")
if(NOT upstream_shader_hash STREQUAL "9b43a002d7268da9333226b2a78dad3ea856ac8350a3bace23b0134262eec1eb")
    message(FATAL_ERROR "The patched pixel shader requires the PsyZ 00fb42e Windows shader.")
endif()

foreach(stage IN ITEMS vert frag)
    foreach(format IN ITEMS dxil spv)
        set(blob "${CMAKE_CURRENT_LIST_DIR}/shaders/psx_${stage}.${format}")
        set(symbol "psx_${stage}_${format}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${blob}")
        file(READ "${blob}" shader_hex HEX)
        string(REGEX REPLACE "(..)" "0x\\1," shader_bytes "${shader_hex}")
        file(CONFIGURE OUTPUT "${psyz_gpu_build}/vanillabtn_${symbol}.h" CONTENT [=[
_Alignas(Uint32) static const unsigned char @symbol@[] = { @shader_bytes@ };
#define @symbol@_len (sizeof(@symbol@))
]=] @ONLY)
    endforeach()
endforeach()

# Texture reads only depend on the pending draws and canvases that they overlap.
patch_psyz_renderer_section(sdl3_common "static bool OverlapsDirtyCanvas("
    "static inline u_char To15BitChannel" "" "separate texture reads from dirty regions")
patch_psyz_renderer_section(sdl3_common "static bool PrimSamplesDirtyFb("
    "static double GetElapsedMicroseconds(" [=[typedef struct {
    SDL_Rect page, palette;
} TextureReads;

static TextureReads GetTextureReads(const u_long* packet, int words, bool polygon, bool gouraud,
                                    u16 cur_tpage) {
    const int page_word = gouraud ? 5 : 4;
    if (words <= (polygon ? page_word : 2)) {
        return (TextureReads){0};
    }
    const u16 clut = (u16)(packet[2] >> 16);
    const u16 tpage = polygon ? (u16)(packet[page_word] >> 16) : cur_tpage;
    const int format = MIN((tpage >> 7) & 3, 2);
    return (TextureReads){
        .page = {(tpage & 15) * 64, ((tpage >> 4) & 1) * 256, 64 << format, 256},
        .palette = format < 2
                       ? (SDL_Rect){(clut & 63) * 16, (clut >> 6) & 511, format ? 256 : 16, 1}
                       : (SDL_Rect){0},
    };
}

static bool WrappedTextureRectIntersects(SDL_Rect source, const SDL_Rect* written) {
    if (SDL_HasRectIntersection(&source, written)) {
        return true;
    }
    source.x -= VRAM_W;
    return source.x + source.w > 0 && SDL_HasRectIntersection(&source, written);
}

static bool TextureReadsIntersect(const TextureReads* reads, SDL_Rect written) {
    return written.w > 0 && written.h > 0 &&
           (WrappedTextureRectIntersects(reads->page, &written) ||
            WrappedTextureRectIntersects(reads->palette, &written));
}

]=] "identify wrapped texture read regions")

# Raw textured polygons copy RGB555 texels without shading or dithering.
patch_psyz_renderer(sdl3_common "(isGouraud || (isTextured && isShadeTex))"
    "(isTextured ? isShadeTex : isGouraud)" "raw texture dithering")
file(CONFIGURE OUTPUT "${psyz_gpu_build}/vanillabtn_sdl3_common.h"
    CONTENT "#line 1 \"psyz/src/platform/sdl3_common.h\"\n${sdl3_common}" @ONLY)

file(READ "${psyz_gpu_source}" gpu_source)
string(REPLACE "\r\n" "\n" gpu_source "${gpu_source}")
patch_psyz_renderer_section(gpu_source
    "#if defined(_WIN32)\n#include \"shaders/psx_vert_dxil.h\""
    "typedef struct {\n    int x, y;"
    [=[#include "vanillabtn_psx_vert_dxil.h"
#include "vanillabtn_psx_frag_dxil.h"
#include "shaders/clear_vert_dxil.h"
#include "shaders/clear_frag_dxil.h"
#include "vanillabtn_psx_vert_spv.h"
#include "vanillabtn_psx_frag_spv.h"
#include "shaders/clear_vert_spv.h"
#include "shaders/clear_frag_spv.h"

static SDL_GPUShaderFormat shader_format;
#define SHADER_BYTES(name) \
    (shader_format == SDL_GPU_SHADERFORMAT_SPIRV ? name##_spv : name##_dxil), \
    (shader_format == SDL_GPU_SHADERFORMAT_SPIRV ? name##_spv_len : name##_dxil_len)

]=] "native D3D12 and Vulkan shaders")
patch_psyz_renderer_section(gpu_source
    "#if defined(_WIN32)\n        .format = SDL_GPU_SHADERFORMAT_DXIL,"
    "        .stage = stage,"
    [=[        .format = shader_format,
        .entrypoint = "main",
]=] "runtime shader format")
patch_psyz_renderer_section(gpu_source "    device = SDL_CreateGPUDevice("
    "    if (!device) {\n        ERRORF(\"SDL_CreateGPUDevice:"
    [=[    if (!SDL_GetHint(SDL_HINT_GPU_DRIVER)) {
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, false, NULL);
    }
    if (!device) {
        device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_SPIRV,
                                     false, NULL);
    }
]=] "prefer D3D12 and allow Vulkan on Windows")
patch_psyz_renderer(gpu_source
    "    INFOF(\"SDL_GPU with driver %s\", SDL_GetGPUDeviceDriver(device));"
    [=[    shader_format = SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_SPIRV
                        ? SDL_GPU_SHADERFORMAT_SPIRV
                        : SDL_GPU_SHADERFORMAT_DXIL;
    INFOF("SDL_GPU with driver %s", SDL_GetGPUDeviceDriver(device));]=]
    "choose the shader format supported by the selected device")
patch_psyz_renderer(gpu_source "#include \"sdl3_common.h\""
    "#include \"vanillabtn_sdl3_common.h\"" "the common header include")

# Resolve line positions and colors on the PS1 pixel grid before GPU submission.
patch_psyz_renderer(gpu_source "int Draw_PushPrim(u_long* packets, int max_len) {"
    "#include \"psyz_gpu_line.h\"\n\nint Draw_PushPrim(u_long* packets, int max_len) {"
    "PS1 line helpers")
patch_psyz_renderer(gpu_source "    bool isLine = (code & 0x40) && !(code & 0x20);"
    [=[    if ((code & 0x60) == 0x40) {
        return PushPsxLine(packets, max_len, code);
    }]=] "PS1 line commands")
patch_psyz_renderer(gpu_source "bool isShadeTex = !((code & 1) && isTextured && !isLine);"
    "bool isShadeTex = !((code & 1) && isTextured);" "texture shading after line dispatch")
patch_psyz_renderer_section(gpu_source "    } else if (isLine) {" "    } else if (isTile) {"
    "" "quad approximation for lines")

# Polygon TPage updates the page, blend mode and depth without changing dither.
set(polygon_tpage [=[                tpage = cur_tpage | TPAGE_NOTEXTURE;
            }
            tpage |= TPAGE_POLYGON;]=])
set(polygon_tpage_latch [=[                tpage = cur_tpage | TPAGE_NOTEXTURE;
            } else {
                enum { TPAGE_RENDER_MASK = 0x1ff };
                tpage &= TPAGE_RENDER_MASK;
                cur_tpage = tpage;
            }
            tpage |= TPAGE_POLYGON;]=])
patch_psyz_renderer(gpu_source "${polygon_tpage}" "${polygon_tpage_latch}"
    "polygon texture page state")

# A VRAM fill must execute after the primitives already queued before it.
set(clear_image [=[    r = To15BitChannel(r);
    g = To15BitChannel(g);
    b = To15BitChannel(b);]=])
patch_psyz_renderer(gpu_source "${clear_image}" "    Draw_FlushBuffer();\n${clear_image}"
    "VRAM fill order")

patch_psyz_renderer_section(gpu_source "static void UpdateScissor() {"
    "unsigned Psyz_VideoGetInternalResolution(void)"
    [=[static void UpdateScissor(void) {
    if (!sdl3_window || !InitPlatform()) {
        return;
    }
    Draw_FlushBuffer();
    scissor_rect = (SDL_Rect){
        draw_area_start.x, draw_area_start.y,
        SDL_max(0, draw_area_end.x - draw_area_start.x + 1),
        SDL_max(0, draw_area_end.y - draw_area_start.y + 1),
    };
}

]=] "inclusive draw area and empty rectangles")
patch_psyz_renderer(gpu_source [=[    draw_area_start.x = x;
    draw_area_start.y = y;
}]=] [=[    draw_area_start.x = x;
    draw_area_start.y = y;
    UpdateScissor();
}]=] "apply either draw area register before the next primitive")
patch_psyz_renderer(gpu_source "    x = x % VRAM_W;\n    y = y % VRAM_H;\n"
    "" "preserve signed draw offsets")
patch_psyz_renderer(gpu_source [=[void Draw_FlushBuffer(void) {
    if (n_vertices == 0) {
        return;
    }]=] [=[void Draw_FlushBuffer(void) {
    if (n_vertices == 0) {
        return;
    }
    if (scissor_rect.w == 0 || scissor_rect.h == 0) {
        Draw_ResetBuffer();
        return;
    }]=] "discard draws within an empty draw area")

# The fragment shader writes the final RGB555 color with fixed-function blending disabled.
file(READ "${psyz_gpu_draw}" gpu_draw)
string(REPLACE "\r\n" "\n" gpu_draw "${gpu_draw}")
patch_psyz_renderer_section(gpu_draw "static inline bool is_subtract_abr(" "void Draw_SetTexpageMode("
    "" "obsolete subtract grouping")
patch_psyz_renderer_section(gpu_draw "void Draw_SetTexpageMode(ParamDrawTexpageMode* p) {"
    "void Draw_SetTextureWindow("
    [=[enum { SPRITE_FLIP_X = 0x1000, SPRITE_FLIP_Y = 0x2000 };
static u16 sprite_flip_flags;

static int FlippedSpriteUvOrigin(int uv, int extent) {
    enum { UV_PERIOD = 256 };
    /* Keep both vertex UVs unsigned and compensate for the sprite's half-pixel shift. */
    return uv + 1 + ((extent + UV_PERIOD - 1) / UV_PERIOD) * UV_PERIOD;
}

void Draw_SetTexpageMode(ParamDrawTexpageMode* p) {
    unsigned short mode = *(u_short*)p;
    SetDither((mode & 0x200) ? 1 : 0);
    cur_tpage = mode & 0x1ff;
    sprite_flip_flags = mode & (SPRITE_FLIP_X | SPRITE_FLIP_Y);
    if (p->tex_y_extra_vram) {
        DEBUGF("tex_y_extra_vram not implemented");
    }
}
]=] "sprite flip draw mode")
patch_psyz_renderer(gpu_source [=[        if (isTextured) {
            vertex_cur[0].u = tu;
            vertex_cur[0].v = tv;
            vertex_cur[1].u = tu + w;
            vertex_cur[1].v = tv;
            vertex_cur[2].u = tu;
            vertex_cur[2].v = tv + h;
            vertex_cur[3].u = tu + w;
            vertex_cur[3].v = tv + h;
        }]=] [=[        if (isTextured) {
            const bool flip_x = (sprite_flip_flags & SPRITE_FLIP_X) != 0;
            const bool flip_y = (sprite_flip_flags & SPRITE_FLIP_Y) != 0;
            if (flip_x) {
                tu = FlippedSpriteUvOrigin(tu | 1, w);
            }
            if (flip_y) {
                tv = FlippedSpriteUvOrigin(tv, h);
            }
            const int u_end = tu + (flip_x ? -w : w);
            const int v_end = tv + (flip_y ? -h : h);
            vertex_cur[0].u = tu;
            vertex_cur[0].v = tv;
            vertex_cur[1].u = u_end;
            vertex_cur[1].v = tv;
            vertex_cur[2].u = tu;
            vertex_cur[2].v = v_end;
            vertex_cur[3].u = u_end;
            vertex_cur[3].v = v_end;
        }]=] "sprite flip texture coordinates")
patch_psyz_renderer(gpu_draw [=[void Draw_SetMask(int bit0, int bit1) {
    if (bit0 || bit1) {
        NOT_IMPLEMENTED;
    }
}]=] [=[enum { VRAM_MASK_SET = 1, VRAM_MASK_CHECK = 2 };
static Uint32 vram_mask_flags;

void Draw_SetMask(int bit0, int bit1) {
    const Uint32 flags = (bit0 ? VRAM_MASK_SET : 0) | (bit1 ? VRAM_MASK_CHECK : 0);
    if (flags != vram_mask_flags) {
        Draw_FlushBuffer();
        vram_mask_flags = flags;
    }
}]=] "packet-ordered VRAM mask flags")
include(psyz_projection.cmake)
patch_psyz_renderer(gpu_draw "static void Draw_EnqueueBuffer(int vertices, int indices) {"
    [=[static int batch_min_x, batch_min_y, batch_max_x, batch_max_y;

static void Draw_EnqueueBuffer(int vertices, int indices) {
    if (n_vertices == 0) {
        batch_min_x = batch_max_x = vertex_cur[0].x;
        batch_min_y = batch_max_y = vertex_cur[0].y;
    }
    for (int i = 0; i < vertices; ++i) {
        batch_min_x = SDL_min(batch_min_x, vertex_cur[i].x);
        batch_min_y = SDL_min(batch_min_y, vertex_cur[i].y);
        batch_max_x = SDL_max(batch_max_x, vertex_cur[i].x);
        batch_max_y = SDL_max(batch_max_y, vertex_cur[i].y);
    }]=] "track the bounds of queued geometry")
file(CONFIGURE OUTPUT "${psyz_gpu_build}/vanillabtn_sdl3_draw.h"
    CONTENT "#line 1 \"psyz/src/platform/sdl3_draw.h\"\n${gpu_draw}" @ONLY)
patch_psyz_renderer(gpu_source "#include \"sdl3_draw.h\""
    "#include \"vanillabtn_sdl3_draw.h\"" "the draw header include")
patch_psyz_renderer(gpu_source [=[static void Blit(SDL_GPUTexture* src, SDL_Rect s, SDL_GPUTexture* dst,
                 SDL_Rect d, bool clear) {
    SDL_GPUCommandBuffer* cmd = AcquireCmd();
    if (!cmd || s.w <= 0 || s.h <= 0 || d.w <= 0 || d.h <= 0) {
        return;
    }]=] [=[static void CopyTextureRegion(SDL_GPUCopyPass* pass, SDL_GPUTexture* source,
                              SDL_GPUTexture* destination, SDL_Rect area, SDL_Point origin);

static void Blit(SDL_GPUTexture* src, SDL_Rect s, SDL_GPUTexture* dst,
                 SDL_Rect d, bool present) {
    SDL_GPUCommandBuffer* cmd = AcquireCmd();
    if (!cmd || s.w <= 0 || s.h <= 0 || d.w <= 0 || d.h <= 0) {
        return;
    }
    /* Internal VRAM and canvas surfaces share the same RGBA8 format. */
    if (!present && s.w == d.w && s.h == d.h) {
        SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
        CopyTextureRegion(pass, src, dst, s, (SDL_Point){d.x, d.y});
        SDL_EndGPUCopyPass(pass);
        return;
    }]=] "copy matching internal texture regions directly")
patch_psyz_renderer(gpu_source ".load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,"
    ".load_op = present ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD," "clear the presentation target")
patch_psyz_renderer_section(gpu_source "static SDL_Rect PendingBatchRect(void) {"
    "// makes VRAM up to date for readers outside of the draw path"
    [=[static SDL_Rect PendingBatchRect(void) {
    if (n_vertices == 0) {
        return (SDL_Rect){0};
    }
    if (draw_grid_source_width != draw_grid_target_width) {
        return scissor_rect;
    }
    /* Pad the integer extent for fractional vertices and the polygon center shift. */
    enum { PIXEL_MARGIN = 1 };
    SDL_Rect bounds = {batch_min_x + draw_offset.x - PIXEL_MARGIN,
                       batch_min_y + draw_offset.y - PIXEL_MARGIN,
                       batch_max_x - batch_min_x + 1 + 2 * PIXEL_MARGIN,
                       batch_max_y - batch_min_y + 1 + 2 * PIXEL_MARGIN};
    return SDL_GetRectIntersection(&bounds, &scissor_rect, &bounds) ? bounds : (SDL_Rect){0};
}

]=] "test framebuffer dependencies against the pending draw bounds")
patch_psyz_renderer(gpu_source [=[    if (isTextured && PrimSamplesDirtyFb(packets, max_len, isPoly, isGouraud,
                                         cur_tpage, PendingBatchRect())) {
        Draw_FlushBuffer();
        SyncDirtyCanvases(NULL);
    }]=] [=[    if (isTextured) {
        const TextureReads reads =
            GetTextureReads(packets, max_len, isPoly, isGouraud, cur_tpage);
        if (TextureReadsIntersect(&reads, PendingBatchRect())) {
            Draw_FlushBuffer();
        }
        /* Earlier draws already synchronized the textures and palettes they sample. */
        for (int i = 0; i < fb_origin_count; ++i) {
            if (TextureReadsIntersect(&reads, canvas_dirty[i])) {
                SyncCanvasToVram(i);
            }
        }
    }]=] "publish only the framebuffers sampled by the next draw")
patch_psyz_renderer(gpu_source [=[static void SyncScaledVramToNative(void) {
    if (internal_res <= 1 || !scaled_vram_render) {
        return;
    }
    int x0 = CLAMP(draw_area_start.x, 0, VRAM_W);
    int y0 = CLAMP(draw_area_start.y, 0, VRAM_H);
    int x1 = CLAMP(draw_area_end.x + 1, 0, VRAM_W);
    int y1 = CLAMP(draw_area_end.y + 1, 0, VRAM_H);]=]
    [=[static void SyncScaledVramToNative(SDL_Rect area) {
    if (internal_res <= 1 || !scaled_vram_render) {
        return;
    }
    int x0 = CLAMP(area.x, 0, VRAM_W);
    int y0 = CLAMP(area.y, 0, VRAM_H);
    int x1 = CLAMP(area.x + area.w, 0, VRAM_W);
    int y1 = CLAMP(area.y + area.h, 0, VRAM_H);]=] "sync the area written by the scaled batch")
patch_psyz_renderer(gpu_source "static SDL_GPUGraphicsPipeline* pipe_tri[BLEND_COUNT];"
    [=[static SDL_GPUGraphicsPipeline* pipe_tri;
static SDL_GPUTexture* blend_background;
static PsyzSize blend_background_size;]=] "blend resources")
patch_psyz_renderer(gpu_source "SDL_GPUShader* vs, SDL_GPUShader* fs, BlendMode mode) {"
    "SDL_GPUShader* vs, SDL_GPUShader* fs) {" "the triangle pipeline signature")
patch_psyz_renderer_section(gpu_source "    // the shader outputs alpha 0 on B-F texels"
    "    const SDL_GPUColorTargetDescription target = {" "" "fixed-function blend states")
patch_psyz_renderer(gpu_source "        .blend_state = blend[mode],\n" "" "the triangle blend state")
patch_psyz_renderer(gpu_source "psx_frag, psx_frag_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);"
    "psx_frag, psx_frag_len, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);" "background and mask inputs")
foreach(shader IN ITEMS psx_vert psx_frag clear_vert clear_frag)
    patch_psyz_renderer(gpu_source "${shader}, ${shader}_len,"
        "SHADER_BYTES(${shader})," "${shader} bytecode selection")
endforeach()
patch_psyz_renderer(gpu_source "void Draw_Reset() { NOT_IMPLEMENTED; }"
    [=[void Draw_Reset() {
    Draw_SetMask(0, 0);
    sprite_flip_flags = 0;
    NOT_IMPLEMENTED;
}]=] "draw state reset")
patch_psyz_renderer(gpu_source "void ResetPlatform(void) {\n    cur_tpage = 0;"
    [=[void ResetPlatform(void) {
    vram_mask_flags = 0;
    sprite_flip_flags = 0;
    cur_tpage = 0;]=] "device draw state reset")
patch_psyz_renderer_section(gpu_source "        for (int i = 0; i < BLEND_COUNT; i++) {"
    "        pipe_clear = CreateClearPipeline" "        pipe_tri = CreatePsxPipeline(psx_vs, psx_fs);\n"
    "the triangle pipeline allocation")
patch_psyz_renderer(gpu_source [=[    for (int i = 0; i < BLEND_COUNT; i++) {
        shaders_ok = shaders_ok && pipe_tri[i];
    }
    return shaders_ok && pipe_clear;]=] "    return shaders_ok && pipe_tri && pipe_clear;"
    "the triangle pipeline initialization check")
patch_psyz_renderer(gpu_source [=[        for (int i = 0; i < BLEND_COUNT; i++) {
            if (pipe_tri[i]) {
                SDL_ReleaseGPUGraphicsPipeline(device, pipe_tri[i]);
                pipe_tri[i] = NULL;
            }
        }]=] [=[        if (pipe_tri) {
            SDL_ReleaseGPUGraphicsPipeline(device, pipe_tri);
            pipe_tri = NULL;
        }
        if (blend_background) {
            SDL_ReleaseGPUTexture(device, blend_background);
            blend_background = NULL;
        }]=] "triangle and background resource cleanup")

# Append uploads to unused ranges so SDL only cycles when the buffer fills.
patch_psyz_renderer(gpu_source "#define READBACK_ALIGN 512 // D3D12 texture copy placement alignment"
    [=[#define TEXTURE_TRANSFER_ALIGN 512u // D3D12 texture copy placement alignment
static Uint32 tex_upload_offset;
static Uint32 tex_upload_used;

static u8* MapTextureUpload(Uint32 bytes) {
    if (bytes > VRAM_BYTES) {
        return NULL;
    }
    const bool cycle = bytes > VRAM_BYTES - tex_upload_used;
    const Uint32 offset = cycle ? 0 : tex_upload_used;
    u8* map = SDL_MapGPUTransferBuffer(device, tex_upload_transfer, cycle);
    if (!map) {
        return NULL;
    }
    tex_upload_offset = offset;
    tex_upload_used =
        (offset + bytes + TEXTURE_TRANSFER_ALIGN - 1) & ~(TEXTURE_TRANSFER_ALIGN - 1);
    return map + offset;
}]=] "texture upload suballocation")
patch_psyz_renderer(gpu_source
    "(readback_used + bytes + READBACK_ALIGN - 1) & ~(READBACK_ALIGN - 1);"
    "(readback_used + bytes + TEXTURE_TRANSFER_ALIGN - 1) & ~(TEXTURE_TRANSFER_ALIGN - 1);"
    "shared texture transfer alignment")
patch_psyz_renderer(gpu_source ".offset = (Uint32)((sy * pitch + sx) * 4),"
    ".offset = tex_upload_offset + (Uint32)((sy * pitch + sx) * 4)," "VRAM upload offset")
patch_psyz_renderer(gpu_source
    "    u8* map = SDL_MapGPUTransferBuffer(device, tex_upload_transfer, true);"
    "    u8* map = MapTextureUpload((Uint32)rect->w * (Uint32)rect->h * 4);"
    "VRAM upload buffer range")
patch_psyz_renderer(gpu_source "? SDL_MapGPUTransferBuffer(device, tex_upload_transfer, true)"
    "? MapTextureUpload((Uint32)display_size.x * (Uint32)display_size.y * 4)" "RGB24 upload buffer")
patch_psyz_renderer(gpu_source ".transfer_buffer = tex_upload_transfer};"
    ".transfer_buffer = tex_upload_transfer, .offset = tex_upload_offset};" "RGB24 upload offset")
patch_psyz_renderer(gpu_source "            tex_upload_transfer = NULL;"
    "            tex_upload_transfer = NULL;\n            tex_upload_used = 0;"
    "texture upload buffer reset")

# Keep disjoint writes separate so texture sampling copies the touched regions.
patch_psyz_renderer(gpu_source "static SDL_Rect vram_dirty = {0, 0, 0, 0};"
    [=[enum { VRAM_DIRTY_REGION_LIMIT = 8 };
static SDL_Rect vram_dirty_regions[VRAM_DIRTY_REGION_LIMIT];
static unsigned vram_dirty_count;]=] "bounded VRAM dirty regions")
patch_psyz_renderer_section(gpu_source "    if (vram_dirty.w <= 0 || vram_dirty.h <= 0) {"
    "// mirror a native VRAM region into the scaled render target"
    [=[    r = (SDL_Rect){x0, y0, x1 - x0, y1 - y0};
    unsigned i = 0;
    while (i < vram_dirty_count) {
        if (!SDL_HasRectIntersection(&r, &vram_dirty_regions[i])) {
            ++i;
            continue;
        }
        SDL_GetRectUnion(&r, &vram_dirty_regions[i], &r);
        vram_dirty_regions[i] = vram_dirty_regions[--vram_dirty_count];
        i = 0;
    }
    if (vram_dirty_count == VRAM_DIRTY_REGION_LIMIT) {
        // Collapse a burst to one bound when the fixed list fills.
        for (i = 0; i < vram_dirty_count; ++i) {
            SDL_GetRectUnion(&r, &vram_dirty_regions[i], &r);
        }
        vram_dirty_count = 0;
    }
    vram_dirty_regions[vram_dirty_count++] = r;
}

static void ResetVramDirty(void) { vram_dirty_count = 0; }

]=] "merge overlapping VRAM writes")
patch_psyz_renderer(gpu_source "            vram_sample = NULL;"
    "            vram_sample = NULL;\n            ResetVramDirty();"
    "discard pending sample regions when releasing VRAM")

# Masked transfers keep the direct copy paths when both GP0(E6) flags are clear.
patch_psyz_renderer(gpu_source "// places the image in tex_upload_transfer on the canvas, past the VRAM edges"
    "#include \"psyz_gpu_blend.h\"\n\n// places the image in tex_upload_transfer on the canvas, past the VRAM edges"
    "shared GPU draw and transfer helpers")
patch_psyz_renderer(gpu_source [=[    if (canvas_res == 1) {
        UploadImage(canvas_tex[fb_index], dst.x, dst.y, rect->w, dst.x - img.x,]=]
    [=[    if (vram_mask_flags) {
        UploadMaskedImage(canvas_tex[fb_index], canvas_size, dst, (int)canvas_res, rect->w,
                          dst.x - img.x, dst.y - img.y);
        return;
    }
    if (canvas_res == 1) {
        UploadImage(canvas_tex[fb_index], dst.x, dst.y, rect->w, dst.x - img.x,]=]
    "masked canvas uploads")
patch_psyz_renderer(gpu_source [=[    UploadImage(vram_render, part.x, part.y, rect->w, part.x - rect->x,
                part.y - rect->y, part.w, part.h);]=] [=[    const SDL_Point offset = {part.x - rect->x, part.y - rect->y};
    if (!UploadVramRegion(part, rect->w, offset)) {
        return;
    }]=] "masked VRAM uploads")
patch_psyz_renderer(gpu_source [=[    SDL_Rect clamped;
    if (!layout.native) {
        LeaveNative();
        if (!SDL_GetRectIntersection(&area, &vram, &clamped) ||
            !SDL_RectsEqual(&area, &clamped)) {]=] [=[    SDL_Rect clamped;
    const bool wrapped = ValidVramTransfer(area) &&
                         (area.x + area.w > VRAM_W || area.y + area.h > VRAM_H);
    if (!wrapped && layout.native && (vram_mask_flags & VRAM_MASK_CHECK)) {
        SyncDirtyCanvases(&area);
    }
    if (!layout.native) {
        LeaveNative();
        if (!wrapped && (!SDL_GetRectIntersection(&area, &vram, &clamped) ||
                         !SDL_RectsEqual(&area, &clamped))) {]=] "detect wrapped uploads")
patch_psyz_renderer(gpu_source "    // an image touching the framebuffer being drawn only writes VRAM inside"
    [=[    if (wrapped) {
        UploadWrappedVram(&layout, area);
        return;
    }

    // an image touching the framebuffer being drawn only writes VRAM inside]=]
    "wrapped physical uploads")

patch_psyz_renderer(gpu_source [=[    if (rect->x < 0 || rect->y < 0 || rect->w < 0 || rect->h < 0 ||
        rect->x + rect->w > VRAM_W || rect->y + rect->h > VRAM_H) {]=]
    [=[    const SDL_Rect area = {rect->x, rect->y, rect->w, rect->h};
    if (!ValidVramTransfer(area)) {]=] "validate wrapped downloads")
patch_psyz_renderer(gpu_source [=[    SyncDirtyCanvases(&(SDL_Rect){rect->x, rect->y, rect->w, rect->h});
    SDL_GPUCommandBuffer* cmd = AcquireCmd();]=] [=[    VramPart parts[MAX_VRAM_PARTS];
    const int count = SplitVramRect(area, parts);
    for (int i = 0; i < count; ++i) {
        SyncDirtyCanvases(&parts[i].area);
    }
    SDL_GPUCommandBuffer* cmd = AcquireCmd();]=] "flush each wrapped download area")
patch_psyz_renderer(gpu_source [=[    const SDL_GPUTextureRegion region = {
        .texture = vram_render,
        .x = (Uint32)rect->x,
        .y = (Uint32)rect->y,
        .w = (Uint32)rect->w,]=] [=[    SDL_GPUTexture* texture = vram_render;
    SDL_Rect read = parts[0].area;
    if (count > 1) {
        read = StageVramParts(copy, parts, count, area);
        texture = vram_sample;
    }
    const SDL_GPUTextureRegion region = {
        .texture = texture,
        .x = (Uint32)read.x,
        .y = (Uint32)read.y,
        .w = (Uint32)rect->w,]=] "pack wrapped downloads in row order")

patch_psyz_renderer_section(gpu_source
    "void Draw_MoveImage(PS1_RECT* rect, unsigned int x, unsigned int y) {"
    "void Draw_ResetBuffer(void) {"
    [=[void Draw_MoveImage(PS1_RECT* rect, unsigned int x, unsigned int y) {
    SDL_Rect source = {rect->x, rect->y, rect->w, rect->h};
    const int dst_x = CLAMP((int)x, 0, VRAM_W - 1);
    const int dst_y = CLAMP((int)y, 0, VRAM_H - 1);
    if (!ValidVramTransfer(source) || x >= VRAM_W || y >= VRAM_H) {
        source.x = CLAMP(source.x, 0, VRAM_W - 1);
        source.y = CLAMP(source.y, 0, VRAM_H - 1);
        source.w = CLAMP(source.w, 0, SDL_min(VRAM_W - source.x, VRAM_W - dst_x));
        source.h = CLAMP(source.h, 0, SDL_min(VRAM_H - source.y, VRAM_H - dst_y));
        if (source.w <= 0 || source.h <= 0) {
            return;
        }
        WARNF("clamping invalid VRAM copy at (%d,%d %dx%d)", rect->x, rect->y, rect->w, rect->h);
    }
    MoveVramRegion((SDL_Rect){dst_x, dst_y, source.w, source.h}, source);
}

]=] "wrapped and overlapping VRAM copies")

# Keep small mesh uploads in unused ranges of the current backing buffers.
patch_psyz_renderer(gpu_source "static SDL_GPUBuffer* clear_vbuf = NULL;"
    [=[typedef struct {
    Uint32 vertices, indices;
} MeshOffsets;
static MeshOffsets mesh_used;

static bool UploadMesh(SDL_GPUCommandBuffer* cmd, const Vertex* vertices, Uint32 n_vertices,
                       const u16* indices, Uint32 n_indices, bool sync_vram_sample,
                       MeshOffsets* offsets);]=] "shared mesh buffer offsets")
patch_psyz_renderer_section(gpu_source "    const SDL_GPUBufferCreateInfo clear_vbuf_info = {"
    "        ERRORF(\"SDL_CreateGPUBuffer: %s\", SDL_GetError());"
    "    if (!vbuf || !ibuf) {\n" "reuse the vertex buffer for clears")
patch_psyz_renderer_section(gpu_source
    "    Vertex* map = SDL_MapGPUTransferBuffer(device, vtx_transfer, true);"
    "    const SDL_GPUColorTargetInfo target_info = {"
    [=[    MeshOffsets offsets;
    if (!UploadMesh(cmd, quad, SDL_arraysize(quad), NULL, 0, false, &offsets)) {
        return;
    }

]=] "clear mesh upload")
patch_psyz_renderer(gpu_source "    const SDL_GPUBufferBinding vb = {.buffer = clear_vbuf};"
    "    const SDL_GPUBufferBinding vb = {.buffer = vbuf, .offset = offsets.vertices};"
    "clear vertex range")
patch_psyz_renderer_section(gpu_source "        if (clear_vbuf) {"
    "        if (vtx_transfer) {" "" "obsolete clear buffer")
patch_psyz_renderer(gpu_source "            vtx_transfer = NULL;"
    "            vtx_transfer = NULL;\n            mesh_used = (MeshOffsets){0};"
    "reset mesh offsets when releasing the buffers")

patch_psyz_renderer_section(gpu_source
    "    u8* map = SDL_MapGPUTransferBuffer(device, vtx_transfer, true);"
    "    const SDL_GPUColorTargetInfo target = {\n        .texture = fb_index >= 0"
    [=[    MeshOffsets offsets;
    if (!UploadMesh(cmd, vertex_buf, n_vertices, index_buf, n_indices, batch_has_texture,
                    &offsets)) {
        return;
    }

]=] "shared triangle uploads")

set(triangle_runs [=[    const float grid_scale_x = GetDrawGridXScale();
    const float render_scale = (float)internal_res;
    const PsyzSize target_size =
        fb_index >= 0 ? canvas_size : (PsyzSize){VRAM_W, VRAM_H};
    const PsyzSize scaled_size = {target_size.w * (int)internal_res,
                                  target_size.h * (int)internal_res};
    const SDL_Rect target_rect = {0, 0, scaled_size.w, scaled_size.h};
    const SDL_GPUViewport viewport = {
        .x = (float)offset.x * render_scale * (1.0f - grid_scale_x),
        .w = (float)scaled_size.w * grid_scale_x,
        .h = (float)scaled_size.h,
        .max_depth = 1.0f,
    };
    SDL_Rect clip = ScaleRect(fb_index >= 0 ? canvas_rect : scissor_rect, (int)internal_res);
    const float offset_ubo[6] = {
        (float)offset.x, (float)offset.y,
        0.5f / (render_scale * grid_scale_x), 0.5f / render_scale,
        (float)target_size.w, (float)target_size.h,
    };
    const FbOrigin shift = fb_index >= 0 ? canvas_shift[fb_index] : (FbOrigin){0};
    if (!SDL_GetRectIntersection(&clip, &target_rect, &clip) ||
        !RenderTriangleRuns(cmd, &target, &viewport, &clip, offset_ubo, scaled_size, shift, offsets)) {
        Draw_ResetBuffer();
        return;
    }
]=])
patch_psyz_renderer_section(gpu_source
    "    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);\n    const float grid_scale_x"
    "    if (fb_index >= 0) {\n        InvalidateCanvas(&layout, fb_index, scissor_rect);"
    "${triangle_runs}" "ordered triangle runs")
patch_psyz_renderer(gpu_source [=[    if (fb_index >= 0) {
        InvalidateCanvas(&layout, fb_index, scissor_rect);
    } else {
        if (internal_res <= 1) {
            MarkVramDirty(scissor_rect);
        }
        SyncScaledVramToNative();
    }]=] [=[    const SDL_Rect written = PendingBatchRect();
    if (fb_index >= 0) {
        InvalidateCanvas(&layout, fb_index, written);
    } else if (internal_res <= 1) {
        MarkVramDirty(written);
    } else {
        SyncScaledVramToNative(written);
    }]=] "dirty only the pixels the batch could write")

file(CONFIGURE OUTPUT "${psyz_gpu_build}/sdl3_gpu.c"
    CONTENT "#line 1 \"psyz/src/platform/sdl3_gpu.c\"\n${gpu_source}\n#include \"psyz_sdl3_rumble.inc\"\n" @ONLY)

get_target_property(psyz_sources psyz SOURCES)
if(NOT "src/platform/sdl3_gpu.c" IN_LIST psyz_sources)
    message(FATAL_ERROR "Could not replace the PsyZ Windows renderer source.")
endif()
list(REMOVE_ITEM psyz_sources "src/platform/sdl3_gpu.c")
set_property(TARGET psyz PROPERTY SOURCES "${psyz_sources};${psyz_gpu_build}/sdl3_gpu.c")
set_property(SOURCE "${psyz_gpu_build}/sdl3_gpu.c"
    TARGET_DIRECTORY psyz APPEND PROPERTY INCLUDE_DIRECTORIES
        "${psyz_platform}" "${CMAKE_CURRENT_LIST_DIR}")
