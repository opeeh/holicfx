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

Release candidate 1.0.0, Windows x64 only. Built and checked against OBS **33.0.3** (Direct3D 11, GTX 1650 and GTX 1080 Ti):

- `test/weryfikacja-filtrow.cpp`: 43 pixel-level checks of every filter's output plus StreamFX 0.12 / 0.10 settings
  compatibility (old and new setting formats must render identically).
- `test/soak.cpp`: 10-minute soak with all filters, 1500 create/destroy cycles and resizes; no errors, no hangs, no memory or
  VRAM growth in steady state.
- `pakiet/`: release archive builder and installer with SHA256 verification.

Not verified: looks in the OBS GUI beyond the load check (manual checklist in the release notes), other OBS versions, other
platforms. Known cost: SDF Effects needs about 6 ms per frame at 1080p on a GTX 1650 regardless of width.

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