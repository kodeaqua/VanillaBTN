# Native PS1 compatibility roadmap

VanillaBTN runs the USA release of *Harvest Moon: Back to Nature* natively on Windows
x64, using the matching decompilation. The goal is to correct native behavior that
differs from the original game across all subsystems.

## Scope

- Compare the same game state and inputs against the USA PS1 build.
- Fix graphics, audio, input, timing, gameplay, asset-loading, and save differences.
- Use PGXP-style subpixel corrections only where they fix a confirmed projection artifact.
- Do not add widescreen, new game features, visual options, or standalone optimizations.
- Preserve PS1 behavior, original 4:3 presentation, and byte-matching build output.

## Plan

1. **Carry forward proven fixes.** Done: 50 `fix`/`test` commits from
   `fix/native-renderer-parity` are cherry-picked onto this branch. The source fixes and
   their targeted probes are summarized in `NATIVE_FIXES.md`.
2. **Validate the imported baseline.** Native Debug and Release builds pass, with 9/9
   CTest checks in each. The PS1 matching build confirms all 14 code binaries match;
   full disc-output and gameplay route comparisons remain pending.
3. **Fix remaining PS1 differences.** Reproduce one mismatch, record expected and observed
   behavior, change its shared owner, and add or extend one focused check.
4. **Expand route coverage with each fix.** Include graphics, sound, controllers, scene
   transitions, game timing, disc reads, and diary save/load.

## Verification

- Native changes: use separate Windows x64 Debug and Release builds, CTest, and the
  affected gameplay route with a verified USA image.
- Changes under `src/`, `cmake/`, `tools/`, `sdk/`, or `disc/`: run
  `tools/docker_build.sh`; expect 14 code binaries, or all 17 outputs with a disc.
- Current result: all 14 code binaries match. The 17-output check needs a disc and was
  not run here.
- The PS1 check was not available during this update because Docker Desktop and its
  engine were not installed or running in the local environment.
- For every fix, record its reproducer, expected result, passing check, and routes not run.
- Keep CI manual-only. Do not add push or pull-request triggers.

Public distribution remains deferred pending the PsyZ SDK header terms in `NOTICE`.
