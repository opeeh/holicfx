HolicFX - video effects for OBS Studio 33 (Windows x64)
=======================================================

Filters: Blur, SDF Effects (glow, shadow, outline), Color Grade, Shader (filter, source, transition),
3D Transform, Source Mirror, Dynamic Mask.

Requirements: Windows 10/11 x64, OBS Studio 33 (tested on 33.0.3).

Install
1. Close OBS.
2. Extract this archive to any folder.
3. Double-click install.bat. It checks the SHA256 checksums and copies the plugin to
   C:\ProgramData\obs-studio\plugins\holicfx (no administrator rights needed).
4. Start OBS. Right-click a source -> Filters -> "+" under "Effect Filters".
   Help -> Log Files -> View Current Log should contain "[HolicFX] Loaded Version".

Portable OBS: copy plugins\holicfx\bin\64bit\holicfx.dll to obs-plugins\64bit\ and the contents of
plugins\holicfx\data\ to data\obs-plugins\holicfx\.

Uninstall: close OBS and double-click uninstall.bat.

This is a pre-release (0.9). Back up your scene collection before first use
(Scene Collection -> Export).

HolicFX is a modified fork of StreamFX, licensed GPLv2 or later. See LICENSE and NOTICE.md.
Report problems: https://github.com/opeeh/holicfx/issues
