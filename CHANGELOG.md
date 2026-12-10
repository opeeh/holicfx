# Changelog

## 0.9.3 (pre-release)

Impulse: stream events (a donation, a raid, a sub) can trigger effects in OBS from outside, for example from a
Streamer.bot action. No settings migration: existing scenes look the same. Gaussian blurs are faster, and effect files
left over from another version no longer crash OBS.

### Added
- **Impulse** channels. An impulse has a channel name (`donate`, `raid`, `sub`...), a strength from 0 to 2 (default 1)
  and a duration from 100 to 5000 ms (default 1000). A new impulse on a channel restarts it. Every filter and shader
  listening to the channel reacts, in every scene, with nothing to set up per scene.
- obs-websocket vendor **`holicfx`** with the request **`impuls`**: `CallVendorRequest` with
  `{"kanal": "donate", "sila": 1.5, "czas_ms": 2000}` (English keys `channel`, `strength`, `duration_ms` work too).
  The response echoes the values used, or `"ok": false` and an `error` text. obs-websocket is optional: the plugin talks
  to it only through the libobs proc handler, so without it HolicFX loads as before and logs one line.
- libobs procedure **`holicfx_impuls(in string kanal, in float sila, in int czas_ms, out bool ok)`** on the global proc
  handler, for scripts and other plugins.
- **Reaction** filter (`streamfx-filter-reaction`, written for HolicFX). Listens to one or more channels (`*` for all)
  and, for the length of an impulse, shakes the source (amplitude in px, frequency, rotation), pulls the red and blue
  channels apart and flashes it in a chosen color, fading with a Smooth, Linear or Hold curve. All instances on a channel
  move the same way. Without an impulse the filter is skipped, so it costs nothing. A **Test impulse** button in its
  settings triggers its channels (strength 1, 1.5 s) without Streamer.bot.
- **Shader**: a `float` uniform with a `kanal` (or `channel`) annotation, for example
  `uniform float Impulse<string kanal="donate";>;`, gets the impulse of that channel every frame: strength times the
  remaining part of the impulse, from 1 down to 0 (capped at 1). It is not shown as a setting. Several channels can be
  listed, separated by commas.
- Example shader `impulse-punch.effect`: a short zoom and glowing edges on `donate`, twice as strong on `raid`.
- 16 new checks in `test/verify-filters.cpp`: the image before, during and after an impulse for shake, color
  split and flash, strength 0, an impulse on another channel, four instances in one scene, a channel list, the shader
  value and the example shader.

### Changed
- **Blur**: Gaussian and Gaussian Linear area blurs switch to the half-size copy from a reach of 12 texels instead of
  24, which the soft edge of a Gaussian hides (at most 3.6/255 against the full-size result on sharp test edges). The
  kernel on the smaller copy gives up the blur that shrinking and scaling back add, so the size slider has no jump where
  the copy takes over. GTX 1080 Ti, 1080p: Gaussian Linear 16 px 0.28 -> 0.09 ms, Gaussian 16 px 0.12 -> 0.07 ms;
  GTX 1650: Gaussian Linear 12.5-16 px 1.3 -> 0.35 ms (0.9.0: 0.8-1.0 ms).
- **Build**: `holicfx.dll` records only the debug symbol file name (`holicfx.pdb`), not the folder it was built in
  (0.9.0 and 0.9.1 carried the full build path).

### Fixed
- An effect file from another HolicFX version (a plugin update with old files left behind, or the other way round)
  crashed OBS on the first frame of SDF Effects or Blur. Now the filter logs one line naming what is missing
  ("... does not match this version of HolicFX ... Reinstall HolicFX") and leaves the source unchanged. A parameter an
  effect file lacks throws an error the filter catches, instead of reading through a null pointer.
- Blur: Box Rotational and Box Zoom without a loaded effect showed an empty image instead of the source.

### Tests
- `test/verify-filters.cpp` (117 checks): runs itself on a copy of the data folder with an SDF technique and a blur
  parameter removed, and checks that it does not crash, that SDF and Blur leave the source unchanged and that the
  mismatch is logged; checks that Gaussian blurs grow smoothly where the half-size copy starts.
- `test/showcase.cpp`: a 200 px glow image (`logo-sdf-wide`) for comparing the distance field between builds.

### Known limitations
- The shake moves the image inside the source's own size: the part moved past the edge is cut off and the uncovered
  part is transparent.
- An impulse value is the same for every filter on the channel; there is no queue (a second donation during the first
  restarts the effect).
- The Reaction flash looks stronger than its percentage on dark sources (40% turns a dark background almost grey).
  Keep it low, or at 0 for shake and color split only.
- SDF Effects: a 256 px glow on a full 1080p source still takes about 3.0 ms on a GTX 1650. Four attempts to cut the
  full-size passes (a lighter or wider refine, fewer steps, cheaper edge tests) were slower or lost accuracy.
- Box Linear at 12.5-16 px stays a little slower than in 0.9.0 (GTX 1080 Ti 16 px: 0.23 -> 0.28 ms); a box loses
  visible detail on the half-size copy (up to 9/255), so it keeps the full size up to 24 texels.

## 0.9.2 (not released on its own; included in 0.9.3)

Mirror Point: a copy of the image from any place in the filter chain. No settings migration: existing scenes look the
same.

### Added
- **Mirror Point** filter (`streamfx-filter-mirror-point`, written for HolicFX). Placed anywhere in the filter chain of
  a source, it publishes the image (and the sound) at that place under the filter's name and passes the image on
  unchanged. The description in its settings says it copies the image and does not flip it.
- **Source Mirror**: new **Mirror Point** setting with the points of the chosen source. With no point selected (the
  default, and all older scenes) it shows the image after all filters, exactly as before.
- Mirror Point: **Delay for mirrors**, 0 to 60 frames, for the mirrors only; the source is not delayed.
- Mirror Point captures once per video frame. The filters above it run once per frame however many mirrors show it,
  and a mirror rendered before its source (or with the source not shown anywhere) renders the source off screen once.
- Sound at the point reaches a Source Mirror with **Enable Audio** on (for sources with picture and sound; libobs adds
  video filters only to sources with a picture).
- A loop through a point (its own mirror used above it in the chain, which libobs cannot detect) is stopped by the point
  and the mirror instead of hanging OBS. Renaming the point keeps the mirror on it and saves the new name; a deleted
  or disabled point leaves the mirror empty, and a point added again under the same name is found again.
- 13 new pixel and sound checks for Mirror Point and Source Mirror in `test/verify-filters.cpp`.

### Known limitations
- If a mirror is drawn before its source in a frame, the filters below the point run twice in that frame (once off
  screen). Filters with frame-to-frame state below a point (a shader using `PreviousOutput`) then advance twice.
- Spout2 output (sending the point's image to other programs) is not included. The Spout2 SDK is BSD-2-Clause, but
  sharing OBS's Direct3D 11 texture with it needs its own work and testing with a receiving program; planned as a
  separate step.
- Tested with libobs in the automated checks only, not yet in an OBS window.

## 0.9.1 (pre-release)

Faster SDF Effects and blurs, a lighter 3D Transform, and shaders with several passes, HDR and sound input.
No settings migration: existing scenes keep their values and look the same.

### Changed
- SDF Effects computes its distance field with Jump Flooding: about log2(range) passes per frame (8 for 256 px), where the
  range follows the enabled effects. Wide glows, shadows and outlines are complete on the first frame instead of growing
  over many frames. Shadow ranges, glow widths and outline width and offset now go up to 256 px.
- Blur (Box, Box Linear, Gaussian, Gaussian Linear) takes any size from 0 to 256 px in steps of 0.01, and the blur grows
  smoothly between whole sizes. Size 0 draws the source unchanged. Kernel weights are computed in the shader instead of
  coming from tables, and one bilinear read covers two taps.
- Wide Area and Directional blurs run on a copy of the source shrunk 2 to 16 times and are scaled back up, so their
  cost stays almost flat with the size. On a GTX 1080 Ti at 1080p a 64 px Gaussian went from 3.3 ms to about 0.1 ms.
- Rotational and Zoom blurs above 24 px run in two passes: a short even blur, then the full kernel read every few taps
  with weights summed per step. The result matches the one-pass blur, and the cost stays almost flat with the size:
  on a GTX 1080 Ti at 1080p a 256 px Rotational Gaussian went from 2.1 ms to 0.7 ms.
  The 256 px Zoom Box blur went from 1.6 ms to 0.5 ms.
- SDF Effects runs the long Jump Flooding steps for ranges above 16 px on a field of half the size (each texel stands for
  a 2x2 block, and mixed blocks keep thin lines), then moves the result to full size and corrects it with steps of 4, 2
  and 1 texels. The state takes 4 bytes per texel instead of 8, and the distance field 16-bit floats instead of 32-bit.
  The result differs from the full-size search by at most 8 of 255 levels. On a GTX 1080 Ti at 1080p a 256 px glow went
  from 1.18 ms to 0.87 ms, a 64 px one from 1.08 ms to 0.78 ms.
- 3D Transform instances share their shaders, mipmap generator and render targets through one pool instead of each
  holding its own full-size copies. Look and settings are unchanged.
  With 8 instances at 1080p, video memory fell by about 7 MB per instance (one full-size render target).

### Added
- Shader: techniques with several passes. When the shader declares `texture2d PassInput`, every pass reads the result of
  the previous one; `float4 PassInfo` holds the pass index and count. Shaders without `PassInput` work as before.
- Shader: **Render Format** setting, 8-bit (RGBA, default) or 16-bit float (RGBA16F) for HDR values between passes.
- Shader: `texture2d PreviousOutput`, the last frame the shader produced.
- Shader: size and format metadata, `float4 InputASize`, `InputBSize` (width, height and their inverses) and
  `float4 RenderInfo` (16-bit float target, SDR white level, HDR color space).
- Shader: **Audio Source** setting and sound input: `float4 AudioLevels` (overall, bass, mid, treble),
  `texture2d AudioSpectrum` (64 bands from 30 Hz to 16 kHz) and `float4 AudioInfo`. The analysis (FFT of 2048
  samples) is HolicFX's own. README.md shows how to write a shader that reacts to sound.
- Example shaders `glitch.effect`, `neon-glow.effect` (two passes) and `audio-pulse.effect` (reacts to music, with an
  optional spectrum bar) in `examples/shaders/filter`, with before/after images in README.md.
- README.md: ready-made looks for streamers (glowing text, camera shadow, neon logo, music pulse) and a section on
  writing shaders.

### Fixed
- 3D Transform with **Mipmapping** on drew the source untransformed: a power-of-two check inherited from StreamFX
  0.12 was wrong, so the mipmapped texture was never created. The filter now transforms and mipmaps as intended.

### Known limitations
- SDF Effects costs more as the widest enabled effect grows: on a GTX 1080 Ti at 1080p about 0.4 ms at 4 px, 0.66 ms at
  16 px, 0.78 ms at 64 px and 0.87 ms at 256 px (0.9.0: 1.6 ms for any width, but wide effects needed many frames to
  appear). On a GTX 1650 a 256 px glow on a full 1080p source takes about 3.0 ms (0.9.0: 5.8 ms).
- Windows x64 and Direct3D 11 only. Tested on OBS 33.0.3 with NVIDIA GPUs only.

## 0.9.0 (pre-release)

First public release of HolicFX, a fork of the last public StreamFX source (0.12.0b366) for OBS Studio 33.

### Included
- Video filters: Blur, SDF Effects (glow, shadow, outline), Color Grade, Shader (filter, source and transition),
  3D Transform, Source Mirror and Dynamic Mask.
- Filter IDs and settings keys are the same as in StreamFX 0.12, so scenes made with StreamFX can find their filters.
- New example shader `examples/shaders/filter/pixelate.effect`: a square mosaic set by Columns and Rows, for example to
  censor a camera or a game. The older `pixelation.effect` stays for pixelating only a part of the source.
- Windows installer (`setup.exe`) for the OBS 33 plugin layout in `C:\ProgramData\obs-studio\plugins`, with an entry in
  Apps for uninstalling. A `.zip` with `install.bat` is available for portable OBS and manual installs.

### Fixed (compared with StreamFX 0.12.0b366)
- Gaussian Linear blur had no effect, because its shader did not compile.
- Old blur settings lost the blur type during migration.

### Removed
- The Qt settings UI, the updater, the FFmpeg encoders and the NVIDIA features (OBS 33 has its own).

### Known limitations
- SDF Effects costs about 6 ms per frame for a full 1080p source on a GeForce GTX 1650.
- Windows x64 and Direct3D 11 only. Tested on OBS 33.0.3 with NVIDIA GPUs only.
