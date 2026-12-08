# HolicFX

**Video effects plugin for OBS Studio 33** — blur, glow and shadow, color grading, custom shaders, 3D transforms.

HolicFX adds video filters to sources and scenes in OBS Studio. It brings the effects known from StreamFX to current OBS 33 builds.

## What's included

Filter IDs (`streamfx-*`) are unchanged, so older scenes can still find them.

- **Blur**: blurs a source.
- **SDF Effects**: glow, shadow and outline.
- **Color Grade**: color correction.
- **Shader**: custom shaders as a filter, a source and a transition, with several passes, 16-bit float (HDR) targets and
  sound input. Ready-made examples are installed with the plugin in `data\examples\shaders`, for example glitch, neon
  glow, picture pulsing to music, pixelate (mosaic), rounded corners, CRT, vignette and swirl.
- **3D Transform**: rotate and move a source in 3D space.
- **Source Mirror**: shows another source again, after all its filters or from a Mirror Point.
- **Mirror Point** (from 0.9.2): a filter that copies the image from its place in the filter chain, see below.
- **Dynamic Mask**: masks driven by another source.
- **Reaction** (from 0.9.3): shakes, color-splits and flashes a source when a stream event (donation, raid, sub) sends
  an impulse, for example from Streamer.bot. See [Impulse and Reaction](#impulse-and-reaction).

## Examples

All images are rendered by HolicFX itself from a procedural test scene (`test/showcase.cpp`).

![Blur](docs/images/blur.png)
![SDF Effects](docs/images/sdf-effects.png)
![Color Grade](docs/images/color-grade.png)
![3D Transform](docs/images/3d-transform.png)

Example shaders from `data\examples\shaders\filter`:

![Shader: glitch](docs/images/shader-glitch.png)
![Shader: neon glow](docs/images/shader-neon-glow.png)
![Shader: audio pulse](docs/images/shader-audio-pulse.png)

## Ready-made looks

Settings that work well on stream. Add the filter with right-click on the source → **Filters** → **+**.

| Look | Source | Filter and settings |
|---|---|---|
| Glowing text | Text (GDI+) | **SDF Effects**: Outer Glow on, Width 16, Sharpness 0, color of your brand; Outline on, Width 3, white. |
| Camera shadow | Camera (cropped or with a mask) | **SDF Effects**: Outer Shadow on, Maximum 24, Offset X 10 and Y 10, black, Alpha 60%. |
| Soft background | Game or screen capture behind the camera | **Blur**: Gaussian, Area, Size 24. Large sizes cost about the same as small ones. |
| Neon logo | Image with a transparent background | **Shader**: `neon-glow.effect`, Radius 24, Intensity 180, Flicker 15. |
| Picture pulsing to music | Camera, logo or overlay | **Shader**: `audio-pulse.effect`, Audio Source: *Desktop Audio*, React to: Bass, Zoom 6%. |
| Screen shake on a donation | Game capture, camera or the whole scene (add it as a nested scene) | **Reaction**: Channels `donate`, Amplitude 12, Frequency 14, Rotation 1.5, Color split 6, Flash 25%. Trigger it from Streamer.bot, see below. |
| Glitch on a scene change | Any source (use as a short filter on a hotkey) | **Shader**: `glitch.effect`, Strength 60, Changes per second 12. |

## Mirror Point

*From version 0.9.2.* Mirror Point is a filter that copies the image from its place in the filter chain of a source. It
does not flip the image: "mirror" means a copy, as in Source Mirror.

Use it when you need one source twice, once with all its effects and once without some of them. For example a camera
with a removed background and a color grade, and a second copy without the grade for a small window in the corner.

1. Open the filters of the source and add **Mirror Point** where you want to take the image. Filters above it are
   applied, filters below it are not.
2. Give the filter a name you will recognize, for example *Camera before grade*.
3. Add a **Source Mirror** source, pick the source in **Source**, then the point in **Mirror Point**.

Without a point Source Mirror shows the image after all filters, as before, so older scenes need no changes.

- **Delay for mirrors** (0 to 60 frames) makes the copies show the image later; the source itself is not delayed. Each
  frame of delay keeps one full-size image in video memory (about 8 MB at 1080p).
- Sound: with **Enable Audio** on, the mirror plays the sound as it is at the point. This works for sources with both
  picture and sound (media, browser, capture card); OBS adds video filters only to sources that have a picture.
- The filters above the point run once per frame, however many mirrors show it.
- Renaming the point is fine, the mirror follows it. A deleted or disabled point leaves the mirror empty; a point added
  again under the same name is found again.
- A loop (the point's own mirror used above the point, for example as a Dynamic Mask input) does not hang OBS. That
  input stays empty instead.
- A copy of the source (for example from duplicating a scene with copies of its sources) gets its own point.

## Impulse and Reaction

*From version 0.9.3.* Stream events can trigger effects in OBS. An **impulse** is sent on a named **channel** (for
example `donate`, `raid`, `sub`, `gift`, `follow`) with a strength (0 to 2, default 1) and a duration (100 to 5000 ms,
default 1000). Everything that listens to that channel reacts at once, in every scene; nothing has to be set up per
scene. A new impulse on a channel restarts it.

**Reaction filter.** Add **Reaction** to any source (a game capture, the camera, an overlay, or a nested scene to shake
everything). In **Channels** enter one or more channels separated by commas, or `*` for all. During an impulse it:

- shakes the source: **Amplitude** in px, **Frequency** (how many times a second it changes direction), **Rotation** in
  degrees;
- moves the red and blue channels apart by **Color split** px;
- mixes the source towards the **Flash** color by **Strength**;
- fades all of this over the impulse with the **Fade** curve: *Smooth* (fast, then softly), *Linear*, or *Hold, then
  fade* (full strength until the last 15%).

All values are for strength 1; strength 2 doubles them. Without an impulse the filter is skipped and costs nothing, so
it can stay on many sources. **Test impulse** in the filter settings sends an impulse (strength 1, 1.5 s) on the
filter's channels, so you can tune it without a real donation.

**From Streamer.bot.** HolicFX registers the obs-websocket vendor `holicfx` with the request `impuls`. In the action
for the event (for example *Twitch → Cheer* or a tip service), add the sub-action **OBS → Raw** with:

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "holicfx",
    "requestType": "impuls",
    "requestData": { "kanal": "donate", "sila": 1, "czas_ms": 1500 }
  }
}
```

Use one action per event and change `kanal` (`raid`, `sub`, `gift`, `follow`), `sila` and `czas_ms` to taste.
Streamer.bot variables work inside the JSON, so a bigger donation can shake harder, for example
`"sila": %impulseStrength%` set by an earlier sub-action. From a C# sub-action the same call is:

```csharp
CPH.ObsSendRaw("CallVendorRequest",
    "{\"vendorName\":\"holicfx\",\"requestType\":\"impuls\",\"requestData\":{\"kanal\":\"raid\",\"sila\":2,\"czas_ms\":3000}}");
```

The response contains `"ok": true` and the values used (after limiting them to their ranges), or `"ok": false` and an
`error`. obs-websocket must be enabled in OBS (**Tools → WebSocket Server Settings**); HolicFX also loads without it,
then only the **Test impulse** button and the libobs procedure `holicfx_impuls` (for scripts) can send impulses.
The OBS log line `obs-websocket vendor 'holicfx' registered` confirms that the vendor is ready.

**In your own shader.** A `float` uniform with a `kanal` annotation gets the channel's impulse every frame:

```hlsl
uniform float Impulse<string kanal = "donate";>;   // several: "donate, raid"
```

It is the strength times the part of the impulse that is left: from 1 at the start down to 0 at the end (capped at 1),
and 0 without an impulse. It does not appear in the settings. `impulse-punch.effect` in `data\examples\shaders\filter`
zooms in and lights up the edges on `donate`, twice as strong on `raid`.

## Writing a shader

A shader is an OBS effect file (`.effect`, HLSL-like). Choose it in the **Shader** filter, source or transition and pick
a technique. Every `uniform` that is not provided automatically becomes a setting; the annotations `name`,
`field_type = "slider"`, `minimum`, `maximum`, `step` and `scale` describe it (see the files in `data\examples\shaders`).
Changes to the file are picked up while OBS runs.

Provided automatically when the shader declares them:

| Uniform | What it holds |
|---|---|
| `float4x4 ViewProj` | Projection, use it in the vertex shader. |
| `texture2d InputA`, `InputB` | The filtered source (filter), the two scenes (transition). |
| `float4 Time` | x: seconds since start, y: seconds in the current second, z: whole seconds, w: random. |
| `float4 ViewSize` | Width and height of the output, and their inverses. |
| `float4 InputASize`, `InputBSize` | Width, height, 1/width, 1/height of the inputs. |
| `texture2d PassInput`, `float4 PassInfo` | Several passes, see below. PassInfo x: index of the pass, y: number of passes. |
| `texture2d PreviousOutput` | The last frame this shader produced (trails, echoes, counters). |
| `float4 RenderInfo` | x: 1 when the shader renders in 16-bit float, y: SDR white level in nits, z: 1 when OBS works in HDR. |
| `texture2d AudioSpectrum`, `float4 AudioLevels`, `float4 AudioInfo` | Sound, see below. |
| `float X<string kanal = "donate";>` | Impulse of that channel, 1 down to 0, see [Impulse and Reaction](#impulse-and-reaction). |

**Several passes.** When a technique has more than one `pass` and the shader declares `texture2d PassInput`, the passes
run one after another and each pass reads the result of the previous one through `PassInput` (the first pass reads the
input). `InputA` stays the original picture in every pass. Shaders without `PassInput` behave as before.
`neon-glow.effect` is a short example: the first pass blurs sideways, the second up and down.

**HDR.** Set **Render Format** to *16-bit float (RGBA16F, HDR)* in the shader settings to render in 16-bit float. Values above 1 then survive
between passes and frames (bright glows, light accumulation); the default *8-bit (RGBA)* is 8 bits per channel as before.

**Sound.** Choose **Audio Source** in the shader settings: *(this source)* for the source the filter is on, or any other
source with sound (Desktop Audio, a microphone, a media source). The shader then gets:

- `AudioLevels`: x overall, y bass (30–250 Hz), z mid (250–2000 Hz), w treble (2–16 kHz), each 0 to 1;
- `AudioSpectrum`: a 64×1 texture, one value 0 to 1 per band, bands spaced evenly in log frequency from 30 Hz to 16 kHz;
- `AudioInfo`: x number of bands, y 1 while sound is arriving, z sample rate.

0 means −60 dB or quieter and 1 means full scale. Values rise at once and fall back over about 0.15 s. A minimal shader
that brightens the picture with the bass:

```hlsl
uniform float4x4 ViewProj<bool automatic = true;>;
uniform texture2d InputA<bool automatic = true;>;
uniform float4 AudioLevels;

sampler_state def_sampler { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct VertData { float4 pos : POSITION; float2 uv : TEXCOORD0; };

VertData VSDefault(VertData v) { v.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); return v; }

float4 PSBass(VertData v) : TARGET
{
	float4 c = InputA.Sample(def_sampler, v.uv);
	return float4(c.rgb * (1.0 + AudioLevels.y), c.a);
}

technique Draw { pass { vertex_shader = VSDefault(v); pixel_shader = PSBass(v); } }
```

To read one band: `AudioSpectrum.Sample(point_sampler, float2((band + 0.5) / AudioInfo.x, 0.5)).r`. See
`audio-pulse.effect` for a complete example with a spectrum bar.

## Install

1. Download `holicfx-0.9.3-windows-x64-obs33-setup.exe` from [Releases](https://github.com/opeeh/holicfx/releases).
2. Close OBS and run the installer. No administrator rights are needed.
3. Start OBS, right-click a source, choose **Filters** and add an effect from **Effect Filters**.

Windows may show "Windows protected your PC" because the installer is not code-signed yet. Click **More info**, then
**Run anyway**. To uninstall, use **Settings → Apps → HolicFX**.

Portable OBS: download the `.zip` instead and follow `README.txt` inside it.

Requirements: Windows 10/11 x64 and OBS Studio 33 (tested on 33.0.3). Back up your scene collection before first use.

## Status

**0.9.3 is a pre-release.** It is Windows x64 only and is built and tested against OBS **33.0.3** with Direct3D 11
(GeForce GTX 1650 and GTX 1080 Ti;
performance also measured on an RTX 4070 SUPER).

- Every filter is checked at the pixel level (114 checks), including StreamFX 0.10 / 0.12 settings compatibility.
- A 10-minute soak test with all filters, 1500 create/destroy cycles and resizes shows no errors, hangs or memory growth.
- Blur, SDF Effects, Color Grade and 3D Transform were checked in a real OBS 33.0.3 window.
- Reaction (triggered through obs-websocket) and Mirror Point were checked in a real OBS 33.0.3 on a GTX 1650 stream PC.

Known limitations:

- **SDF Effects is the heaviest filter on entry-level GPUs**: a 256 px glow on a full 1080p source takes about 3 ms per
  frame on a GTX 1650 (under 1 ms on a GTX 1080 Ti). Narrower effects and smaller sources cost less.
- Rotational and Zoom blurs at 256 px take about 2 ms per frame on a GTX 1650.
- Not tested: other OBS versions, AMD and Intel GPUs, OpenGL, macOS and Linux.

Version 1.0 will match the filters of the current StreamFX. See [CHANGELOG.md](CHANGELOG.md).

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
