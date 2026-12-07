# Changelog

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
