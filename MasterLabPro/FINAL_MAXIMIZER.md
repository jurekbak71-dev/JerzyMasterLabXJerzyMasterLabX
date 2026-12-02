# Final Maximizer · M9

## Tor sygnału

Input Gain podaje do +24 dB na kompresję Density. Density podnosi niższe poziomy i kompresuje wysokie. Detekcja opiera się na mocy stereo i dwóch obwiedniach. Transient Preserve zmniejsza działanie Density na narastających transjentach. Limit końcowy działa niezależnie od tej funkcji.

Upward Compress podnosi cichsze składniki o maksymalnie 12 dB. Detektor mierzy poziom przed Input Gain. Wzmocnienie wraca do zera przy wysokich poziomach oraz pod progiem ciszy. Transient Emphasis dozuje krótkie wzmocnienie ataku do 6 dB na podstawie różnicy szybkiej obwiedni i wolniejszej obwiedni korpusu. Oba regulatory działają niezależnie od Density, a ich wynik trafia do soft clippera i limitera. Identyfikatory 11 i 12 dopisano na końcu. Po odczycie poprzedniego stanu oba regulatory mają wartość 0.

Soft Clip ma gładkie kolano oraz nadpróbkowanie 4×. Dodaje do toru skorygowaną różnicę po filtracji FIR. Dry ma 32 próbki opóźnienia zgodne z parą interpolator–decymator. Przy ustawieniu Soft Clip 0% składowa różnicowa zanika.

Limiter wykorzystuje detektor 4× i dwa okna maksimum. Szersze okno zapowiada przyszły szczyt, a krótsze ogranicza wzmocnienie przy bezpośrednio sąsiadujących próbkach. Attack reguluje tempo redukcji. Release ustawia czas powrotu, a Adaptive Release dostosowuje go do bieżącej redukcji. Stereo Link pozwala wybrać wspólne albo częściowo niezależne sterowanie obydwoma kanałami. Tor końcowy stosuje zapas ok. 0,92 dB względem wskazanego sufitu. Zapas uwzględnia ograniczenia detekcji 4× i wynik niezależnych testów wyjścia.

Lookahead przewiduje szczyt o około 6 ms. PDC modułu to `ceil(0.006 * sampleRate) + 90` próbek, czyli 378 próbek przy 48 kHz. Dry, bypass i sygnał do odsłuchu Delta są wyrównane. PDC pozostaje stałe dla danej częstotliwości próbkowania podczas automatyzacji. W celu ochrony całego wyjścia umieść Maximizer za pozostałymi aktywnymi modułami. Uniwersalny rack zachowuje dowolną kolejność, a panel pokazuje informację o pozycji.

## GUI i wskazania

Panel racka i jego widok Focus zawierają dziesięć automatyzowalnych suwaków, Adaptive Release, bypass i Delta Listen. Trzy osobno przełączane krzywe pokazują INPUT TP, OUTPUT TP i redukcję limitera. Maksima oraz redukcję mierzy DSP. Historia opiera się na czasie próbek. Wykres odczytuje wyniki bloków w odstępach odświeżania GUI. Szczyt całego pliku mierzy test offline. Lookahead i detekcja 4× pozostają stałe. Miernik LUFS w czasie rzeczywistym, automatyczny cel LUFS i dither pozostają poza tym wdrożeniem.

## Pomiary

- Odtworzono błąd pierwotnego prototypu. Przy wewnętrznym progu 93,5% ustawionego sufitu niezależny rekonstruktor 8× wykazał przekroczenie o 0,23 dB. Po korekcie do 90% najgorszy wynik w 96 próbach wyniósł **−1,098 dBTP** przy Ceiling **−1,000 dBTP**. Próby objęły 44,1, 48, 96 i 192 kHz, osiem rodzin sygnału oraz trzy zestawy ustawień. Wynik dotyczy tej macierzy testów.
- Na cichym tonie 1 kHz Input Gain +12 dB dał **+12,00 dB RMS**. Density 100% przy Input Gain 0 dB dodało **+4,23 dB RMS**. Suwak Input Gain w natywnym edytorze przy +18 dB dał **+18,00 dB RMS**. Przy mocniejszym wejściu ten sam test zmierzył **−1,92 dBFS** szczytu próbkowego.
- Na 6-sekundowym fragmencie „Falcon 69” narzędzie FFmpeg ebur128 zmierzyło **−19,4 → −10,5 LUFS** i **−8,3 → −1,9 dBTP**. Parametry B to Input Gain 10 dB, Ceiling −1 dBTP, Density 30%, Soft Clip 20%, Attack 1 ms, Release 110 ms, Transient Preserve 30%, Stereo Link 100% i Adaptive Release włączony. Wersja C z obniżonym poziomem wraca do −19,4 LUFS. WAV-y wyrównano o 378 próbek.
- Na Linux x64 przy 48 kHz, bloku 256 próbek i 3000 pomiarach modułu po rozgrzaniu koszt wyniósł 262 µs mediana i 495 µs p99 przy Soft Clip 0%. Dla Input Gain 18 dB, Density 40% i Soft Clip 100% wyniósł 329 µs mediana i 568 µs p99.

Test `ctest -R final_maximizer -V` obejmuje neutralny i bypassowy null przy PDC, wzmocnienie, Density, niezależną rekonstrukcję 8×, różne rozmiary bloków i ciszę. Natywna regresja edytora sprawdza realny suwak, limit na wyjściu, PDC, aktywną telemetrię, minimalne wymiary i Focus.

## Źródła

- [MasterLabPro, plan rozwoju w Notion](https://www.notion.so/4235fed1901b81b08df0e02b4422a493)
- [MasterLabX, audyt rekonstrukcji wyjścia](../docs/phase5/FINAL_TRUE_PEAK_ADVERSARIAL_AUDIT.md)
- [iZotope, użycie Maximizer w masteringu](https://www.izotope.com/en/learn/how-to-master-a-song-from-start-to-finish.html) · [FabFilter, True Peak Limiting](https://www.fabfilter.com/help/pro-l/using/truepeaklimiting) · [DMG Limitless](https://www.dmgaudio.com/products_limitless.php) · [Sonnox Oxford Limiter](https://www.sonnox.com/plugin/oxford-limiter)
