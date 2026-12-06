# Budowanie HolicFX (Windows x64)

Wymagania: Windows 10/11, Visual Studio 2022 (lub Build Tools) z C++, CMake 3.28+ (wymóg OBS 33), Windows SDK 10.0.20348 lub nowszy, Git, dostęp do internetu
(skrypty OBS pobierają własne zależności przy pierwszej konfiguracji).

Wszystkie polecenia w PowerShell. `<R>` to katalog, do którego sklonujesz repozytorium.

## 1. Pobranie

```powershell
git clone https://github.com/<konto>/holicfx.git <R>
git -C <R> submodule update --init third-party/obs-studio third-party/nlohmann-json
```

## 2. Łatka OBS (libobs bez interfejsu)

OBS 33.0.3 jest budowany tylko jako libobs (bez Qt i wtyczek). Łatka wyłącza resztę:

```powershell
git -C <R>\third-party\obs-studio apply <R>\patches\obs-studio-33-libobs-bez-ui.patch
```

## 3. libobs

```powershell
cmake -S <R>\third-party\obs-studio -B <R>\third-party\obs-studio\build_x64 -G "Visual Studio 17 2022" -A x64 `
  -DENABLE_FRONTEND=OFF -DENABLE_BROWSER=OFF -DENABLE_SCRIPTING=OFF -DENABLE_AJA=OFF -DENABLE_NVENC=OFF `
  -DENABLE_VLC=OFF -DENABLE_VST=OFF -DENABLE_WEBRTC=OFF
cmake --build <R>\third-party\obs-studio\build_x64 --config RelWithDebInfo --target libobs libobs-d3d11
```

Oczekiwany wynik: `<R>\third-party\obs-studio\build_x64\libobs\RelWithDebInfo\obs.dll` i `obs.lib`.

## 4. Wtyczka

```powershell
cmake -S <R> -B <R>\build -G "Visual Studio 17 2022" -A x64
cmake --build <R>\build --config RelWithDebInfo
```

Wynik: `<R>\build\dist\obs-plugins\64bit\holicfx.dll` oraz `<R>\build\dist\data\obs-plugins\holicfx\`.
Instalacja w OBS 33 (nowy układ wtyczek, bez ostrzeżenia o „starym miejscu”): utwórz `C:\ProgramData\obs-studio\plugins\holicfx\`,
skopiuj `holicfx.dll` do `...\holicfx\bin\64bit\`, a zawartość `dist\data\obs-plugins\holicfx\` do `...\holicfx\data\`.
Zamknij OBS przed kopiowaniem. Wersja portable OBS tego katalogu nie czyta; tam użyj `obs-plugins\64bit\` i `data\obs-plugins\holicfx\`.
Wtyczka jest budowana i sprawdzona na OBS 33.0.3; inne wersje OBS nie były testowane.

## 5. Test bez okna

Skopiuj `<R>\build\RelWithDebInfo\holicfx-test.exe` do katalogu z `obs.dll` i `libobs-d3d11.dll` (`<R>\third-party\obs-studio\build_x64\rundir\RelWithDebInfo\bin\64bit\`),
bo libobs ładuje moduł graficzny z katalogu programu. Katalog zależności OBS (`<R>\third-party\obs-studio\.deps\obs-deps-*-x64\bin`)
musi być w `PATH`. Potem, z tego katalogu:

```powershell
.\holicfx-test.exe <R>\build\dist\obs-plugins\64bit\holicfx.dll <R>\build\dist\data\obs-plugins\holicfx <R>\third-party\obs-studio\build_x64\rundir\RelWithDebInfo\data\libobs
```

Test ładuje libobs i `holicfx.dll`, tworzy każdy filtr osobno i wszystkie naraz, renderuje klatki (Direct3D 11) i kończy się
kodem 0 przy powodzeniu (ostatnia linia: `Koniec. Bledy w logu: 0`). Szczegóły: nagłówek `test/test-ladowania.cpp`.
