# PsyZ Windows shaders

The Windows game build embeds DXIL for D3D12 and SPIR-V for Vulkan with PsyZ `00fb42e`.
The shader blends in RGB555, applies the VRAM mask, wraps texture reads, and
anchors dithering to logical VRAM coordinates. The renderer supplies the
previous GPU target contents for draws and transfers that inspect the destination.
The vertex shader applies the fractional screen coordinates carried by model packets.
The shaders weight model UVs by reciprocal camera depth before sampling the texture.
See [NOTICE](../../NOTICE) for the PsyZ MPL 2.0 terms.

To regenerate the bytecode in a disposable PsyZ checkout, apply `texture_wrap.patch`,
`blend_rgb555.patch`, `vram_mask.patch`, and `dither_grid.patch` in that order
at the PsyZ repository root.
Then apply `subpixel_geometry.patch` and `perspective_uv.patch` in that order.
Run these commands in the shader directory.

```sh
glslang -V --target-env vulkan1.0 -S frag psx.frag.glsl -o psx.frag.spv
spirv-cross --hlsl --shader-model 60 psx.frag.spv --output psx.frag.hlsl
dxc -T ps_6_0 -E main psx.frag.hlsl -Fo psx_frag.dxil
glslang -V --target-env vulkan1.0 -S vert psx.vert.glsl -o psx.vert.spv
spirv-cross --hlsl --shader-model 60 psx.vert.spv --output psx.vert.hlsl
dxc -T vs_6_0 -E main psx.vert.hlsl -Fo psx_vert.dxil
```

The checked-in bytecode uses glslang 16.6.0, SPIRV-Cross
`vulkan-sdk-1.4.363.0`, and DXC 1.9.2602.17. Copy the DXIL here and copy the
SPIR-V as `psx_frag.spv` and `psx_vert.spv`.

Run `ctest -R vanillabtn_gpu_pixels --output-on-failure` in the native game build
with `SDL_GPU_DRIVER` set to `direct3d12` and then to `vulkan`.
