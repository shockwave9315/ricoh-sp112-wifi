# Ricoh SP 112 jako drukarka sieciowa AirPrint na ESP32-S3

Raport techniczny, 29.12.2026. Opisuje stan kodu, nie plan.

## 1. W skrócie

Ricoh SP 112 to laser wyłącznie na USB i typu „host-based”: nie rozumie PostScriptu, PCL ani PDF. Oczekuje gotowej bitmapy 1-bitowej 600 dpi, skompresowanej JBIG-iem i owiniętej w PJL. Zwykły print server, który tylko przekazuje bajty, nic tu nie da bez sterownika Ricoha na każdym urządzeniu.

Płytka ESP32-S3 robi więc całą robotę: ogłasza się w sieci jako drukarka AirPrint/IPP, przyjmuje stronę jako raster, zamienia ją na punkty, koduje w JBIG i wysyła po USB. Po drodze nie ma komputera, CUPS-a, chmury ani sterownika na telefonie.

**Działa na prawdziwym sprzęcie:** wydruki z laptopa i z telefonu z Androidem. Gęsta strona A4 z laptopa: 26–42 s od wysłania do przyjęcia przez drukarkę, zależnie od zasięgu Wi-Fi.

**Obecna wersja** (krzywa szarości, toner, błędy, polska strona, aktualizacja przez Wi-Fi, poprawki po recenzji) działa na płytce i drukuje. Nie wszystko sprawdzono na papierze: dokładny podział jest w rozdziale 9. Odpowiedzi na recenzję są w `odpowiedz-na-recenzje.md`.

## 2. Co jest czyje

| Element | Pochodzenie |
|---|---|
| Serwer AirPrint/IPP, mDNS, host USB, strona WWW | projekt open source [ngxson/esp32-usb-to-airprint](https://github.com/ngxson/esp32-usb-to-airprint) |
| Kodek JBIG | JBIG-KIT (GPL), odmiana `jbig85` kodująca linia po linii |
| Pierwsza wiedza o formacie, zapytania o toner i stan, znaczenie kodów | [nyejon/ricoh-sp112-cups](https://github.com/nyejon/ricoh-sp112-cups), [theChaosCoder/ricoh-sp112-ddst](https://github.com/theChaosCoder/ricoh-sp112-ddst); bez kopiowania kodu |
| Sterownik SP 112 (`ricoh_ddst.c`, 543 linie) i jego test (`ricoh_test.c`, 550 linii) | nowe |
| Krzywa szarości, odpytywanie o stan, polskie tłumaczenie strony | nowe |

Projekt bazowy obsługiwał m.in. Canona, Brothera, HP i Kyocerę. Tej drukarki na liście nie było.

## 3. Droga strony

```
telefon / laptop
  │ mDNS: _ipp._tcp, podtypy _universal (iOS) i _print (IPP Everywhere)
  │ IPP po HTTP, port 631; dokument jako image/urf albo image/pwg-raster
  ▼
ESP32-S3
  1. dekoder rastra oddaje kolejne linie (szarość lub RGB, 300 albo 600 dpi)
  2. RGB → jasność, 300 dpi → powielenie punktu 2×2
  3. raster punktowy 8×8 z krzywą szarości → linia 1-bitowa
  4. jbig85 → bajty JBIG do bufora w PSRAM
  5. cała strona gotowa → PJL + JBIG
  │ USB bulk OUT, dwa bufory po 4096 B
  ▼
Ricoh SP 112 (USB 05ca:0447)
```

PDF nie jest renderowany na płytce. Robi to telefon, komputer albo przeglądarka (PDF.js na stronie WWW), a płytka dostaje już raster.

## 4. Sprzęt

- ESP32-S3 N16R8: 16 MB flash, 8 MB PSRAM, dwa gniazda USB-C.
- Gniazdo natywnego USB pracuje jako **host** i idzie przez przejściówkę OTG do drukarki. Zworka USB-OTG na płytce jest zlutowana, żeby gniazdo podawało 5 V.
- Drugie gniazdo (układ USB-UART) służy do zasilania i wgrywania.
- Drukarka ma własne zasilanie, płytka działa z ładowarki do telefonu.
- Program zajmuje 1,97 MB z 4 MB partycji (są dwie, na nową i poprzednią wersję), statyczny RAM to 85 KB z 320 KB.

## 5. Strumień dla SP 112

```
ESC%-12345X@PJL
@PJL SET TIMESTAMP=2026/12/29 18:58:14
@PJL SET FILENAME=Document
@PJL SET COMPRESS=JBIG
@PJL SET USERNAME=AirPrint
@PJL SET COVER=OFF
@PJL SET HOLD=OFF
@PJL SET PAGESTATUS=START          ← od tego miejsca dla każdej strony
@PJL SET COPIES=1
@PJL SET MEDIASOURCE=TRAY1
@PJL SET MEDIATYPE=PLAINRECYCLE
@PJL SET PAPER=A4
@PJL SET PAPERWIDTH=4961
@PJL SET PAPERLENGTH=7016
@PJL SET RESOLUTION=600
@PJL SET IMAGELEN=65556            ← 20 B nagłówka JBIG + 65536 B danych
<65556 bajtów>
@PJL SET IMAGELEN=54053            ← następne kawałki, najwyżej 65536 B
<54053 bajty>
@PJL SET DOTCOUNT=2784731          ← liczba czarnych punktów
@PJL SET PAGESTATUS=END
@PJL EOJ
ESC%-12345X
```

Wiersze kończą się CR LF. To prawdziwy przykład: strona testowa, około 120 KB zamiast 4,36 MB surowej bitmapy.

Parametry JBIG:

| Parametr | Wartość |
|---|---|
| Wymiary A4 | 4961 × 7016 |
| Płaszczyzny / warstwy różnicowe | 1 / 0 |
| Paski (`L0`) | 128 linii |
| Szablon | dwuliniowy (`LRLTWO`) |
| Typical prediction | włączone (`TPBON`) |
| Szablon adaptacyjny | wyłączony, `MX = MY = 0` |
| Bajty `order` / `options` | `0x03` / `0x48` |

Szczegóły, które ustaliły dopiero wzorce z drukarki, a nie opisy w sieci:

- szerokość A4 to 4961 punktów, nie 4960;
- pierwszy kawałek ma 65556 bajtów, bo nagłówek JBIG jest dodatkiem do 64 KB;
- `jbig85` zostawia bajt `order` równy 0, a sterownik Ricoha wpisuje tam 3, więc jest poprawiany w locie.

## 6. Pamięć i ciągłość druku

Koder patrzy tylko dwie linie wstecz, więc wystarczają trzy bufory po 621 bajtów. Cała bitmapa (4,36 MB) nigdy nie powstaje.

Laser nie może zatrzymać kartki w połowie i czekać na Wi-Fi. Dlatego skompresowana strona najpierw w całości trafia do PSRAM (zarezerwowane 5 MB), a dopiero potem do drukarki. Bufor składa się z kawałków po 64 KB, używanych ponownie przy następnej stronie. Gdy pamięci zabraknie, strona jest odrzucana, zanim cokolwiek z niej trafi do drukarki.

Przy anulowaniu strona jeszcze niewysłana jest porzucana, a strona już wysyłana dochodzi do końca (około 1 s). Wyjątek: gdy drukarka nie przyjmuje danych (po 8 s) albo zadanie przerwano przyciskiem na płytce, wysyłanie jest ucinane, a drukarka resetowana.

## 7. Szarości

Laser zna tylko czerń i biel. Szarość daje zgrupowany raster 8×8 pod kątem 45°, 106 linii na cal. Rosnące skupiska punktów są dla lasera stabilniejsze niż rozproszone pojedyncze kropki.

W pierwszej wersji raster był liniowy: 50% szarości dawało 50% punktów. Toner się rozlewa, więc na papierze wychodziło za ciemno.

Krzywa nie jest dobrana na oko:

1. Przygotowany został klin szarości o 65 stopniach.
2. Oryginalny sterownik Ricoha pod Windows „wydrukował” go do pliku, bez zużycia papieru.
3. Z pliku został odczytany JBIG i policzone pokrycie punktami w każdym stopniu.
4. Wynik to 64 progi w tablicy `TONE`. Dla 50% szarości Ricoh stawia 42% punktów (27 z 64).

Szacunek ze zdjęcia pierwszego wydruku dla 50% szarości: raster liniowy daje 86% ciemności, krzywa Ricoha 79%, a cel to 79%. Pomiar jest ze zdjęcia, a nie z densytometru, więc ostatecznie rozstrzygnie wydruk po wgraniu.

## 8. Toner i błędy

SP 112 nie zgłasza ich standardowym stanem portu USB, tylko przez dwa zapytania producenta na endpoincie 0:

| Co | bmRequestType | bRequest | wValue | wIndex | Odpowiedź |
|---|---|---|---|---|---|
| Stan | `0xC1` | `0x09` | 0 | `0x0100` | tekst do 1024 B z wierszem `CODE=nnnnnn` |
| Toner | `0xC1` | `0x95` | 0 | 0 | 8 B, przedział w bajtach 6–7 (LE) |

- Toner ma przedziały po 10%, dlatego strona pisze „ok. 35%”, a nie udaje dokładności. Zero oznacza „pusty albo nieznany”; za pusty uznawany jest tylko wtedy, gdy potwierdza to kod stanu. Ta konkretna drukarka zawsze odpowiada zerem bez kodu „pusty”, więc strona pisze „nieznany”.
- **Licznik (wersja 1.1).** Płytka sumuje czarne punkty każdej strony, którą drukarka przyjęła, i przelicza je na strony z pokryciem 5% (4961 × 7016 / 20 ≈ 1,74 mln punktów, wkład 1200 stron, liczbę można zmienić). Dopóki nie wiadomo, ile było w kartridżu, strona pokazuje tylko zużycie. Po „Założyłem nowy toner” podaje szacowany procent i liczbę pozostałych stron. To szacunek: nie widzi wydruków z pominięciem płytki. Stan jest w pamięci flash, jeden licznik na model, zapisywany zwykle około 2 s po stronie. Gdy drukarka sama poda poziom, on ma pierwszeństwo.
- Kody są zamieniane na standardowe `printer-state-reasons` IPP, np. 101015 → `media-empty-error`, 102003 → `cover-open-error`, 102016 → `marker-supply-empty-error`. Dzięki temu telefon może sam pokazać „brak papieru”.
- Nieznany kod od 101000 w górę jest pokazywany jako numer, a nie ukrywany pod „Gotowa”.
- Pyta osobne zadanie: co 2 s, gdy ktoś patrzy na stan, co 5 s w trakcie wysyłania zadania, inaczej raz na minutę. Częściej niż co 5 s pyta też wtedy, gdy drukarka od ponad 3 s nie przyjmuje danych albo zgłosiła błąd.
- Dopóki drukarka zgłasza błąd wymagający człowieka, zadanie czeka, zamiast zostać porzucone po 2 minutach.

## 9. Testy

**Porównanie z oryginałem.** Pięć wydruków do pliku z oryginalnego sterownika Ricoha (A4, A5, Letter, dwie gęste strony, klin szarości) jest dekodowanych, a ich piksele przechodzą przez nasz sterownik. Strumień wychodzi **identyczny co do bajtu**, poza godziną i nazwami. Test sprawdza format, a nie wygląd kartki.

**Pozostałe wyniki:**

| Test | Wynik |
|---|---|
| Sterownik: składnia PJL, zgodność z JBIG-KIT, brak pamięci, zerwane USB, anulowanie, szarości, kody | 148 056 sprawdzeń, 0 błędów, z ASan i UBSan |
| Losowe strony | 2 × 25, 0 błędów |
| Uszkodzone dokumenty i żądania IPP (fuzzing z ASan i UBSan) | około 20 500 dokumentów i 10 300 żądań, po kolejnych trzech rundach poprawek jeszcze 57 666 i 28 469, 0 błędów |
| Limity: rozmiar strony, wolny nadawca, anulowanie, druga praca naraz, zadeklarowana liczba stron, położenie czarnych punktów w wyniku, zamykanie połączeń, stan kartki, filtr CUPS, licznik tonera | 70 z 70 |
| Licznik tonera: zapis, awaria pamięci flash, zmiana gniazda i modelu; cztery celowo zepsute wersje kodu są wykrywane | zaliczone |
| Czekanie na papier i start druku razem z aktualizacją i z końcem poprzedniego zadania, rozpoznanie końca druku (prawdziwe funkcje, udawany zegar) | 18 z 18 |
| Strona WWW: testy jednostkowe | 36 z 36 |
| Strona WWW: pełny przebieg w Chromium z emulowaną drukarką i skanerem | zaliczony |
| Polska strona ze wszystkimi 22 znanymi kodami drukarki | poprawna |
| Dokument 50-stronicowy (612 MB rastra) przez serwer uruchomiony na PC | 50 z 50 stron |
| Zabezpieczenie aktualizacji: zły klucz, powtórzenie, podmiana, przeterminowanie | 22 sprawdzenia, 0 błędów |
| Aktualizacja przez Wi-Fi na prawdziwej płytce | podmieniony i przerwany plik odrzucony, prawidłowy przyjęty i potwierdzony, zła wersja: po 3 minutach samoczynny powrót do poprzedniej |
| Kompilacja na ESP32-S3 | poprawna |

**Co jest potwierdzone na papierze, a co nie:**

| | Prawdziwa drukarka | Tylko testy |
|---|---|---|
| Wydruk A4 z laptopa i Androida | ✔ | |
| Wydruk wielostronicowy (do 9 stron) | ✔ | |
| Odczyt stanu (uśpiona, rozgrzewanie, gotowa) | ✔ | |
| Krzywa szarości | wydrukowana, nieoceniona | ✔ |
| Poziom tonera | drukarka go nie podaje | ✔ |
| Licznik zużycia: liczenie stron i zachowanie po restarcie programowym | ✔ | ✔ |
| Przycisk nowego tonera i procent | | ✔ |
| Windows 11 z wbudowanym sterownikiem IPP | zadanie przyjęte i zakończone (1 strona) | |
| Brak papieru: komunikat i dokończenie po naciśnięciu Start (1 i 5 stron, wcześniejsze wersje programu) | ✔ | ✔ |
| Brak papieru, gdy pamięć drukarki jest pełna (9 gęstych stron, ponad 3 minuty bez przyjmowania danych) | ✔ | ✔ |
| Pozostałe komunikaty błędów (pokrywa, toner, przełożenie papieru) | | ✔ |
| iPhone, Letter | | ✔ (bez próby z iPhone'em) |

## 10. Ograniczenia

- Tylko czarno-biało i jednostronnie. A5 działa w sterowniku, ale nie jest ogłaszane, żeby telefon nie wybrał A5 przy A4 w podajniku.
- 300 dpi to powielenie punktów, drukarka zawsze dostaje 600 dpi.
- Strona WWW i druk przez IPP nie mają logowania ani szyfrowania (ma je tylko aktualizacja i dziennik, rozdział 13), więc urządzenie jest tylko do zaufanej sieci domowej.
- Wi-Fi tylko 2,4 GHz.
- Znaczenie kodów stanu pochodzi z cudzej analizy programu Ricoha. Ta konkretna drukarka może część zgłaszać inaczej.

## 11. Dlaczego nie prostsze warianty

- **Print server przekazujący surowe USB:** wymaga sterownika Ricoha na każdym urządzeniu, a na telefon takiego nie ma.
- **Raspberry Pi z CUPS-em:** zadziała, ale to cały Linux do utrzymywania dla jednej drukarki.
- **ESP32 wysyłający tekst, PCL albo PostScript:** ta drukarka ich nie rozumie.
- **ESP32 bez USB OTG (klasyczny, C3):** nie ma hosta USB, więc drukarki nie podłączy.

## 12. Odpowiedzi na pytania recenzenta

### Ile pamięci zajmuje strona A4?

| Co | Ile | Skąd liczba |
|---|---|---|
| Surowa bitmapa 1-bitowa (dla porównania, nie powstaje) | 4,36 MB | wyliczone |
| Stan sterownika z koderem JBIG | około 5,5 KB | zmierzone na PC (64-bit) |
| Trzy linie dla kodera | 1,8 KB | wyliczone |
| Stos wątku połączenia | 12 KB | stała w kodzie |
| Bufory USB | 2 × 4 KB | stała w kodzie |
| Bufor strony w PSRAM, strona tekstu | 142 KB danych, 197 KB bufora | zmierzone na PC |
| Bufor strony w PSRAM, strona z gęstym obrazem | 718 KB danych, 721 KB bufora | zmierzone na PC |

Bufor rośnie skokami po 64 KB. Czysty szum zajmuje 3,5 MB i też się mieści.

Zmierzone na płytce, gęsta strona:

| | Bez zadania | W trakcie druku |
|---|---|---|
| Wolna pamięć wewnętrzna | 98 KB | 72 KB (najmniej) |
| Największy wolny blok wewnętrzny | 54 KB | 32 KB |
| Wolny PSRAM | 5144 KB | około 4400 KB (najmniej) |

### Ile trwa konwersja i przesłanie?

Zmierzone na prawdziwym sprzęcie: gęsta strona A4 600 dpi, 18 MB rastra po Wi-Fi. Trzy wydruki: 28,2 s, 32,3 s i 33,7 s od początku wysyłania do odpowiedzi, że drukarka przyjęła wszystko. Podział drugiego z nich:

| Etap | Czas |
|---|---|
| Czekanie na dane z Wi-Fi | 18,2 s |
| Konwersja na punkty i JBIG | 12,7 s |
| Dekodowanie rastra | 0,3 s |
| Wysyłka po USB (718 KB) | 1,0 s |

Pierwsza wersja raportu podawała 11,7 s i 1,3 s, bo program źle dzielił czas wysyłki. Po poprawce kolejny wydruk dał 12,5 s i 0,3 s.

Najwięcej zabiera Wi-Fi, przy słabym sygnale (−76 dBm). Przy −80 dBm ta sama strona zajęła 42 s, a chwilami łącze spadało do 63–80 KB/s. To najgorszy przypadek: zwykłe wydruki z telefonu to około 0,7 MB na stronę. Ich czas nie był mierzony.

### Czy 50 stron nie zapcha pamięci?

Nie. Bufor mieści jedną stronę i jest używany ponownie przy następnej. Dokument nie jest nigdzie składowany w całości: gdy drukarka nie nadąża, płytka przestaje czytać z sieci i nadawca czeka.

Sprawdzone na tym samym kodzie serwera i sterownika uruchomionym na PC:

| Dokument | Raster | Dane dla drukarki | Przyrost pamięci całego procesu |
|---|---|---|---|
| 1 strona tekstu | 10,8 MB | 0,14 MB | 464 KB |
| 1 gęsta strona | 18,0 MB | 0,72 MB | 540 KB |
| 50 stron, co piąta gęsta | 611,8 MB | 12,8 MB | 660 KB |

Na prawdziwej drukarce najdłuższy dokument miał dotąd 9 stron (21,0 MB danych dla drukarki). Przy braku papieru drukarka przestała przyjmować dane między 7,0 a 9,3 MB.

### Czy JBIG liczy się na ESP32?

Tak, w całości i programowo, w czasie odbierania strony. ESP32-S3 nie ma sprzętowego JBIG-a. Kod to `jbig85` z JBIG-KIT, a jego wynik jest w testach porównywany co do bajtu z pełnym koderem JBIG-KIT i ze sterownikiem Ricoha.

### Co się dzieje przy awarii w trakcie druku?

| Zdarzenie | Zachowanie |
|---|---|
| Brak papieru, otwarta pokrywa | Strona WWW i IPP pokazują przyczynę. Jeśli drukarka przestała przyjmować dane, zadanie czeka i można je anulować. Krótki dokument mieści się cały w pamięci drukarki: dla IPP jest wtedy zakończony, a strona WWW pokazuje „Czeka na papier”. Po włożeniu papieru trzeba nacisnąć Start na drukarce (sprawdzone na jednej stronie i na 5 stronach z jedną kartką w podajniku; z oryginalnym sterownikiem Windows jest według użytkownika tak samo). |
| Drukarka milczy i nie podaje przyczyny | Po 2 minutach zadanie jest przerywane, a drukarka resetowana. |
| Zerwane Wi-Fi albo zniknięcie nadawcy | Po 15 s bez danych zadanie jest przerywane. Strony odebrane w całości są drukowane, niedokończona jest porzucana. Wznowienia nie ma: brakujące strony trzeba wysłać jeszcze raz. |
| Odłączone USB | Zadanie kończy się błędem `printer-stopped`. Po podłączeniu drukarka jest wykrywana od nowa, ale zadanie nie wraca. |

To pytanie ujawniło błąd. Oczekiwanie na papier opierało się tylko na standardowym stanie portu USB, a SP 112 podaje przyczyny własnymi kodami. Zadanie mogło więc zostać porzucone po 2 minutach bez papieru. Poprawka jest w drugiej wersji.

Na prawdziwej drukarce sprawdzony jest brak papieru, także przy dokumencie większym niż jej pamięć, a przy okazji także zniknięcie nadawcy w połowie strony. Zerwane USB, otwarta pokrywa i milcząca drukarka są sprawdzone tylko w testach.

### Czy Windows 11 drukuje bez sterownika Ricoha?

Tak. Windows 11 sam znalazł drukarkę („Dodaj urządzenie”), dodał ją z wbudowanym „Microsoft IPP Class Driver” i wysłał PDF, a płytka przyjęła i zakończyła zadanie (1 strona, 13 s). Sprawdzone na jednym laptopie. Druga droga to strona WWW płytki: wybiera się w niej PDF lub obraz.

### Czy zadania mają ograniczenia?

Są:

- strona musi się zmieścić na papierze zadania z tolerancją 6 mm w każdym wymiarze (tyle ma szerokość Letter ponad A4); strona obrócona bokiem jest odrzucana, bo żaden sterownik jej nie obraca;
- sekcja atrybutów IPP najwyżej 32 KB;
- najwyżej 12 połączeń naraz i jedno drukowane zadanie na drukarkę, kolejne dostaje „zajęta”;
- 15 s bez danych kończy połączenie, 60 s bez dokumentu kończy zadanie, na dane jednej strony płytka czeka łącznie najwyżej 10 minut;
- 2 minuty bez postępu po stronie USB kończą zadanie, o ile drukarka nie zgłasza przyczyny.

Nie ma:

- limitu rozmiaru dokumentu, liczby stron ani łącznego czasu zadania;
- logowania, szyfrowania i limitu na użytkownika przy drukowaniu.

Ktoś w tej samej sieci może więc zużyć papier i toner. W domowej sieci to świadomy kompromis. Do sieci firmowej albo publicznej to urządzenie się w tej postaci nie nadaje.

## 13. Aktualizacja i dziennik przez Wi-Fi

Projekt bazowy miał aktualizację przez Wi-Fi tylko w trybie debug, bez hasła i otwartym tekstem. Sam podpis by nie wystarczył, bo plik programu zawiera hasło do Wi-Fi. Dlatego zwykły tryb dostał osobny, wąski dostęp: stan, dziennik i aktualizacja, nic więcej.

- Płytka wydaje jednorazową liczbę ważną minutę, a komputer dokłada własną. Żądanie jest uwierzytelnione HMAC-SHA256 z obiema, ścieżką i rozmiarem, więc hasło nie idzie przez sieć, a podsłuchanego żądania nie da się powtórzyć.
- Treść w obie strony jest szyfrowana AES-256-GCM, za każdym razem innym kluczem. Znacznik całego pliku jest sprawdzany, zanim nowa wersja zostanie wybrana do startu.
- Nowa wersja trafia do drugiej partycji i musi sama potwierdzić, że działa Wi-Fi, serwer druku i zdalny dostęp. W przeciwnym razie płytka wraca do poprzedniej. W trakcie druku aktualizacja jest odrzucana, a w trakcie aktualizacji druk.
- Hasło jest losowe (256 bitów). Krótsze niż 20 znaków nie przechodzi kompilacji.

Świadome braki: nie ma Secure Boot ani szyfrowania pamięci flash, więc ktoś z płytką w ręku odczyta z niej hasła. To własny, prosty protokół na standardowych algorytmach, a nie TLS, i nie przeszedł zewnętrznego audytu.
