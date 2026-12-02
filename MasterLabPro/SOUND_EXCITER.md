# Sound Exciter · M7

## Źródło i projekt DSP

Plan M7 wymaga audytu własnego JerzyTapeDriveVST3. Punktem odniesienia był [silnik Tape Drive w rewizji `3ee7f10`](https://github.com/jurekbak71-dev/JerzyTapeDriveVST3/blob/3ee7f10f69b9488f5cc10087be1a54df097ef789/source/tapedrive_dsp.h). W sprawdzonej rewizji repozytorium nie znalazłem pliku licencji. Sound Exciter ma własny moduł C ABI i panel JUCE. W trybie Tape wykorzystuje asymetryczną charakterystykę tanh z dodatkowym składnikiem nieparzystym i zależnym od obwiedni ograniczeniem nasycenia. Wspólny detektor dla L/R ogranicza przesuwanie obrazu stereo przy silnym sygnale w jednym kanale. Procesor nie dodaje szumu ani modulacji transportu.

Dry przechodzi przez linię 32 próbek. Tor nieliniowy ma interpolację polifazową 4× i decymację FIR. Oba filtry mają po 129 współczynników z oknem Blackmana oraz po 16 próbek opóźnienia w częstotliwości hosta. Wyrównany wet dodaje do dry składową nieliniową. Podział pasm jest komplementarny z nominalnymi częstotliwościami 180 Hz i 3 kHz. Niskie częstotliwości próbkowania przesuwają górny punkt podziału, żeby pozostał poniżej Nyquista. Bus przetwarza miks po dodaniu składowych z trzech pasm. Tone filtruje składową dodawaną. Bias reguluje asymetrię. Auto Gain dopasowuje moc stereo z maksymalną korektą ±3 dB i nie zastępuje limitera. Output ustawia niezależny gain końcowy.

Panel udostępnia dziewięć suwaków, selektor pięciu charakterystyk, ON/OFF, Auto Gain i odsłuch Delta. Wykres FFT dostaje wyrównane dane BEFORE, AFTER i DELTA z wybranego modułu. Tape, Tube, Transformer, FET i Digital to nazwy charakterystyk obliczeniowych. Fabryczne ustawienie to Tape, Mid 20%, High 30%, Bus 55%, Drive 15,5 dB i Bias 35%. Drive zmienia również poziom dodawanej składowej harmonicznej. Odtworzenie zapisanej sesji zachowuje wartości suwaków, a cztery ilości ustawione na 0% dają neutralny tor przy Output 0 dB. W nowej instancji fabryczny Tape daje H2 −39,61 dBc dla tonu 1 kHz o amplitudzie 0,25. Samo podniesienie Drive do 24 dB daje H2 −36,97 dBc.

## Pomiary 48 kHz

| Pomiar | Wynik |
| --- | ---: |
| Źródłowy Tape Drive, 1 kHz i amplituda 0,45, H2 / H3 | −30,65 / −22,06 dBc |
| Źródłowy Tape Drive, 11 kHz i amplituda 0,45, alias H3 przy 15 kHz | −22,16 dBc |
| Sound Exciter, 1 kHz i amplituda 0,25, H2 / H3 | −31,37 / −31,55 dBc |
| Sound Exciter, 11 kHz i amplituda 0,45, alias H3 przy 15 kHz | −127,63 dBc |
| Sound Exciter, wszystkie pasma 0%, blok 256, mediana / p99 | 98,61 / 149,22 µs |
| Sound Exciter, wszystkie pasma 100%, blok 256, mediana / p99 | 276,07 / 435,80 µs |

Źródłowy Tape Drive zmierzono przy Saturation 65%, Shift 0, wyjściu 0 dB i wyłączonych Opto, Wow, Flutter i Tape Age. Podniesienie amplitudy tonu 1 kHz z 0,10 do 0,45 podniosło RMS wyjścia z −10,78 do −3,69 dBFS. Pomiar Sound Excitera wykonano w trybie Tape, Drive 18 dB, Tone 19 kHz, Bias 36%, Auto Gain off i Mix 100%, z Mid 100% dla tonu 1 kHz oraz High 100% dla 11 kHz. Wynik pojedynczej składowej aliasu zależy od sygnału i ustawień.

Pomiar czasu obejmuje wyłącznie callback DSP, 3000 bloków po rozgrzaniu na Linux x86‑64, AMD EPYC 9V74, build Release. Wysterowanie przy aktywnych pasmach to Drive 21 dB oraz suma trzech sinusów o amplitudach 0,31, 0,24 i 0,16. Test nie mierzy czasu renderowania GUI ani narzutu hosta.

`ctest -R sound_exciter -V` mierzy harmoniczne, alias przy konkretnej częstotliwości, neutralny null po wyrównaniu latencji, stałość wyniku dla różnych rozmiarów bloków, pięć charakterystyk, dopasowanie mocy oraz zapis i odczyt stanu. Natywna regresja edytora mierzy drugą harmoniczną przed i po ruchu suwaka Mid oraz PDC zgłoszone przez procesor. Porównanie WAV A/B na fragmencie „Falcon 69” ma −19,4 LUFS po obu stronach.
