# Final Maximizer · M9

## Tor sygnału

Input Gain podaje do +24 dB na kompresję Density. Density podnosi niższe poziomy i kompresuje wysokie. Detekcja opiera się na mocy stereo i dwóch obwiedniach. Transient Preserve zmniejsza działanie Density na narastających transjentach. Limit końcowy działa niezależnie od tej funkcji.

Upward Compress podnosi cichsze składniki o maksymalnie 12 dB. Detektor mierzy poziom przed Input Gain. Wzmocnienie wraca do zera przy wysokich poziomach oraz pod progiem ciszy. Transient Emphasis dozuje krótkie wzmocnienie ataku do 6 dB na podstawie różnicy szybkiej obwiedni i wolniejszej obwiedni korpusu. Oba regulatory działają niezależnie od Density, a ich wynik trafia do soft clippera i limitera. Identyfikatory 11 i 12 dopisano na końcu. Po odczycie poprzedniego stanu oba regulatory mają wartość 0.

Soft Clip ma gładkie kolano oraz nadpróbkowanie 4×. Dodaje do toru skorygowaną różnicę po filtracji FIR. Dry ma 32 próbki opóźnienia zgodne z parą interpolator–decymator. Przy ustawieniu Soft Clip 0% składowa różnicowa zanika.

Limiter wykorzystuje detekcję 1× sample peak albo rekonstrukcję szczytów 2×, 4× lub 8× oraz dwa okna maksimum. Szersze okno zapowiada przyszły szczyt, a krótsze ogranicza wzmocnienie przy bezpośrednio sąsiadujących próbkach. Attack reguluje tempo redukcji. Release ustawia czas powrotu, a Adaptive Release dostosowuje go do bieżącej redukcji. Transparent zachowuje bazowe czasy, Punch zwalnia narastanie redukcji i przyspiesza powrót, a Aggressive przyspiesza oba. Stereo Link pozwala wybrać wspólne albo częściowo niezależne sterowanie obydwoma kanałami. Tor końcowy stosuje zapas ok. 1,51 dB przy detekcji 2× oraz 0,92 dB przy 4× i 8×. Tryb 1× ogranicza szczyty próbek.

Lookahead 0,5–10 ms zmienia zakres predykcji. PDC modułu to `ceil(0.010 * sampleRate) + 90` próbek, czyli 570 próbek przy 48 kHz. Dry, bypass modułu i sygnał do odsłuchu Delta są wyrównane. PDC pozostaje stałe dla danej częstotliwości próbkowania podczas automatyzacji. W celu ochrony całego wyjścia umieść Maximizer za pozostałymi aktywnymi modułami. Uniwersalny rack zachowuje dowolną kolejność, a panel pokazuje informację o pozycji. Output Trim znajduje się przed ogranicznikiem.

Loudness Assist mierzy ważone K wyjście stereo w oknie 3 s. Po zebraniu tego okna zbliża poziom do Target LUFS, z korektą maksymalnie ±12 dB i zmianą maksymalnie 1,5 dB na sekundę. Wzmocnienie trafia przed limiter. Układ wstrzymuje dalsze zwiększanie korekty przy silnym ograniczaniu. Głośność zależy od sygnału i ustawień szczytowych. Target dotyczy głośności krótkookresowej. Początkowo Loudness Assist jest wyłączony. Stan poprzednich wersji zachowuje wcześniejsze nastawy, uzupełniając nowe domyślnymi.

## GUI i wskazania

Panel CORE zawiera dziesięć automatyzowalnych suwaków, Adaptive Release, bypass i Delta Listen. ADV udostępnia Lookahead, TP Detection, Character, Output Trim, Target LUFS i Loudness Assist. Wykres mierzy szczyty wejścia i wyjścia oraz redukcję limitera. Nagłówek używa dBFS przy 1× i dBTP przy detekcji rekonstruowanej oraz pokazuje LUFS-S. Historia opiera się na czasie próbek. Szczyt całego pliku mierzy test offline. Dither pozostaje poza tym wdrożeniem.

Kafelek i panel używają tego samego parametru bypass modułu. Przy odczycie starszej sesji zapisany bypass kafelka przechodzi do tego parametru. Gdy cały rack jest w bypassie, panel wyświetla RACK OFF. Win i Linux mogą uruchomić test `masterlabpro_vst3_instances <bundle> dynamics` po zainstalowaniu bibliotek modułów. Test przywraca starszy stan z bypassem, zmienia parametry przez interfejs VST3, mierzy wyjście i sprawdza odzyskanie dźwięku po wyłączeniu bypassu w Exciterze i Maximizerze.

## Pomiary

- Aktualny test obejmuje 384 próby detekcji 2×/4×/8×, przy czterech częstotliwościach próbkowania i różnych ustawieniach predykcji oraz charakteru. Niezależna rekonstrukcja wyjścia 8× wykazała maksimum −1,059 dBTP przy suficie −1 dBTP. Osobny test 1× sprawdza szczyt próbkowy. Zmiana lookahead 0,5 → 10 ms zmienia przebieg redukcji przy stałym PDC 570 próbek na 48 kHz. Przy celu −14 LUFS-S pomiar ustalonego tonu przeszedł z −17,71 na −14,11 LUFS-S.

- W pomiarze pierwotnego prototypu przy wewnętrznym progu 93,5% ustawionego sufitu rekonstruktor 8× wykazał przekroczenie o 0,23 dB. Po korekcie do 90% najgorszy wynik w pierwotnych 96 próbach wyniósł **−1,098 dBTP** przy Ceiling **−1,000 dBTP**.
- Na cichym tonie 1 kHz Input Gain +12 dB dał **+12,00 dB RMS**. Density 100% przy Input Gain 0 dB dodało **+4,23 dB RMS**. Suwak Input Gain w natywnym edytorze przy +18 dB dał **+18,00 dB RMS**. Przy mocniejszym wejściu ten sam test zmierzył **−1,92 dBFS** szczytu próbkowego.
- Na 6-sekundowym fragmencie „Falcon 69” narzędzie FFmpeg ebur128 zmierzyło **−19,4 → −10,5 LUFS** i **−8,3 → −1,9 dBTP**. Parametry B to Input Gain 10 dB, Ceiling −1 dBTP, Density 30%, Soft Clip 20%, Attack 1 ms, Release 110 ms, Transient Preserve 30%, Stereo Link 100% i Adaptive Release włączony. Wersja C z obniżonym poziomem wraca do −19,4 LUFS. WAV-y wyrównano o 378 próbek.
- Na Linux x64 przy 48 kHz, bloku 256 próbek i 3000 pomiarach modułu po rozgrzaniu koszt wyniósł 262 µs mediana i 495 µs p99 przy Soft Clip 0%. Dla Input Gain 18 dB, Density 40% i Soft Clip 100% wyniósł 329 µs mediana i 568 µs p99.

Test `ctest -R final_maximizer -V` obejmuje neutralny i bypassowy null przy PDC, wzmocnienie, Density, niezależną rekonstrukcję 8×, różne rozmiary bloków i ciszę. Natywna regresja edytora sprawdza realny suwak, limit na wyjściu, PDC, aktywną telemetrię, minimalne wymiary i Focus.

## Źródła

- [MasterLabPro, plan rozwoju w Notion](https://www.notion.so/4235fed1901b81b08df0e02b4422a493)
- [MasterLabX, audyt rekonstrukcji wyjścia](../docs/phase5/FINAL_TRUE_PEAK_ADVERSARIAL_AUDIT.md)
- [iZotope, użycie Maximizer w masteringu](https://www.izotope.com/en/learn/how-to-master-a-song-from-start-to-finish.html) · [FabFilter, True Peak Limiting](https://www.fabfilter.com/help/pro-l/using/truepeaklimiting) · [DMG Limitless](https://www.dmgaudio.com/products_limitless.php) · [Sonnox Oxford Limiter](https://www.sonnox.com/plugin/oxford-limiter)
