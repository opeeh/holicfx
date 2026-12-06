# Informacje o pochodzeniu

HolicFX jest zmodyfikowaną wersją projektu **StreamFX** (https://github.com/Vhonowslend/StreamFX-Public,
dawniej https://github.com/Xaymar/obs-StreamFX), prawa autorskie (C) 2017-2023 Michael Fabian „Xaymar” Dirks i współautorzy,
na licencji GNU GPL v3 lub nowszej (plik `LICENSE`).

Podstawa: publiczny kod z gałęzi `root`, commit `99352c80` (`git describe`: `0.12.0b366-1-g99352c80`). Historia tego kodu jest
zachowana w tym repozytorium; zmiany HolicFX to osobny, późniejszy commit.

Zmiany względem oryginału (skrót): nowy `CMakeLists.txt` (oryginał: `CMakeLists.streamfx-oryginal.txt`), budowanie tylko filtrów
wideo pod libobs z OBS Studio 33.0.3 (łatka `patches/obs-studio-33-libobs-bez-ui.patch`), poprawki w
`source/gfx/gfx-mipmapper.cpp`, `source/obs/gs/gs-mipmapper.cpp`, `source/plugin.cpp`, testy w `test/`. Usunięto interfejs Qt,
aktualizator, enkodery FFmpeg i komponenty NVIDIA, media oraz konfigurację CI oryginału.

HolicFX nie zawiera kodu ani plików binarnych z płatnych (Patreon) wydań StreamFX.

Biblioteki zewnętrzne zachowują własne licencje: `third-party/` (nlohmann/json — MIT, GLAD i Khronos — patrz nagłówki,
OBS Studio — GPLv2+, jako submoduł).
