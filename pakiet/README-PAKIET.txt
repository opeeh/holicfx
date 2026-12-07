HolicFX - wtyczka efektow wideo dla OBS Studio 33 (Windows x64)
================================================================

Filtry: Blur, SDF Effects (poswiata, cien, obrys), Color Grade, Shader (filtr, zrodlo, przejscie),
3D Transform, Source Mirror, Dynamic Mask. Identyfikatory filtrow (streamfx-*) sa takie same jak w StreamFX 0.12,
wiec stare sceny znajduja swoje filtry.

Wymagania: Windows 10/11 x64, OBS Studio 33.0.3 (inne wersje nie byly testowane).

Instalacja
1. Zamknij OBS.
2. Rozpakuj to archiwum do dowolnego folderu.
3. W tym folderze uruchom PowerShell i wpisz:
     powershell -ExecutionPolicy Bypass -File instaluj.ps1
   Skrypt sprawdza sumy SHA256 i kopiuje wtyczke do C:\ProgramData\obs-studio\plugins\holicfx (bez praw administratora).
4. Uruchom OBS. W logu (Pomoc -> Pliki logow) ma byc linia "[HolicFX] Loaded Version ...".
   Filtry: prawy klik na zrodle -> Filtry -> "+" w sekcji "Filtry efektow".

Wersja portable OBS: skopiuj plugins\holicfx\bin\64bit\holicfx.dll do obs-plugins\64bit\ oraz zawartosc
plugins\holicfx\data\ do data\obs-plugins\holicfx\.

Odinstalowanie: zamknij OBS i uruchom odinstaluj.ps1 (usuwa C:\ProgramData\obs-studio\plugins\holicfx).

Uwaga: HolicFX jest wersja wewnetrzna/testowa. Sceny zapisane z HolicFX otwieraj w HolicFX; po powrocie do StreamFX
ustawienia moga nie byc czytelne. Przed pierwszym uzyciem warto zrobic kopie kolekcji scen.

--- English ---
HolicFX: video effects plugin for OBS Studio 33 (Windows x64): blur, glow/shadow/outline, color grade, shaders, 3D transform,
source mirror, dynamic mask. Filter IDs match StreamFX 0.12 so older scenes find their filters.
Install: close OBS, extract the archive, run "powershell -ExecutionPolicy Bypass -File instaluj.ps1" (copies to
C:\ProgramData\obs-studio\plugins\holicfx, no admin rights needed), start OBS and look for "[HolicFX] Loaded Version" in the log.
Portable OBS: copy bin\64bit\holicfx.dll to obs-plugins\64bit\ and data\ to data\obs-plugins\holicfx\.
Uninstall: close OBS, run odinstaluj.ps1.

HolicFX is a modified fork of StreamFX (GPLv2 or later), see LICENSE and NOTICE.md.
