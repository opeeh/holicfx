# Building HolicFX (Windows x64)

Requirements: Windows 10/11, Visual Studio 2022 (or Build Tools) with C++, CMake 3.28 or newer (required by OBS 33),
Windows SDK 10.0.20348 or newer, Git and an internet connection (the OBS scripts download their own dependencies on the
first configure).

All commands are for PowerShell. `<R>` is the folder you clone the repository into.

## 1. Get the source

```powershell
git clone https://github.com/opeeh/holicfx.git <R>
git -C <R> submodule update --init third-party/obs-studio third-party/nlohmann-json
```

## 2. Patch OBS (libobs without the UI)

OBS 33.0.3 is built as libobs only (no Qt, no plugins). The patch turns the rest off:

```powershell
git -C <R>\third-party\obs-studio apply <R>\patches\obs-studio-33-libobs-only.patch
```

## 3. Build libobs

```powershell
cmake -S <R>\third-party\obs-studio -B <R>\third-party\obs-studio\build_x64 -G "Visual Studio 17 2022" -A x64 `
  -DENABLE_FRONTEND=OFF -DENABLE_BROWSER=OFF -DENABLE_SCRIPTING=OFF -DENABLE_AJA=OFF -DENABLE_NVENC=OFF `
  -DENABLE_VLC=OFF -DENABLE_VST=OFF -DENABLE_WEBRTC=OFF
cmake --build <R>\third-party\obs-studio\build_x64 --config RelWithDebInfo --target libobs libobs-d3d11
```

Expected result: `<R>\third-party\obs-studio\build_x64\libobs\RelWithDebInfo\obs.dll` and `obs.lib`.

## 4. Build the plugin

```powershell
cmake -S <R> -B <R>\build -G "Visual Studio 17 2022" -A x64
cmake --build <R>\build --config RelWithDebInfo
```

Result: `<R>\build\dist\obs-plugins\64bit\holicfx.dll` and `<R>\build\dist\data\obs-plugins\holicfx\`.

To install a local build in OBS 33 (the new plugin layout, no "legacy location" warning): close OBS, create
`C:\ProgramData\obs-studio\plugins\holicfx\`, copy `holicfx.dll` to `...\holicfx\bin\64bit\` and the contents of
`dist\data\obs-plugins\holicfx\` to `...\holicfx\data\`. Portable OBS does not read that folder; use `obs-plugins\64bit\`
and `data\obs-plugins\holicfx\` there.

To build the release archive and the installer (`setup.exe` needs Inno Setup 6, `winget install JRSoftware.InnoSetup`):

```powershell
powershell -ExecutionPolicy Bypass -File <R>\packageuild-package.ps1 -Version 0.9.0
```

## 5. Headless tests

Copy the test programs from `<R>\build\RelWithDebInfo\` (`holicfx-test.exe`, `holicfx-verify.exe`, `holicfx-soak.exe`)
to the folder with `obs.dll` and `libobs-d3d11.dll` (`<R>\third-party\obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit\`),
because libobs loads its graphics module from the program folder. The OBS dependency folder
(`<R>\third-party\obs-studio\.deps\obs-deps-*-x64\bin`) must be on `PATH`. Then, from that folder:

```powershell
.\holicfx-test.exe <R>\build\dist\obs-plugins\64bit\holicfx.dll <R>\build\dist\data\obs-plugins\holicfx <R>\third-party\obs-studio\build_x64\rundir\RelWithDebInfo\data\libobs
```

The load test loads libobs and `holicfx.dll`, creates every filter on its own and all of them at once, renders frames with
Direct3D 11 and exits with code 0 on success. See the header of each file in `test/` for its arguments.

The README images come from `holicfx-showcase.exe` (same arguments as above, then `<R>\test\showcase.effect` and an
output folder) followed by `python <R>\docs\images\make-images.py <output folder>` (needs Pillow).
