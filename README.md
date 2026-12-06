# HolicFX

**Efekty wideo dla OBS Studio 33** — rozmycie, blask i cień, korekcja kolorów, własne shadery, transformacje 3D.
**Video effects plugin for OBS Studio 33** — blur, glow and shadow, color grading, custom shaders, 3D transforms.

---

## Po polsku

HolicFX to wtyczka do OBS Studio, która dodaje filtry wideo do źródeł i scen. Powstała, żeby efekty znane ze StreamFX
dalej działały w aktualnym OBS 33.

Co dostajesz (identyfikatory filtrów `streamfx-*` zostały bez zmian, więc stare sceny mogą je odnaleźć):

- **Blur** — rozmycie źródła,
- **SDF Effects** — blask, cień i obrys,
- **Color Grade** — korekcja kolorów,
- **Shader** — własne shadery jako filtr, źródło i przejście,
- **3D Transform** — obracanie i przesuwanie źródła w przestrzeni 3D,
- **Source Mirror** — lustrzane odbicie innego źródła,
- **Dynamic Mask** — maski sterowane innym źródłem.

**Status:** wersja próbna, tylko Windows x64. Zbudowana i sprawdzona na OBS **33.0.3**: wtyczka ładuje się i renderuje filtry w teście bez okna
(`test/test-ladowania.cpp`, Direct3D 11). Niesprawdzone: uruchomienie w OBS z interfejsem w tej kopii repozytorium, stare sceny
ze StreamFX, inne wersje OBS i inne systemy. Nie ma jeszcze instalatora ani gotowych plików do pobrania.

**Budowanie:** [BUILDING.md](BUILDING.md).

## In English

HolicFX is a plugin for OBS Studio that adds video filters to sources and scenes. It exists so the effects known from StreamFX
keep working in current OBS 33 builds.

Included (filter IDs `streamfx-*` are unchanged, so older scenes can still find them): Blur, SDF Effects (glow, shadow,
outline), Color Grade, Shader (filter, source and transition), 3D Transform, Source Mirror and Dynamic Mask.

**Status:** early test version, Windows x64 only. Built and checked against OBS **33.0.3**: the plugin loads and renders its
filters in a headless test (`test/test-ladowania.cpp`, Direct3D 11). Not verified: running inside the OBS GUI from this
repository, old StreamFX scene collections, other OBS versions, other platforms. No installer or release binaries yet.

**Building:** see [BUILDING.md](BUILDING.md).

---

## Oparte na StreamFX / Based on StreamFX

**PL:** HolicFX jest zmodyfikowanym forkiem projektu [StreamFX](https://github.com/Vhonowslend/StreamFX-Public)
(autor: Michael Fabian „Xaymar” Dirks i współautorzy), opartym na jego ostatnim publicznym kodzie open source z października 2023
(`0.12.0b366`). Usunięto interfejs Qt, aktualizator, enkodery FFmpeg i funkcje NVIDIA (OBS 33 ma własne), a resztę dostosowano do
OBS 33. HolicFX nie jest oficjalnym wydaniem StreamFX, nie jest z jego autorem związany i nie zawiera kodu z jego płatnych wydań.

**EN:** HolicFX is a modified fork of [StreamFX](https://github.com/Vhonowslend/StreamFX-Public) (by Michael Fabian "Xaymar" Dirks
and contributors), based on its last public open-source code from October 2023 (`0.12.0b366`). The Qt UI, updater, FFmpeg
encoders and NVIDIA features (OBS 33 ships its own) were removed and the rest was adapted to OBS 33. HolicFX is not an official
StreamFX release, is not affiliated with its author, and contains no code from its paid releases.

**Licencja / License:** GPLv3 lub nowsza / GPLv3 or later — [LICENSE](LICENSE), [NOTICE.md](NOTICE.md), [AUTHORS.md](AUTHORS.md).
Grafiki i logo StreamFX (katalog `media/` oryginału, CC BY-NC-SA) nie ma w bieżącym drzewie, ale zostały w historii gita
oryginału; przed upublicznieniem repozytorium historię trzeba przepisać. / The StreamFX artwork and logo (`media/` in the original,
CC BY-NC-SA) are not in the current tree but remain in the inherited git history; rewrite the history before making this repository public.