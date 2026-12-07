# Changelog

## Unreleased

Version 0.10.0. No settings migration: existing scenes keep their values and look the same.

### Changed
- SDF Effects computes its distance field with Jump Flooding: about log2(range) passes per frame (8 for 256 px), where the
  range follows the enabled effects. Wide glows, shadows and outlines are complete on the first frame instead of growing
  over many frames. Shadow ranges, glow widths and outline width and offset now go up to 256 px.
- Blur (Box, Box Linear, Gaussian, Gaussian Linear) takes any size from 0 to 256 px in steps of 0.01, and the blur grows
  smoothly between whole sizes. Size 0 draws the source unchanged. Kernel weights are computed in the shader instead of
  coming from tables, and one bilinear read covers two taps.
- Wide Area and Directional blurs run on a copy of the source shrunk 2 to 16 times and are scaled back up, so their
  cost stays almost flat with the size. On a GTX 1080 Ti at 1080p a 64 px Gaussian went from 3.3 ms to about 0.1 ms.

### Known limitations
- SDF Effects costs more as the widest enabled effect grows: on a GTX 1080 Ti at 1080p about 0.35 ms at 4 px, 0.6 ms at
  16 px and 1.2 ms at 256 px (0.9.0: 1.4 ms for any width, but wide effects needed many frames to appear).
- Rotational and Zoom blurs still read every tap at full size, so their cost grows with the size.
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
