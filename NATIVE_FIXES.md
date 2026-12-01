# Windows native correction checklist

Keep 4:3 framing, original assets, gameplay ticks, and PS1-compatible diaries throughout.
Use the matching USA PS1 build as the behavior reference and the current Windows
build as the performance baseline.

## Delivery order and acceptance

| Stage | Work | Evidence to advance |
|---|---|---|
| 0. Make comparisons repeatable | Capture the title demo on both targets. Run the first RGB555 and VRAM probes through the Windows GPU backend. Measure a Release route. | A second run reaches the same checkpoints. Record expected and observed results for both pixel probes, plus the range of baseline frame and load times. |
| 1. Restore PS1 behavior | Fix confirmed native differences in rendering, timing, input, and audio. Prioritize crashes, state loss, and broken transitions ahead of small pixel differences. | Each fix reproduces before the change and passes afterward. Check exact VRAM words for pixel fixtures and exact tick/event order for gameplay probes. |
| 2. Correct PS1 geometry artifacts | Preserve subpixel XY for one 3D producer, carry depth for perspective UVs, and evaluate clipping and draw order separately. Extend to other producers after the first path passes. | The 3D fixtures pass, HUD and sprite probes match the native baseline, and gameplay checkpoints match. Each deliberate difference from the PS1 reference has a recorded expected result. |
| 3. Remove measured host bottlenecks | Pick the readback, upload, CPU work, or native workspace that accounts for a missed deadline or slow load. Use the same route for the comparison. | The target improves beyond baseline variation, with the same sampled pixels, gameplay checkpoints, and save round-trip. Memory settles across repeated transitions. |
| Phase complete | Run the route matrix in Windows Debug and Release. Track remaining items against the game commands or scenes they affect. | All reproduced in-scope defects have a passing check. Debug routes report zero sanitizer errors. Record the reason and trigger for revisiting any unused or out-of-scope path. |

A host improvement may land as soon as the affected path has a repeatable baseline
and passes its correctness checks. Investigate features such as mask writes or
interlace where a game route or reachable command stream shows a dependency.

## 1. Confirm what the game exercises

| Area | Observed in source | What to verify in the game |
|---|---|---|
| Projection | Native D3D12 model draws carry fractional XY and per-vertex depth from the GTE. The shaders apply XY at 1/256-pixel precision and correct model UVs for perspective. [Model producer](src/main/geometry/model.c), [shader patches](native/shaders/README.md) | Compare camera motion across gameplay transitions and check model edges near the camera plane. |
| Dithering and color | The game enables dithering in its draw environments. The SDL3 GPU path tags eligible primitives and applies a 4×4 matrix in the fragment shader. [Draw environments](src/main/main.c), [PsyZ fragment shader](https://github.com/Xeeynamo/psyz/blob/00fb42e6f49c146ad760a1f605b15d2a4ec598f0/psyz/src/platform/shaders/psx.frag.glsl) | Verify the matrix phase, primitive eligibility, and quantization in the Windows build. Look for a difference before changing the existing dither path. |
| Mask bits | D3D12 applies GP0(E6h) to primitive writes, uploads and VRAM copies. The fragment shader carries the actual VRAM bit 15. [GPU draw and transfer code](native/psyz_gpu_blend.h) | Check mask-sensitive effects and transfers when expanding the gameplay routes. |
| Display modes | Normal scenes use 320×240 and PDA Sample uses 640×240. Both use RGB555 with interlace disabled. The 640×480 paths are unused pan and stepped-fade helpers. [Display environments](src/main/graphics/screen_fade.c), [PDA Sample](src/overlay/10_PdaSamp/pdasamp.c) | Verify buffer origins, clears, and the first visible frame when entering and leaving the wider mode. Check RGB24 or interlace if a reachable route requests it. |
| Primitive limits | VanillaBTN already tests the PS1 triangle size limits before handing a packet to PsyZ. A quad with one rejected half can be submitted via a temporary packet. [Packet filter](native/gpu_primitives.c), [Existing tests](native/test_gpu_primitives.c) | Verify both halves independently. Carry precise vertices through any packet copy or remap, including a partially rejected quad. |

## 2. Capture a baseline

| Route | Setup | Compare |
|---|---|---|
| Title demo | Fresh boot, leave the title idle with no controller input. Match the opening scene and input sequence to identify the same recording on both targets. | From first replay tick through return to title, align captures by demo tick. Compare the camera, moving edges, texture landmarks, fade duration, and scene order. [Demo update](src/overlay/11_GF_FARM/demo.c), [Replay seed](src/overlay/11_GF_FARM/farm_frame.c) |
| Farm and dialogue | Start from an equivalent diary copy. Walk the same path past a fence with the player behind it, then trigger the same dialogue or menu and close it. | Compare the first visible frame, shared edges, sprite alignment, depth order, text, palette, and fade. Record scene, area, camera and update tick. |
| Minigame and return | Enter a minigame through normal gameplay so the route works on both targets and in Release. Repeat entry and exit. Cover all five by the phase exit. | Compare projection, first frame after a transition, scene/event order, and restored farm camera. Record display mode, origin, draw offset, and both back buffers if the mode changes. |
| Load and persist | Leave the farmhouse, re-enter and repeat, then save a disposable test diary, restart and reload it. | Time archive read, decode, upload, and first visible frame. Check restored fields, slot selection, and PS1 diary exchange when the change touches storage. |

- [ ] Record the VanillaBTN, PsyZ and SDL revisions, build type, GPU adapter and driver,
  display refresh rate, starting state, and input/tick range. For DuckStation, record
  the version and use software rendering at native resolution with enhancements disabled.
- [ ] Compare logical pixels before window scaling. Keep local captures and traces
  with the reproducer. Record expected and observed values, reference type, and whether
  the difference exists only in native or also on PS1.
- [ ] Run the initial checks in the table below. Use synthetic commands and sample the
  logical target with `StoreImage`. Wait for `DrawSync(0)` before reading the result.
  Keep generated test data independent of disc assets.
  [Packet test](native/test_gpu_primitives.c)

### First regression probes

| Probe | Input and observation | Pass condition |
|---|---|---|
| Dither phase and quantization | Draw a constant-color Gouraud polygon at a safe interior VRAM location, using channels just on and around a multiple of eight. Read the 16 positions of one 4×4 tile with dithering on and off. Repeat at an offset in each axis. | Add the documented per-pixel offset to each 8-bit input, clamp to 0–255, and truncate to 5 bits. Use a zero offset with dither off. Verify eligibility separately for raw/modulated textures, lines and rectangles. [PS1 dither rules](https://psx-spx.consoledev.net/graphicsprocessingunitgpu/#24bit-rgb-to-15bit-rgb-dithering-enabled-in-texture-page-attribute) |
| Blend and VRAM visibility | Draw all four blend modes over known RGB555 backgrounds with odd channel values. Upload a new CLUT entry and copy the destination to another VRAM region, then sample both updated regions in the same frame. | Readback matches the reference words at the affected coordinates. Both dependent draws use the updated data, including on the first frame. [PS1 blend and transfer rules](https://psx-spx.consoledev.net/graphicsprocessingunitgpu/) |
| Projection and UVs | Move two adjacent world triangles by fractions of a logical pixel and use an oblique checkerboard with different vertex depths. Submit a nearby HUD sprite and reuse packet storage on the next frame. | Projected XY follows the calculated fractional positions, the shared edge stays joined, and the texture landmarks follow their expected perspective positions. HUD pixels and the next frame's unrelated draw match their own inputs. |

On Windows D3D12 and Vulkan, `vanillabtn_gpu_pixels` checks the Gouraud dither
phase, all four RGB555 blend modes, and same-frame VRAM copies and CLUT updates.
Both backends passed in Debug and Release. [GPU pixel test](native/test_gpu_pixels.c)

- The blend shader reads the current background and applies each PS1 equation
  in RGB555. D3D12 and Beetle PSX software readback agree on all 4,096 channel
  pairs across the four modes. [Shader source and regeneration](native/shaders/README.md)
- D3D12 probes cover repeated, disjoint, and mixed blends, transparent texels,
  and the 2× canvas.
- Mask probes check full VRAM words after primitives, uploads, copies, and raw
  fills. A separate Beetle PSX test confirmed all four transfer flag combinations,
  the overlapping 128-word copy boundary, and fill behavior.
- `LoadImage`, `MoveImage`, and `StoreImage` wrap at the right and bottom VRAM
  edges. D3D12 and Beetle PSX probes cover odd widths, corner wraps, mask flags,
  and overlapping copies in 128-word blocks.
- D3D12 readback verifies sprite U/V wrap in both directions and VRAM wrapping
  for direct-color and indexed textures. Same-frame cases check that writes
  on the left edge are visible to a wrapped texture or palette read.
- The D3D12 probe checks that raw Gouraud-textured polygons preserve RGB555
  texels and that modulated Gouraud-textured polygons apply the dither matrix.
- Lines use the PS1 pixel grid and inclusive endpoints. D3D12 readback checks
  oblique ties, Gouraud interpolation, zero-length lines, and span limits.
- Polyline joins blend once per segment. D3D12 checks the x64 `LINE_F4` terminator
  and the draw after it. [GPU pixel test](native/test_gpu_pixels.c)
- D3D12 matched 44,208 RGB555 samples from the captured PS1 line test, including
  sloped lines, shaded ramps, and flat polylines. [Hardware fixture](https://github.com/JaCzekanski/ps1-tests/tree/f727802fead1/gpu/lines)
- Dithering follows logical VRAM coordinates on the 1× and 2× canvas. D3D12
  readback checks shifted draw and framebuffer origins at 320×240 and 640×480.
- Textured polygons update the page and blend mode for subsequent draws,
  including when clipping rejects the polygon. The D3D12 probe checks a
  following sprite and blend without an intervening draw-mode command.
- A VRAM clear executes in packet order with overlapping geometry. A D3D12
  probe checks draws before and after the clear and outside its rectangle.
- D3D12 and Beetle PSX agree on all 192 samples for flat polygons, rectangles,
  raw and modulated sprites, and raw and modulated flat-textured polygons with
  dithering on and off.

| D3D12 RGB555 probe | Previous readback | Current readback |
| --- | --- | --- |
| Mode 0 with red 5 in the foreground over black | `0x0003` | `0x0002` |
| Mode 1 with 31 consecutive red-1 draws over black | `0x001e` | `0x001f` |

### First title-demo baseline

- Beetle PSX `0.9.44.1 b76bfc5` produced identical software-rendered captures
  across two runs at 10 demo ticks. A native diagnostic confirmed the same
  recorded inputs and sampled its logical framebuffer at those 10 ticks.
- From demo tick 120 through 1680, native advanced 1,560 game updates and the
  reference advanced 3,120 VBlanks. The full demo reached tick 1848 on both.
  Match the logical crop and presentation phase before using image diffs as a gate.
- Fresh Windows game Debug and Release builds passed all seven CTest tests
  after the blend fix. Both booted the verified USA image on D3D12. The
  changed shader has a separate readback test for its exact RGB555 result.
- The RGB555 blend update replayed the same inputs at all 10 checkpoints.
  Ticks 120–1848 took 57.69 s before and after on this host. ETW event loss
  prevented a comparison of GPU busy times for this update.

Three Release runs of `b92fb8b` used the Radeon RX Vega, D3D12, and a 75 Hz
display. PresentMon 2.6.0 sampled the common 15–60 second title window.
Times below are ranges of the individual run statistics.

| Metric | Median range | 95th percentile range |
|---|---:|---:|
| Frame time | 26.90–33.25 ms | 47.51–52.03 ms |
| PresentMon CPU busy | 22.39–27.91 ms | 33.04–33.26 ms |
| GPU busy | 0.147–0.160 ms | 0.260–0.303 ms |
| Displayed time | 26.70–26.73 ms | 53.35–53.39 ms |

Process private bytes peaked at 814.1–814.2 MiB in the once-per-second
samples over the full runs. Use this title interval for regression comparisons
on this host and collect separate samples for farm and minigame workloads.

- A separate instrumented Release run reached the first replay tick 2.018 s
  after the title requested the farm. The farm overlay A_FILE read took 53.6 ms.
  Profile section reads, decoding, and upload separately to attribute the rest.
- At 70.23 s after the first present, that run had submitted 1,978,108 texture
  upload bytes and 12,853,272 GPU buffer upload bytes. The texture readback and
  fence-wait counters were zero on this route through that checkpoint.

## 3. Prioritize visible defects

| Priority and task | Where to investigate | Acceptance check |
|---|---|---|
| [ ] P1. Stabilize projected 3D vertices | Native TMD packets carry fractional XY and 16-bit camera depth through the GPU queue. The D3D12 vertex shader applies XY for valid model projections. Saturated primitives use their original integer XY. | During the recorded pan, projected positions advance smoothly and shared edges stay joined. Check camera changes and minigame exit. HUD and sprites retain pixel alignment. |
| [x] P1. Correct texture warping on 3D surfaces | D3D12 interpolates eligible model UVs with reciprocal camera depth. Untagged draws retain affine sampling. | Pixel probes verify a sloping checkerboard before and after a camera pan, including its diagonal and a blended indexed draw. The existing GPU tests cover UV wrap and flipped sprites. |
| [ ] P1. Diagnose popping and wrong occlusion | Trace near-camera geometry, winding, ordering-table insertion and [primitive clipping](native/gpu_primitives.c). Inspect opaque geometry separately from layered sprites, shadows, and semi-transparent draws whose result depends on submission order. | For each recorded disappearance or overlap, show which draw changed order or was culled. Verify the corrected frame and neighboring frames, including foreground scenery and effects. |
| [x] P2. Correct dithering and color conversion | D3D12 applies the PS1 4×4 dither to eligible primitives before RGB555 quantization. [GPU pixel test](native/test_gpu_pixels.c) | Debug and Release readbacks pass for dither on and off, shifted origins, and raw and modulated draws. Color modulation and band boundaries match 294,912 Beetle PSX words. Rain fades and text sprite presentation passed the gameplay checks below. |
| [x] P2. Check blending, masks, and VRAM copies | D3D12 pixel checks cover all four blend equations, mask bits, and same-frame sampling of palette updates and VRAM copies. | Beetle PSX word comparisons, the status-menu palette recovery, and both native rain-to-menu runs passed. |

For the PGXP-style correction, carry projection data from the original geometry
producers into native draw submission. Verify subpixel XY, perspective UVs, and
visibility independently. Use a depth test only for draw groups that need it.

- [GTE projection and saturation](https://psx-spx.consoledev.net/geometrytransformationenginegte/)
- [GPU commands, color and blending](https://psx-spx.consoledev.net/graphicsprocessingunitgpu/)
- [DuckStation's PGXP geometry, texture, culling and depth options](https://github.com/stenzek/duckstation/blob/master/src/duckstation-qt/graphicssettingswidget.cpp)

## 4. Use host GPU, CPU, and memory

The game and overlays already execute as x64 code. Debug and Release use PsyZ's SDL3 GPU
backend for rasterization and VRAM transfers. Native frame workspaces already use host RAM.
Use the hardware for work it can accelerate. Track frame deadlines, load latency,
and memory peaks as the success metrics.

### Benchmark protocol

- Use Release with the same adapter, driver, tracing, window settings, and refresh
  rate. Report first-load results separately. Warm the route once, then take at
  least three paired baseline/candidate measurements over the same tick range.
- Report median and 95th-percentile frame times by CPU work, GPU work, and present
  interval. Report transfer bytes, slow load intervals, and committed memory peaks.
  Record simulation ticks, vertical blanks, and presents as separate counters.
- Choose the target metric from the baseline. The difference between baseline and
  candidate medians of that per-run metric should exceed the baseline's max–min
  spread. Check pixels and tick counts and report other measurable regressions.

### Resource choices

| Resource | Task | Acceptance check |
|---|---|---|
| [ ] GPU and VRAM | Profile submissions, texture uploads, dirty-region synchronization, readbacks, and fence waits in the [pinned renderer](https://github.com/Xeeynamo/psyz/blob/00fb42e6f49c146ad760a1f605b15d2a4ec598f0/psyz/src/platform/sdl3_gpu.c). Keep reusable resources resident and batch compatible draws where the trace shows a cost. Preserve read-after-write dependencies and draw order. | The targeted wait or transfer decreases on the same route. Pixel probes, frame pacing, and GPU resource lifetime checks pass. |
| [ ] Host CPU | Profile game logic, packet preparation, asset decoding, and audio. If a measured decode or preparation task causes stalls, give a worker immutable input and publish its result at the existing game-thread boundary. | The stall decreases. Input, event order, game clock, and audio stay synchronized at different monitor refresh rates and during area changes. |
| [ ] Host RAM | Measure peak use and buffer occupancy in [frame buffers](src/main/graphics/frame_buffers.c), [overlay regions](src/main/overlay_regions.c), and [archive reads](src/main/cd/afile.c). Replace a limiting workspace or cache only after identifying its lifetime, owner, and size bound. Keep disc offsets, VRAM addresses, and serialized save fields in their original formats. | Repeated farm, menu, and minigame transitions reach a stable memory plateau. Allocation failure leaves saves intact. Sanitizers and diary round-trips pass. |

- [ ] **Verify the GPU path.** Confirm the SDL GPU driver and actual adapter in a
  Windows capture. Identify time spent in rasterization, copies, and CPU waits.
  Check that ordinary rendering and any color fixes execute on the GPU.
  [SDL GPU API](https://wiki.libsdl.org/SDL3/CategoryGPU) ·
  [PIX GPU captures](https://devblogs.microsoft.com/pix/gpu-captures/)
  - Release reported D3D12 on Radeon RX Vega, driver 31.0.21927.4000. During the
    72 Hz farmhouse exit, CPU time in swapchain acquisition peaked at 0.066 ms
    and submit at 3.25 ms. WPR returned `0xc5585011` on GPU capture start.
- [ ] **Find the limiting CPU thread.** Attribute running time and blocked time to
  gameplay, packet preparation, CD/archive reads, or audio. Use the trace to choose
  between removing a wait, reducing CPU work, and scheduling independent work.
  [PIX timing captures](https://devblogs.microsoft.com/pix/timing-captures-new/)
- [ ] **Account for memory by owner.** Record process committed bytes and GPU resource
  bytes alongside frame, asset, and audio allocations. Size native storage from peak
  live demand. Set a bound for any cache and verify eviction and allocation failure.
  [Windows Performance Recorder resource profiles](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/recording-for-resource-based-analysis)

## 5. Work queue by subsystem

Start with the farmyard camera pan. Track one fence corner and one ground texture
landmark at each simulation tick. This separates camera motion, vertex rounding,
texture interpolation, and uneven presentation before changing any of them.

### Projection, camera, and visibility

Start in [camera.c](src/main/geometry/camera.c) and [model.c](src/main/geometry/model.c).
The [scene view](src/overlay/11_GF_FARM/world/scene_view.c) submits the terrain model.
[ground.c](src/main/geometry/ground.c) uses its geometry for height queries.

- [x] **Locate the first screen-space rounding step.** The farm replay traced one
  model vertex and one terrain vertex from world coordinates through GTE projection,
  packet packing, and D3D12 vertex submission at ticks 1, 3, 5, 7, 9, and 11.
- [x] **Keep vertex identity across primitives.** The model packet fixture checks
  that adjoining triangles retain the same shared corners and that vertices sharing
  integer XY keep their separate fractional positions and depths.
- [x] **Keep precision data within its frame.** The festival trace observed
  reused model packet addresses in both buffers receiving fresh projection data.
  The D3D12 pixel fixture reuses a model packet for a sprite and checks its alignment.
- [x] **Clip near-plane crossings.** Native TMD draws clip at the first depth
  where GTE division succeeds. D3D12 and Vulkan readback check the visible portion
  of a textured triangle and its interpolated UVs at a clipped edge.
- [x] **Retain screen-edge fragments.** Native TMD draws clip to the draw area
  when a projected X or Y saturates. The pixel fixture keeps the lower-right
  portion of a triangle that crosses both edges.
- Fully projected TMD triangles can also exceed the PS1 GPU size limit. The
  host scissor retains their visible pixels. Untagged packets keep the PS1 limit.
- [ ] **Check GTE saturation and lighting.** Compare screen coordinates, depth, flags,
  and depth-cue color for near-plane, offscreen, and high-intensity inputs used by the
  game. Keep the arithmetic that controls gameplay in parity when increasing draw precision.
- [ ] **Separate camera jumps from vertex jitter.** Trace the view matrix while the
  player is stationary, walking, and returning from a minigame. Verify the first farm
  frame restores the projection center and camera transform together.
- [ ] **Check terrain against actors.** Walk a fixed path along a field edge and place
  an item on a tile. Compare ground, feet, and shadow positions while panning. Confirm
  the selected gameplay tile and collision results remain identical across both runs.
- [ ] **Resolve equal-depth cases.** Trace submission order while an actor passes
  behind a fence and under a foreground effect. Preserve the game's tie order for
  overlapping layers when evaluating a depth-based correction for opaque polygons.

#### Farm replay projection trace

| Vertex at tick 5 | World XYZ | Camera XYZ | Screen XY before GTE truncation | Packed and submitted XY |
|---|---|---|---|---|
| Scene model | 1200, −200, 640 | 956, 186, 9268 | 263.14752, 140.06845 | 263, 140 |
| Terrain | 1200, 0, −800 | −64, 823, 8444 | 152.42090, 217.46251 | 152, 217 |

- Both paths lose screen fractions in PsyZ's `RTP_VERTEX` when `MUL_DIV_HI`
  shifts the projection product by 16 bits. Packet packing and D3D12 kept the
  resulting integers in all 12 samples.
- The trace build replayed the same input through tick 1848 with 10 checkpoints.
  Local repro and log are under `build/native/projection-trace` and
  `build/native/parity-captures/demo-14`, respectively.

#### Native subpixel draws

- In 12 farm samples, the submitted XY was within 1/256 pixel of the GTE result
  before packing and the depth matched exactly. At tick 5, the scene model
  submitted (263.14453, 140.06641, 9268) and terrain (152.41797, 217.46094, 8444).
- The D3D12 pixel test checks the expected raster edge of a fractional model quad
  and checks sprite alignment after reusing its packet address and vertex storage.
- The same test fails at the first pixel when the renderer discards the fractions.
  The packet fixture also checks that a GTE divide overflow uses original integer XY.
- D3D12 uses the same subpixel positions for model backface culling. The GPU
  suite checks both orientations of a triangle whose integer winding is zero.
- Debug and Release passed all seven native checks. The Debug farm replay reached
  tick 1848 with 10 checkpoints and no sanitizer reports. Release booted from disc.

#### Native perspective UVs

- A projected checkerboard with a 2:1 depth ratio reads the calculated texels
  on both sides of the diagonal. The fixture pans the camera and repeats with
  an 8-bit CLUT and additive blending. Affine sampling fails at the first moved texel.
- Both DXIL blobs regenerate byte-for-byte. All seven checks passed in Debug and
  Release. The farm replay matched all ten baseline ticks, with no sanitizer reports.

#### Camera-plane and GTE probes

- Beetle PSX 0.9.44.1 (b76bfc5) and the native GTE fixture agree on RTPT/RTPS
  screen XY, depth, flags, and NCLIP winding in seven synthetic cases. The fixture
  also checks DPCS depth cue and RGB saturation.
- The Windows x64 GTE now tests depth-cue saturation after truncation to IR0.
  Beetle PSX leaves the flag clear for the first 4095 substeps above 4096 and
  sets it at 4097. The native test failed at the first substep before the fix.
- With projection distance 256, a corner at Z=128 sets divide overflow and
  Z=129 clears it. Packed XY and winding match across those two inputs. Before
  native clipping, a flagged corner caused the model producer to drop the primitive.
- Native TMD clipping retains the visible portion at the same ordering-table
  depth. New corners carry fractional XY and UVs. The game still uses the
  original GTE flags and projection for its simulation.
- Corners that survive clipping reuse their GTE coordinates. The packet fixture
  checks both ends of a shared edge against the adjacent unclipped primitive.
- The Windows farm replay checked 1,190,254 TMD primitives through tick 1848.
  It rejected 184 on GTE flags, 11,000 on winding, and 371,201 on the horizontal
  draw band. No GTE rejection had the divide-overflow flag on this route.
- A second replay found zero draw-band rejections that straddled the band and
  had a bounding box within the GPU triangle size limits overlapping display height.
- Native model culling now retains triangles and quads that span both sides
  of the draw band. A packet regression covers straddling and offscreen cases.
- A Debug probe bypassed model-part frustum culling for farm replay ticks 1–60.
  It submitted 1,153 additional primitives across 18 frames. All 60 full
  RGB555 frame hashes matched with culling enabled. Local probe: `build/native/frustum-audit`.
- After the depth-cue fix, both configurations passed all seven native checks.
  The D3D12 farm replay matched the ten baseline ticks through 1848 with no
  sanitizer reports.

#### Tomato minigame return

- A D3D12 host probe seeds the farm from the title replay at tick 15, calls
  its minigame event command and supplies controller pulses during the rounds.
  The overlay reaches its own exit handler and requests the farm return.
- In Debug and Release, the first terrain draw arrived 27 frames after the return request.
  Two consecutive terrain draws restored the pre-entry camera matrix and
  translation, projection center (160, 120), and projection distance 1000.
- Both 320×240 RGB15 non-interlaced frame records kept reciprocal display and
  draw origins at Y=0 and Y=240, with draw offsets matching the draw origins.
  Local logs and checker are under `build/native/minigame-transition`.
- In Release, both draw buffers produced nonblack pixels from the first sampled
  return draw on each buffer. All 14 readbacks covered the fade-in and settled
  frames. The 64×64 center region stabilized at 4,094 nonblack pixels per buffer.
- Disc scripts dispatch MG1–MG5 in events 411, 416, 417, 429, and 414. All five
  are listed as mode-2 area triggers. MG5 uses areas 56–59. The other four use
  areas 52–55 and 221–228.
- The dates for MG1–MG5 are Spring 18, Summer 7, Summer 12, Winter 10,
  and Summer 1. Their area triggers start at 10:00 and run until 18:00.

#### Tomato festival from the area trigger

- Seed Summer 12 at 10:00 near the gate in area 49. Controller input walks
  through the gate and into seasonal area 53, which resolves to festival
  area 225 and starts event 417.
- Walk to Ann and confirm the dialogue. Event 417 dispatches MG3, and the
  minigame's return starts event 449. Walk out of the festival to finish
  event 449 and return to the summer farmhouse, area 81.
- Debug and Release completed the route at 17:30. The first terrain draw
  arrived 27 frames after the minigame return request. Both buffers reached
  3,995 nonblack pixels in the 64×64 center sample after the scripted fade-in.
- Both builds matched all 84 route and pixel checkpoints. Debug reported zero
  sanitizer errors.
- Debug saw a reused model packet offset in both buffers on the area 49 to
  225 transition. The queued vertex had a new tag and depth 12,622, compared
  with depth 8,259 at the same offset in area 49.
- The fixture prepares the area and calendar before applying controller inputs.
  Local logs and verifier are under `build/native/festival-route`.

#### Chicken festival from the area trigger

- Seed Summer 7 at 10:00 near the area 49 gate and place a demo chicken nearby.
  Controller input picks it up, enters festival area 224, and talks to Rick.
- Event 416 dispatches MG2 and resumes after the match. Release verified that
  the event passed the carried chicken's name and affection to the minigame.
- Debug and Release matched 101 route, round, and pixel checkpoints through
  the return to farmhouse area 81 at 17:30. The first terrain draw took
  27 frames. Both buffers passed the fade readback, with no Debug sanitizer errors.
- Local logs and verifier are under `build/native/chicken-festival`.

#### Horse race renderer recovery

- Seed Spring 18 at 10:00 by the area 48 gate. Walk into festival area 222
  and start the three spectator races with Barley. Walk out after the third
  to return to farmhouse area 80 at 18:00.
- The first race frame read runner `-1` before the finish order had a leader.
  The native build now initializes the leader at the countdown transition.
  The Docker PS1 check still matches all 17 files.
- Debug and Release matched 308 checkpoints. All three returns drew terrain
  after 27 frames, with the square's camera rotation and projection restored.
  Both 320×240 RGB555 buffers passed the fade readback.
- UBSan reported `index -1 out of bounds for type 'Mg1Entry[6]'` before the
  fix and again with it removed from the same probe. The fixed Debug run was clean.
- Local logs and verifier are under `build/native/horse-festival`. The PS1
  gameplay comparison and the player-horse race remain open.

#### Swimming race startup

- The native Debug replay reproduced two failures as the race began. A rival
  read odds-table row `-1`, then a stride shifted the signed value `-2` left.
- The native dash uses the existing fixed target for the starting band and
  consumes the same RNG draw. Strides scale the signed adjustment with
  multiplication. The matching PS1 build passed all 17 files.
- An instrumented farm replay dispatched the swimming race and used controller
  input to finish it. Debug and Release returned after 1,802 minigame ticks,
  and the first terrain draw followed the return request by 27 frames.
- Both draws restored the camera matrix, projection center, and 320×240 RGB555
  buffer layout. All 14 readbacks matched in nonblack pixel count, with 4,093
  pixels in each settled sample. Debug reported zero sanitizer errors.
- The direct probe enters from area 80 and returns to area 57, whose sky fade
  sets both background colors to RGB (0, 165, 213).
- The summer route loads area 57 on Summer 1 and places the player near Thomas.
  Controller input starts event 414's race. After 1,687 minigame ticks, both
  builds returned to area 57 and entered the results event 448 at 17:30.
- Terrain returned after 27 frames. Both builds matched the opening camera
  transforms, projection center, RGB555 buffer origins, and all 64 nonblack
  pixel counts. Debug reported zero sanitizer errors.
- Local probes are under `build/native/swimming-return` and
  `build/native/swimming-festival`. The walk to the beach and the PS1 gameplay
  comparison remain open.

#### Dog race dialogue and return

- The direct dog race replay stalled before the race. The dialogue inserted
  an unterminated farm name from the demo state. AddressSanitizer later caught
  a write past the frame workspace as the text kept drawing.
- Native farm initialization now gives the player, farm, and dog empty names
  terminated with `TEXT_END`. These are the three names normally set by the
  title prompts. The matching PS1 build passed all 17 files.
- The direct replay seeds a trained dog and uses controller input to reach
  the finish. The race took 642 ticks to start its exit fade in both builds.
  The introductory text ran with the host frame limiter off in this probe.
- Both builds restored the farm camera and both RGB555 buffers. The first
  terrain draw followed the return request by 27 frames. All 14 nonblack
  pixel counts matched. Debug reported zero sanitizer errors.
- The winter route seeds an already registered dog, walks into area 227 from
  area 51, and places the player near the organizer. Controller input starts
  the race through event 429 and advances its results conversation.
- Debug and Release reached the exit fade after 642 race ticks. Both returned to
  area 227 at 17:30 with terrain after 27 frames and matching camera transforms.
  Both 320×240 buffers restored their draw offsets and RGB555 mode.
- The return matched 58 of 64 nonblack pixel counts. Six samples during the
  fade differed by 1–5 pixels. All 17 settled samples counted 3,951 pixels.
  Debug reported zero sanitizer errors.
- Local probes are under `build/native/dog-return` and `build/native/dog-festival`.
  The registration event and PS1 gameplay comparison remain open.

### Texture sampling, rasterization, and display

Trace producers in [anim.c](src/main/graphics/anim.c), [texture_pack.c](src/main/graphics/texture_pack.c),
[clut.c](src/main/graphics/clut.c), and [screen_fade.c](src/main/graphics/screen_fade.c).
Use small synthetic pixel patterns alongside scene captures.

- [x] **Quad diagonal and seams.** The D3D12 pixel test samples two adjacent oblique
  checkerboard quads at three camera positions. All 192 RGB555 words match the
  calculated perspective result across the diagonals and the shared edge.
  Opaque and additive integer-coordinate draws also match 192 Beetle PSX words.
- [x] **Texture page and palette addressing.** D3D12 readbacks verify 4-bit nibbles,
  8-bit bytes, and direct-color texels at UV and VRAM edges. Indexed readbacks
  include a CLUT at the right edge and an 8-bit CLUT that wraps.
- [x] **Sprite edges and texture windows.** D3D12 and Beetle PSX agree at atlas
  boundaries and through repeating windows, with horizontal and vertical flip
  and UV wrap. Horizontal flip starts on an odd U. [GPU pixel test](native/test_gpu_pixels.c)
- [x] **Drawing area and offset.** D3D12 and Beetle PSX agree on inclusive clipping,
  independently written bounds, empty areas, and signed offsets. D3D12 also
  checks polygons and rectangles across two framebuffer origins at 1× and 2×.
- [x] **Dither coordinates.** D3D12 readback matches the 4×4 pattern on the logical
  grid at both tested window sizes, after a drawing-offset change, and at 2×.
  [GPU pixel test](native/test_gpu_pixels.c)
- [x] **Dither eligibility and Windows shaders.** D3D12 probes toggle dithering for
  flat and Gouraud polygons and lines, raw and modulated textures, and rectangles.
  The game build uses regenerated DXIL. [GPU pixel test](native/test_gpu_pixels.c)
- [x] **Color arithmetic.** D3D12 and Beetle PSX matched 294,912 VRAM words for
  raw texture and modulated draws. Modulation covers all 32 texel values and
  256 shades per channel at every dither phase, with dithering on and off.
- [x] **Transparency and mask bits.** Pixel probes cover all blend modes, repeated
  overlaps, mask writes and tests, and the distinction between invisible `0x0000`
  and opaque black `0x8000`. [GPU pixel test](native/test_gpu_pixels.c)
- The outdoor farm probe seeds rain, opens the status menu, and closes it.
  Both buffers match the RGB555 subtraction rule across 92 tint and 49 fade
  passes per build. Forty menu fades changed pixels in frames with rain sprites.
- Debug and Release matched 134 final-render checkpoints with and without
  intermediate readbacks. The rain tint resumed on both buffers after closing
  the menu. Local logs and verifier are under `build/native/rain-fade`.
- [x] **Palette and framebuffer hazards.** Two same-frame palette updates draw,
  copy, and sample the same VRAM regions in order. D3D12 and Beetle PSX agree on
  64 words including bit 15. The PS1 probe sends GP0(01h) before each upload,
  as the SDK's `LoadImage` does. [PS1 cache command](https://psx-spx.consoledev.net/graphicsprocessingunitgpu/#clear-cache)
- Closing the farm status menu restored terrain on the next frame of the fade-in.
  Debug and Release matched 64 checkpoints. The first settled frame on each buffer
  matched all 4,096 center pixels sampled before opening the menu.
- [x] **Presentation and pixel aspect.** D3D12 kept the status page and a
  farmhouse dialogue centered at 4:3 in 24 Debug and Release captures. The
  window moved from 320×240 through wide, tall, and odd sizes, then back to 640×480.
- Every sampled glyph pixel matched nearest-neighbor scaling of the 320×240
  baseline. All pixels outside the viewport were black, including after changing
  the letterbox axis. Local captures and verifier are under `build/native/present-resize`.
- [x] **Display and draw buffer handoff.** The Debug menu's PDA Sample route
  alternates the 640×240 display origins between Y=0 and Y=240. The native build
  finishes drawing the first wide frame before selecting it for presentation.
- Before the fix the first wide frame showed stale white pixels. After the fix
  its 1,228,800 presented pixels matched the next and settled frames in both
  builds. Returning to 320×240 cleared the sample and restored the Debug background.
- Local captures and verifier are under `build/native/display-handoff`.
  The PS1 build matched all 17 files.
- [x] **Line and transfer edges.** D3D12 and Beetle PSX agree on the inclusive
  polyline endpoints and the twice-blended join at the bottom-right VRAM corner.
  [GPU pixel test](native/test_gpu_pixels.c)
- Beetle PSX supplied 403 reference words for odd-width wrapped transfers and
  overlapping copies. D3D12 matches the corner line and first draw after each
  copy across another 124 RGB555 words, including bit 15 and the 128-word boundary.

### Frame pacing, input, and sound

Follow the [main loop](src/main/main.c), [pad polling](src/main/input/pad.c),
[SEQ player](native/seq_player.c), and [CD audio state machine](src/main/sound/cd_audio.c).
Reference the [SPU](https://psx-spx.consoledev.net/soundprocessingunitspu/) and
[CD controller](https://psx-spx.consoledev.net/cdromdrive/) for voice and stream behavior.

- [x] **Simulation versus presentation.** On D3D12 Release, 600 farm replay ticks and
  80 status-menu ticks matched at 72 Hz windowed and 60 Hz fullscreen. The area transition
  phase, player positions, game clock, and menu fade steps matched on each tick.
- The replay covered 292 moving ticks and 18,560 horizontal units within areas. On
  frames that advanced replay input, D3D12 submitted 600 frames at 72 Hz and 1,200
  at 60 Hz, with 0 and 600 repeated frame IDs.
- Replay input paused for about 1.48 s during the area transition while D3D12 kept
  submitting frames. Across the replay, 72 Hz had four gaps above 50.05 ms (56 ms max).
  At 60 Hz all submission gaps were at or below 25 ms.
- [x] **Slow frames.** A 120 ms stall after pad polling in D3D12 Release left the game
  clock, button edges, and menu fade sequence identical across 80 ticks. Holding Start
  for six ticks opened the menu once, and a later Circle press closed it once.
- Before sample-based scheduling, the SEQ callback count stayed fixed during the stall
  and resumed at two callbacks per game tick with no catch-up.
- [ ] **Controller transitions.** Hold a button across a shop/menu transition, release
  it, then disconnect and reconnect at idle. Check pressed, held, and released states,
  menu repeat, and whether a stale input confirms a purchase or skips dialogue.
  - SDL gamepads keep their assigned ports when another pad disconnects. A virtual
    pad checks that a held button and stick are suppressed on connection and that
    fresh input reaches the same port after another pad is removed.
- [ ] **Original vibration requests.** SDL3 now receives both motor levels from
  the game's pad requests. A virtual controller checks the motor levels and stop
  request. Physical controller feel and unplug behavior remain open.
- [ ] **XA stream boundaries.** Switch from music to another XA stream and back while
  loading an area. Record file/channel selection, first audible sample, loop boundary,
  and stop completion. Listen for stale audio, gaps, or a click at the transition.
  - The native drive stops XA on `CdlStandby` and switches file cursor and decoder
    state under the audio lock. A synthetic disc checks stop and channel replacement.
  - The same fixture checks `GetlocP` through the game's fast command and sync path.
    It reports the current XA sector after the decoder skips a different channel.
  - The decoder drains the marked final XA sector and stops. The fixture puts
    audio with the same file and channel numbers beyond EOF and verifies the boundary.
  - XA restart and stop clear the SPU's prefetched CD samples. The fixture checks
    the mixed output across a channel switch and subsequent stop.
- [ ] **Music and effect ownership.** Trigger repeated tool sounds over sustained
  music, then pause and exit. Trace voice allocation, release, pan, and envelope.
  Compare an audio capture and ensure stopping the old scene releases its voices.
  - The sequencer keeps a queued effect's voice reserved through the libsnd flush.
    A regression checks that a note uses another voice and closing music leaves the effect active.
  - Releasing an effect can also cancel a queued key-on. If music has since taken
    that voice, the old effect's release leaves the note playing.
  - Unloading a sound bank silences its active and queued voices before reusing SPU RAM.
    The sequencer test checks active and queued effects across two banks.
- [ ] **Audio clock drift.** Record game ticks, sequencer events, and delivered audio
  samples over a repeating passage. Compare at two host refresh rates and through
  a tempo change. Identify whether drift starts in scheduling, mixing, or presentation.
  - Native SEQ advances at 60 Hz from the SPU clock, one tick per 735 stereo frames.
    A mixer test checks uneven audio pulls and that stopping the clock cancels further ticks.
- [ ] **SPU mix fidelity.** Compare a captured note and effect at several pitches and
  volumes. Isolate ADPCM loop points, envelope and release, interpolation, reverb sends,
  and clipping when multiple voices overlap. Fix the first stage with a reproducible mismatch.

### Disc I/O, host memory, and parallel work

Start with [A_FILE reads](src/main/cd/afile.c), [frame storage](src/main/graphics/frame_buffers.c),
[overlay storage](src/main/overlay_regions.c), and [save writes](native/card_file.c).
Use repeated area transitions for the following measurements.

- [x] **Cold and warm loads.** Time archive read, decode, texture upload, and the
  first visible frame separately. Compare the first farmhouse exit with a return visit.
  Optimize the stage that accounts for the measured delay.
  - Release D3D12 at 72 Hz replayed the same exit three times per process. Each exit
    took 300–302 ms in `scene_enter` and 1.484 s from the exit trigger to the next
    playable frame. Five archive reads spent 185 ms waiting for VSync and 1.1–1.3 ms reading.
  - The 611 texture blocks supplied 380,288 bytes of RGB555 input. Decode took 0.74 ms
    and recording the GPU uploads took 10.6–10.7 ms on the CPU.
  - Skipping the archive waits cut five loading submissions and raised the median
    warm maximum submit gap from 97.83 ms to 145.58 ms. PsyZ now waits one VBlank
    in `afile_read_sectors`, preserving the loading submit and event pump.
  - At 72 Hz the warm median to input resumption fell from 1.484 s to 1.334 s, and
    the median maximum submit gap fell from 97.83 ms to 55.46 ms. All 360 replay
    ticks and 12 sampled RGB555 frame checksums matched.
  - At 60 Hz fullscreen one paired exit took 1.504 s and 1.359 s, with maximum
    submit gaps of 52.84 ms and 55.29 ms. The 90 replay ticks and three sampled
    frames matched. The desktop returned to 72 Hz.
  - The Release MG3 route restored projection and drew both farm buffers on return.
    The matching PS1 build passed all 17 files.
- [x] **Read completion and cancellation.** Trace an area read interrupted by a new
  scene request. Check the next read's offset, byte count, destination lifetime,
  and completion event before allowing a worker or cache to service the request.
  - Native archive polls now match the read kind, member, offset, byte count and
    destination. A later read invalidates the pending result. A synthetic disc
    verifies a replacement area and a changed destination before completion.
  - The farmhouse replay matched 505 ticks and five RGB555 checksums each in
    D3D12 Debug and Release. The matching PS1 build passed all 17 files.
  - The native drive rejects partial sector reads. The game reports an error and
    exits when required archive data cannot be read. The synthetic disc checks
    a read crossing EOF and an unavailable archive header.
- [x] **GPU residency and invalidation.** Count texture and palette upload bytes on a
  stationary frame and after a palette edit. Reuse unchanged content and invalidate
  the affected region when the game writes it, including overlapping VRAM aliases.
  - Texture uploads now append to unused ranges in the 2 MiB transfer buffer and cycle
    on wrap. Three D3D12 Release launches used one backing buffer through the first
    farmhouse load, down from 337. The route stayed at two after repeated farmhouse exits.
  - Median startup texture-map time fell from 179.9 ms to 0.095 ms. The same 540 replay
    ticks, 18 RGB555 frame checksums, and upload byte totals matched across the paired
    runs. The pixel suite checks queued uploads that cross the buffer boundary.
  - The sample cache tracks up to eight dirty rectangles. At 72 Hz, 39 farm
    submissions with a fixed camera and player copied 30,037,836 bytes, down from
    81,148,208, with the same 162,312 bytes of uploads.
  - Copy commands rose from 58 to 253 within the existing copy passes. Three paired
    farm replays matched across 1,515 ticks and 15 RGB555 frame checksums.
  - A synthetic stationary sprite needed zero uploads over 12 frames. Editing one
    wrapped palette entry uploaded four bytes and reduced snapshot copy bytes from
    135,680 to 65,540. The first sample saw the updated RGB555 word.
  - The GPU pixel test verifies 12 disjoint writes through the capacity fallback.
    The existing wrapped texture, CLUT, and mask probes exercise alias invalidation.
  - Mesh uploads and clears reuse unused vertex and index ranges. SDL cycles
    backing storage on wrap. The pixel test crosses both capacity limits before
    reading back the first mesh, the last mesh, and a clear.
- [ ] **GPU waits and readbacks.** Attribute each expensive wait to its consumer.
  For example, inspect the palette reads around `StoreImage` in `clut.c`. Compare
  wait duration and pixel output before and after reducing a redundant transfer.
  - The CLUT probe found that the native queue skipped `SetDrawLoad` uploads. D3D12
    now applies the packed RGB555 palette before subsequent draws. The same-frame
    sampling test and the area 60 day-to-night palette route verify the result.
  - Adjacent CLUT rows share one readback. Over 128 setups of the game's reversed
    row pair, D3D12 fence waits fell from 256 to 128 and median total time fell
    from 23.17 ms to 11.84 ms across three runs.
  - Eleven palette samples over 44 ticks in area 60 matched before and after
    batching. Forward rows and separate rectangles matched in the synthetic fade
    probe. The PS1 matching build passed all 17 files.
  - The area 60 route spent 0.018 ms and 1.906 ms waiting on its two gameplay
    palette reads. The farmhouse and status-menu replays only issued probe
    readbacks. The largest of those probe waits was 1.433 ms.
  - Over 128 reversed palette pairs, median time was 11.63 ms with packed rows
    and 11.87 ms with 256-byte-aligned rows. The difference fell within the
    run-to-run spread across six runs per mode.
- [x] **Batch boundaries.** Count draw calls, texture switches, and flush reasons in
  the same scene. Group compatible submissions only where overlap, masking, and
  render-to-texture dependencies permit the original result.
  - The 72 Hz farmhouse replay gave these D3D12 counts. Texture changes count
    page or CLUT changes between textured triangles within a submission.

  | Replay window | Triangle draws | Texture changes | Nonempty flushes |
  | --- | ---: | ---: | --- |
  | Inside, ticks 35–47 | 45 | 4,209 | 13 queue or other, 6 framebuffer reads by draws |
  | Exit, replay held at tick 48 | 118 | 1,734 | 26 queue or other, 8 moves, 5 framebuffer reads by draws, 1 clear |
  | Outside, ticks 49–75 | 198 | 6,389 | 26 moves, 13 framebuffer reads by draws, 1 queue or other |

  - The exit recorded 645 RGBA texture uploads totaling 807,656 bytes. Bypassing
    identical draw offsets and areas produced the same draw and flush counts.
  - Texture dependencies and VRAM sync use the queued geometry bounds on the
    unit draw grid. A 2× pixel test checks that changing the draw area preserves
    the previous batch's pixels in native VRAM.
  - Texture reads flush pending draws only when their writes overlap the texture
    or palette. Only the sampled framebuffers sync to VRAM. A pixel test samples
    both buffers while the second one still has queued draws.
  - Equal-size RGBA8 transfers between canvases and VRAM use GPU texture copies.
    The two-framebuffer pixel test also checks that the VRAM mask bit survives.
- [ ] **CPU thread ownership.** If profiling identifies costly decode work, measure
  queue latency as well as decode time. Load another area before a job completes;
  the late result must never install data in the new scene or stall the audio callback.
- [ ] **RAM capacity and lifetime.** Record requested size, peak occupancy, and lifetime
  of primitive buffers, decoded assets, and overlay workspaces. Exercise the busiest
  recorded area under sanitizers and repeat entry/exit until warm memory stabilizes. If
  a PS1-era workspace cap causes a drop or stall, grow the native allocation before
  issuing references into it and check their lifetime through frame completion.
  - Native packets have a separate buffer per frame sized for the wider OT tags.
    Archive staging and overlay backup each retain their own storage. A fixture
    reads sectors into the staging window while a linked draw packet stays intact.
- [ ] **Pointer width and persistence.** Pair host allocation changes with a diary
  save, process restart, reload, and slot exchange. Verify the PS1-format payload size
  and restored fields. Exercise allocation failure with disposable saves.

## 6. Close each fix

- [ ] Keep the smallest scene or synthetic fixture that fails before the fix and passes
  after it. For an intentional correction, record the expected 3D output and the
  unchanged gameplay checkpoints. For parity defects, use the PS1 reference output.
- [ ] Keep GPU state and shader fixes in the renderer, geometry precision in the
  producer/submission path, and scheduling fixes in the host layer. Record any PsyZ
  revision change and regenerate and test the DXIL and SPIR-V for shader changes.
- [ ] Run the native Debug and Release suites and the affected gameplay route. Run the
  local PS1 matching check for changes covered by the project rules. Require all 17
  artifacts with a disc or all 14 code binaries without one. [AGENTS.md](AGENTS.md)
- [ ] Recheck pixel values and gameplay ticks after GPU, CPU, or RAM changes. Report
  before/after frame times, loads, or peak memory for the metric the change targets.
- [ ] Update the relevant row with evidence. Leave unverified items open and record how
  to reach them. For an unused path, record the command/scene coverage that supports
  that decision. Continue long-play coverage alongside development.
