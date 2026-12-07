# HolicFX

**Video effects plugin for OBS Studio 33** — blur, glow and shadow, color grading, custom shaders, 3D transforms.

HolicFX adds video filters to sources and scenes in OBS Studio. It brings the effects known from StreamFX to current OBS 33 builds.

## What's included

Filter IDs (`streamfx-*`) are unchanged, so older scenes can still find them.

- **Blur**: blurs a source.
- **SDF Effects**: glow, shadow and outline.
- **Color Grade**: color correction.
- **Shader**: custom shaders as a filter, a source and a transition. Ready-made examples are installed with the plugin
  in `data\examples\shaders`, for example pixelate (mosaic), rounded corners, CRT, vignette and swirl.
- **3D Transform**: rotate and move a source in 3D space.
- **Source Mirror**: mirrors another source.
- **Dynamic Mask**: masks driven by another source.

## Examples

All images are rendered by HolicFX itself from a procedural test scene (`test/showcase.cpp`).

![Blur](docs/images/blur.png)
![SDF Effects](docs/images/sdf-effects.png)
![Color Grade](docs/images/color-grade.png)
![3D Transform](docs/images/3d-transform.png)

## Install

1. Download `holicfx-0.9.0-windows-x64-obs33-setup.exe` from [Releases](https://github.com/opeeh/holicfx/releases).
2. Close OBS and run the installer. No administrator rights are needed.
3. Start OBS, right-click a source, choose **Filters** and add an effect from **Effect Filters**.

Windows may show "Windows protected your PC" because the installer is not code-signed yet. Click **More info**, then
**Run anyway**. To uninstall, use **Settings → Apps → HolicFX**.

Portable OBS: download the `.zip` instead and follow `README.txt` inside it.

Requirements: Windows 10/11 x64 and OBS Studio 33 (tested on 33.0.3). Back up your scene collection before first use.

## Status

**0.9.0 is a pre-release.** It is Windows x64 only and is built and tested against OBS **33.0.3** with Direct3D 11
(GeForce GTX 1650 and GTX 1080 Ti;
performance also measured on an RTX 4070 SUPER).

- Every filter is checked at the pixel level (43 checks), including StreamFX 0.10 / 0.12 settings compatibility.
- A 10-minute soak test with all filters, 1500 create/destroy cycles and resizes shows no errors, hangs or memory growth.
- Blur, SDF Effects, Color Grade and 3D Transform were checked in a real OBS 33.0.3 window.

Known limitations:

- **SDF Effects is heavy on entry-level GPUs**: about 6 ms per frame for a full 1080p source on a GTX 1650 (about 1 ms on an
  RTX 4070 SUPER), regardless of the glow width. Smaller sources cost proportionally less.
- Large Gaussian and Box blurs (32 px and more) cost 1 to 3 ms per frame on a GTX 1080 Ti.
- Not tested: other OBS versions, AMD and Intel GPUs, OpenGL, macOS and Linux.

Making SDF Effects and the large blurs faster is the goal for 1.0. See [CHANGELOG.md](CHANGELOG.md).

## Reporting a problem

Open an [issue](https://github.com/opeeh/holicfx/issues/new/choose) and attach your OBS log
(**Help → Log Files → Upload Current Log File** in OBS).

## Building

See [BUILDING.md](BUILDING.md).

---

## Based on StreamFX

HolicFX is a modified fork of [StreamFX](https://github.com/Vhonowslend/StreamFX-Public) by Michael Fabian "Xaymar" Dirks and
contributors. It is based on StreamFX's last public open-source code from October 2023 (`0.12.0b366`). The Qt UI, the updater,
the FFmpeg encoders and the NVIDIA features (OBS 33 ships its own) were removed, and the rest was adapted to OBS 33.

HolicFX is not an official StreamFX release, is not affiliated with its author, and contains no code from StreamFX's paid
releases.

## License

GPLv2 or later. See [LICENSE](LICENSE), [NOTICE.md](NOTICE.md) and [AUTHORS.md](AUTHORS.md).
