# Native PS1 compatibility fixes

This ledger separates code fixes already carried forward from behaviors that still need
comparison. A coverage row is not a confirmed bug. Add a fix task only after a repeatable
difference from the USA PS1 build is observed.

## Integrated fixes

The `fix` and `test` commits from `fix/native-renderer-parity` are on this branch.
Native Debug and Release builds pass, with 9/9 CTest checks in each. The PS1 matching
build confirms all 17 outputs match the supplied reference disc; direct gameplay
comparisons remain pending.

| Area | Fixes carried forward |
|---|---|
| Graphics | RGB555 blending and dithering; texture flips and VRAM wrapping; draw area and offsets; line endpoints and rasterization; mask bits, wrapped transfers, clear order, and palette updates; subpixel model geometry, perspective UVs, GTE depth saturation, and model clipping. |
| Audio | XA stop, EOF, and stream handoff; sequence timing from mixed samples; safe queued effects and voice-bank lifetime. |
| Input | Vibration forwarding and stable controller identity during hotplug. |
| Gameplay | Horse/swimming race startup, title name termination, and first PDA frame presentation. |
| Disc and archives | Match archive completion to its request and reject incomplete disc reads. |

Focused probes include GPU pixel and primitive tests, sequence timing, pad rumble, archive
reads, card files, and native startup. Run the affected probes after integration.

## Compare by subsystem

| Area | Route or behavior to compare |
|---|---|
| Graphics and geometry | Dither phase and color, model movement and shared edges, texture landmarks, occlusion, line rasterization, and same-frame VRAM/CLUT reads. Compare logical pixels before window scaling. |
| Audio | XA filtering, end and stream changes; music/effect overlap; SEQ event timing, fades, and loop behavior. Compare at the same game ticks. |
| Input | Button press, release, and hold across menus and scene changes; controller reconnect; rumble requests. |
| Gameplay and timing | Intro, farm transitions, festivals, minigame entry/exit, day/season changes, and update order under repeated inputs. |
| Assets and saves | A_FILE reads, incomplete input, texture relocation, diary save/load, restart, and transfer compatibility. |

## Per-fix record

- Scene/state, input, and configuration that reproduce the mismatch.
- PS1 expected result and native observed result.
- The smallest failing probe or gameplay route.
- Shared code path changed and the targeted check that passes.
- Debug/Release and gameplay routes not verified.

Fix the shared owner of the behavior. Do not add per-scene workarounds, widescreen, new
features, or standalone optimizations. Keep investigation to the evidence needed to prove
the cause and expected result.
