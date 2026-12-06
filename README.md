# HolicFX

**Video effects plugin for OBS Studio 33** — blur, glow and shadow, color grading, custom shaders, 3D transforms.

HolicFX adds video filters to sources and scenes in OBS Studio. It exists so the effects known from StreamFX keep working in
current OBS 33 builds.

## What's included

Filter IDs (`streamfx-*`) are unchanged, so older scenes can still find them.

- **Blur**: blurs a source.
- **SDF Effects**: glow, shadow and outline.
- **Color Grade**: color correction.
- **Shader**: custom shaders as a filter, a source and a transition.
- **3D Transform**: rotate and move a source in 3D space.
- **Source Mirror**: mirrors another source.
- **Dynamic Mask**: masks driven by another source.

## Status

Early test version, Windows x64 only. Built and checked against OBS **33.0.3**: the plugin loads and renders its filters in a
headless test (`test/test-ladowania.cpp`, Direct3D 11).

Not verified: running inside the OBS GUI from this repository, old StreamFX scene collections, other OBS versions and other
platforms. There is no installer and there are no release binaries yet.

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

GPLv3 or later. See [LICENSE](LICENSE), [NOTICE.md](NOTICE.md) and [AUTHORS.md](AUTHORS.md).

The StreamFX artwork and logo (`media/` in the original, CC BY-NC-SA) are not in the current tree but remain in the inherited
git history. Rewrite the history before making this repository public.