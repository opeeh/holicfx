# Notice

HolicFX is a modified version of **StreamFX** (https://github.com/Vhonowslend/StreamFX-Public, formerly
https://github.com/Xaymar/obs-StreamFX), Copyright (C) 2017-2023 Michael Fabian "Xaymar" Dirks and contributors.

## License

HolicFX is distributed under the GNU General Public License, version 2 or (at your option) any later version.
The full text of GPL version 2 is in [LICENSE](LICENSE).

StreamFX states that it is GPLv2 when built without Qt and GPLv3 when built with Qt
(upstream commit `5a3954ae`, "project: Fix License, License headers and Copyright information"). HolicFX contains no Qt code
and does not link against Qt, so the GPLv2 terms apply.

## Origin

Base: the public StreamFX source, branch `root`, commit `99352c80` (`git describe`: `0.12.0b366-1-g99352c80`).
The upstream history is preserved in this repository; HolicFX changes are separate commits on top of it.

Main changes from the original: a new `CMakeLists.txt` (the original is kept as `CMakeLists.streamfx-oryginal.txt`),
building only the video filters against libobs from OBS Studio 33.0.3 (patch `patches/obs-studio-33-libobs-bez-ui.patch`),
fixes in `source/gfx/gfx-mipmapper.cpp`, `source/obs/gs/gs-mipmapper.cpp`, `source/plugin.cpp`,
`data/effects/blur/gaussian-linear.effect` and the blur settings migration, and tests in `test/`. The Qt UI, the updater, the
FFmpeg encoders, the NVIDIA components, the media files and the original CI configuration were removed.

HolicFX contains no code and no binaries from the paid (Patreon) releases of StreamFX.

## Third-party components

Third-party libraries keep their own licenses: `third-party/` (nlohmann/json under MIT; GLAD and Khronos headers, see the
file headers) and OBS Studio (GPLv2 or later, as a submodule).

The StreamFX artwork and logo (`media/` in the original, CC BY-NC-SA 4.0) are not part of HolicFX. They remain only in the
inherited upstream git history, under their original license.
