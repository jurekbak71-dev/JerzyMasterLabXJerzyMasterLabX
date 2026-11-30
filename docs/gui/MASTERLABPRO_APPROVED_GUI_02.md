# Jerzy MasterLabPro — zatwierdzony wzorzec GUI 02

Decyzja z 30 listopada 2026 r. Użytkownik zaakceptował drugą z trzech propozycji całego okna. [PNG wzorcowy](masterlabpro-approved-02.png) w rozdzielczości 1586 × 992 px ma SHA-256 `7fb9c131cff08c2bbbbf9b31bbff8cc26649bdf4cfbb115509f02947fc7c1c35`. Geometrii, materiałów, zasobów ani stanów nie zastępuj uproszczonymi odpowiednikami. Zmiany wzorca wymagają akceptacji użytkownika.

![Zatwierdzony wariant 02, cały rack i otwarty Stabilizer](masterlabpro-approved-02.png)

## Zakres odbioru

- Całe okno. Górna metalowa belka z logotypem, polem presetu i strzałkami, A/B oraz bypass i stanem. Lewy pionowy rack z dziesięcioma slotami, uchwytami przeciągania, numeracją, stanami aktywnym, wyłączonym, pustym i zaznaczonym. Centralny duży ekran i porównawcze spektrogramy. Prawa kolumna parametrów. Przy prawej krawędzi pary stereo IN i OUT ze skalą i oznaczeniami L/R.
- Stabilizer. Wysoki wykres z logarytmiczną osią częstotliwości, płynną krzywą i stanami BEFORE / AFTER / DELTA. Czytelny odczyt i działające regulatory w kolumnie po prawej: Shape/Cut, profil tonalny, siła korekcji, Amount, Speed, Smoothing, Low/Mid/High, Tame Transients i Delta. Oddzielić w kodzie i pomiarach charakterystykę DSP od widma sygnału. Skale, wartości, jednostki i nazwy stanów muszą odpowiadać rzeczywistym funkcjom. Ilustracyjne odczyty z PNG nie są wartościami do wpisania na stałe.
- Materiały. Ciemny szczotkowany metal z widoczną strukturą, bliki i ciepłe refleksy na krawędziach metalowych ram, śruby, czarne szkło ekranów i subtelne odbicia. Zachować rozbłyski przy aktywnych elementach, miękkie poświaty LED, mgłę świetlną i podbarwienia na ekranach, turkusowy akcent zaznaczenia oraz metalowe uchwyty suwaków. Zieleń sygnalizuje ON, czerwień OFF, a cyjan zaznaczenie. Efekty mają zachować kontrast tekstu oraz rozróżnienie stanów.
- Zachowanie. Sloty, przełączniki, presety i A/B pracują na stanie rzeczywistej wtyczki. Mierniki, widma i spektrogramy używają rzeczywistych danych, a przejścia stanów są płynne. Zaakceptowany obraz ustala wygląd statyczny. Czasy i krzywe animacji nie zostały określone w PNG.
- Dowód odbioru. Porównać pełne okno VST3 z PNG przy identycznym rozmiarze i odpowiadającym mu stanie racka. Sprawdzić również mniejszy i większy rozmiar, czytelność i brak przycięć, działanie kontrolek i animacji w ruchu. Zgłoszenie odbioru zawiera zrzut z wtyczki i informację o odstępstwach. Odsłuch i przydatność muzyczna są osobnymi kryteriami.

Powiązana specyfikacja: [Jerzy MasterLabPro — plan rozwoju i specyfikacja GUI 1.2](https://app.notion.com/p/4235fed1901b81b08df0e02b4422a493).
