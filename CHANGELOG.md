# Changelog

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
