# HolicFX

Filtry wideo dla OBS Studio, odchudzony fork [StreamFX](https://github.com/Vhonowslend/StreamFX-Public)
(autor oryginału: Michael Fabian „Xaymar” Dirks, licencja GPLv3 lub nowsza). HolicFX nie jest oficjalnym wydaniem StreamFX
i nie ma z jego autorem nic wspólnego. Kod bazuje na publicznym wydaniu open source z października 2023 (`0.12.0b366`).

*English:* a slimmed-down, community fork of the last open-source StreamFX code (GPLv3+), rebuilt against OBS Studio 33.
Video filters only. Not affiliated with, or endorsed by, the StreamFX author.

## Status: wersja próbna, tylko Windows x64

Zbudowane i sprawdzone: `holicfx.dll` ładuje się w libobs z OBS **33.0.3** i renderuje wszystkie filtry wideo (źródła Mirror i Shader oraz przejście Shader test tylko wylicza; test bez okna
`test/test-ladowania.cpp`, Direct3D 11) 

**Niesprawdzone:** uruchomienie w OBS z interfejsem w tej kopii repozytorium, działanie na prawdziwych scenach z darmowego StreamFX 0.11/0.12, inne wersje OBS niż 33.0.x, inne systemy
niż Windows, inne karty niż te, na których testowano. Nie ma instalatora ani wydania binarnego.

## Co jest w środku

Filtry i źródła (identyfikatory `streamfx-*` zostały bez zmian, żeby stare sceny mogły je znaleźć):

- Blur, Color Grade, Dynamic Mask, Source Mirror, SDF Effects (blask, cień, obrys), Shader (filtr, źródło, przejście),
  3D Transform.

Usunięte względem StreamFX: interfejs Qt, aktualizator, enkodery FFmpeg, funkcje NVIDIA (Denoising, Upscaling,
Virtual Greenscreen, Autoframing). OBS 33 ma własne efekty NVIDIA i enkodery.

## Budowanie

Patrz [BUILDING.md](BUILDING.md).

## Licencje i autorstwo

- Kod: GPLv3 lub nowsza, zobacz [LICENSE](LICENSE) i [NOTICE.md](NOTICE.md).
- Autorzy oryginału: [AUTHORS.md](AUTHORS.md). Prawa autorskie w nagłówkach plików pozostają bez zmian.
- Grafiki i logo StreamFX (katalog `media/` oryginału, licencja CC BY-NC-SA) nie ma w bieżącym drzewie, ale zostały w historii gita oryginału. Przed ewentualnym upublicznieniem repozytorium historię trzeba przepisać (osobny, jednocommitowy start).
