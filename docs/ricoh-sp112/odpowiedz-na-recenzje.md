# Odpowiedź na recenzję

29.12.2026. Najpierw audyt kodu, potem poprawki tylko tam, gdzie audyt potwierdził problem. Architektura bez zmian. Numery punktów jak w recenzji, nazwy plików względem katalogu `firmware`.

Statusy: **potwierdzone** (uwaga słuszna, poprawione), **nie dotyczy** (kod już to robi albo problem tu nie występuje), **wymaga poprawki** (słuszne, jeszcze niezrobione), **wymaga testu sprzętowego**.

## Podsumowanie

| Punkt | Status | W skrócie |
|---|---|---|
| 3.1 Tryb awaryjny z wysyłaniem w trakcie odbioru | potwierdzone | usunięty; strona bez miejsca w pamięci jest odrzucana przed wysłaniem |
| 3.2 Limity rastra | potwierdzone | limit wynika z papieru i rozdzielczości |
| 3.3 Pamięć na prawdziwej płytce | potwierdzone | zmierzona; fragmentacja bufora strony usunięta |
| 4.1 Limity zadań | potwierdzone (część) | dodany limit czasu strony; liczba stron i rozmiar celowo bez limitu |
| 4.2 Anulowanie | nie dotyczy / wymaga testu sprzętowego | po zmianie z 3.1 nie ma już dokańczania strony bielą |
| 4.3 Odebrane, przetworzone, wysłane, wydrukowane | wymaga poprawki (drobna) | „completed” znaczy „wszystko przyjęła drukarka”, nie „kartka wyszła” |
| 5.1 Kryptografia | nie dotyczy | sprawdzone punkt po punkcie, bez błędów |
| 5.2 Aktualizacja | potwierdzone (jedna luka) | druk nie zacznie się w trakcie aktualizacji; powrót sprawdzony na płytce |
| 5.3 Sekrety w NVS | nie dotyczy (świadoma decyzja) | bez szyfrowania flash NVS nic nie daje |
| 6 Testy odbiorcze | wymaga testu sprzętowego | lista na końcu |
| 7 Sieć | nie dotyczy / decyzja właściciela | strona i PDF.js w całości z płytki |
| 8 Licencje | wymaga poprawki przed publikacją | program jako całość musi być na GPL |

## 3.1 Tryb awaryjny: potwierdzone

- **Miejsce:** `components/printers/ricoh_ddst.c`, `jbig_out()`, `send_page()`, `page_end()`, `job_abort()`.
- **Uzasadnienie:** laser nie zatrzyma kartki w połowie. Tryb awaryjny przy braku pamięci zaczynał wysyłać stronę, której reszta dopiero szła przez Wi-Fi. Nigdy nie był sprawdzony na papierze i nie da się go uczciwie obronić.
- **Poprawka:** usunięty razem z dokańczaniem strony bielą. Gdy zabraknie miejsca, zadanie kończy się błędem, zanim pierwszy bajt tej strony trafi do drukarki. Strony wcześniejsze są kompletne, a strumień jest poprawnie zamknięty, więc drukarka nie wymaga resetu.
- **Test:** `ricoh_test`, funkcja `full()`: pierwsza strona kompletna, z drugiej wysłane 0 bajtów, strumień poprawny. Pięć wzorców z oryginalnego sterownika nadal zgodnych co do bajtu. Wydruk na prawdziwej drukarce po zmianie: poprawnie zakończony.
- **Ryzyko regresji:** małe. Strona, która nie mieści się w około 5 MB po kompresji, już się nie wydrukuje. Gęsta strona testowa zajmuje 0,72 MB, a czysty szum 3,5 MB, więc w praktyce to nie wystąpi.

## 3.2 Limity rastra: potwierdzone

- **Miejsce:** `components/airprint/airprint.c`, `pipe_page_begin()`; `components/airprint/raster.c`.
- **Uzasadnienie:** 20 000 × 30 000 chroniło przed przepełnieniem, ale przepuszczało strony wielokrotnie większe od papieru. Reszta uwag jest już spełniona: długość linii liczona w `size_t`, każda paczka sprawdzana przed zapisem, tylko 8 i 24 bity na punkt, rozdzielczość tylko z listy sterownika.
- **Poprawka:** szerokość i wysokość najwyżej o 25% większe od największego papieru sterownika przy danej rozdzielczości. Zapas jest po to, żeby nie odrzucać klientów, którzy zaokrąglają albo dodają marginesy. Stary limit w dekoderze zostaje jako druga linia.
- **Test:** `host/limits_test.py`: A4, Letter, A4 300 dpi i strona trochę większa od A4 przechodzą; 20 000 punktów szerokości, 30 000 linii i 150 dpi dostają `0x0411`. Nowy `host/fuzz_test.c` z ASan i UBSan: około 20 500 uszkodzonych dokumentów i 10 300 uszkodzonych żądań IPP, bez błędu pamięci.
- **Ryzyko regresji:** małe. Dotyczy wszystkich sterowników w projekcie, nie tylko SP 112.

## 3.3 Pamięć na ESP32: potwierdzone, zmierzone

Gęsta strona A4 600 dpi, 18 MB rastra:

| | Bez zadania | W trakcie druku |
|---|---|---|
| Wolna pamięć wewnętrzna | 98 KB | 72 KB (najmniej) |
| Największy wolny blok wewnętrzny | 54 KB | 32 KB |
| Wolny PSRAM | 5144 KB | około 4400 KB (najmniej) |

- **Stosy połączeń** (12 × 12 KB) leżą w PSRAM, nie w pamięci wewnętrznej: `conn_stacks_in_psram()`.
- **Fragmentacja:** bufor strony był jednym rosnącym blokiem, więc przy powiększaniu mógł na chwilę potrzebować dwa razy więcej miejsca. Teraz to osobne kawałki po 64 KB, używane ponownie przy następnej stronie.
- **Aktualizacja w trakcie druku:** odrzucona na prawdziwej płytce („device busy”), a wydruk skończył się poprawnie.
- **Niesprawdzone:** pamięć po wielu godzinach i przy kilku klientach naraz.

## 4.1 Limity zadań: potwierdzone w części

- **Wolny nadawca** (`airprint.c`, `doc_read()`): 15 s ciszy zrywało połączenie, ale ktoś wysyłający bajt co kilka sekund mógł trzymać drukarkę bez końca. **Poprawka:** najwyżej 10 minut czekania na dane jednej strony, potem błąd i zamknięcie połączenia. Test z limitem skróconym do 5 s: zadanie zerwane po 5,0 s, następne drukuje.
- **Czy 15 s zadziała, gdy drukarka nie nadąża?** Nie. Limit działa tylko wtedy, gdy płytka czyta z sieci. Gdy czeka na drukarkę, nie czyta. Nowy limit liczy tak samo: tylko czekanie na dane.
- **Liczba stron, rozmiar dokumentu, łączny czas:** celowo bez limitu. Pamięć od nich nie zależy, a limit psułby zwykłe długie wydruki. Kto chce chronić papier, powinien ograniczyć dostęp do portu 631.
- **Czekanie na człowieka** (brak papieru): bez limitu, zadanie można anulować. Świadoma decyzja.
- **Połączenia na klienta:** brak limitu, jest wspólny (12). W zaufanej sieci wystarcza.
- **Ryzyko regresji:** bardzo małe. Gęsta strona czekała na dane 18 s.

## 4.2 Anulowanie: nie dotyczy, do sprawdzenia na sprzęcie

- **Miejsce:** `pipe_line()`, `print_document()`, `usb_printer_job_end()`.
- Uwaga o bieli dotyczyła trybu z punktu 3.1, którego już nie ma. Strona odbierana jest porzucana, strona już wysyłana dochodzi do końca (około 1 s).
- Gdy drukarka nie przyjmuje danych, po 8 s transfer jest zrywany, a drukarka resetowana.
- Następne zadanie zaczyna z nowym stanem sterownika i nie ruszy, dopóki nie wrócą wszystkie transfery USB (`usb_printer_job_begin()`).
- Testy sterownika są zaliczone. Na prawdziwej drukarce anulowanie nie było próbowane.

## 4.3 Co znaczy „completed”: wymaga drobnej poprawki

Program rozróżnia odbiór, przetwarzanie i zakończenie wysyłania. `completed` oznacza, że drukarka przyjęła wszystkie dane. SP 112 nie zgłasza w znany nam sposób, że kartka wyszła, więc nie da się tego uczciwie obiecać. Propozycja: dopisać to na stronie WWW, bez zmiany stanów IPP, bo na nich polegają telefony.

## 5.1 Kryptografia: nie dotyczy

`src/remote_auth.c`, `src/debug.c`; test `host/remote_auth_test.py` (20 sprawdzeń, prawdziwy kod C przeciw narzędziu z komputera).

| Pytanie | Odpowiedź |
|---|---|
| Entropia | hasło losowe 256 bitów; liczby jednorazowe z `esp_fill_random` przy włączonym Wi-Fi, czyli ze sprzętowego generatora |
| Unikalność klucza i IV po restarcie | IV jest stały (zera), ale klucz jest inny dla każdego żądania, bo wynika ze 128-bitowej losowej liczby. Para się nie powtarza, także po restarcie |
| Rozdzielenie kluczy i kierunków | osobne etykiety: „auth”, „request ścieżka”, „reply ścieżka” |
| Co obejmuje HMAC | metodę, ścieżkę, rozmiar treści, liczbę jednorazową i wersję protokołu; treść chroni znacznik GCM |
| Jednorazowość | liczba jest kasowana przy pierwszym użyciu; serwer obsługuje żądania w jednym zadaniu, więc nie ma wyścigu |
| Porównanie | w stałym czasie, `remote_equal()` |
| Sekrety w dzienniku | nie znaleziono; hasła i nazwa sieci nie są wypisywane |

Ograniczenie bez zmian: to własny protokół na standardowych algorytmach, bez zewnętrznego audytu.

## 5.2 Aktualizacja: jedna luka potwierdzona i poprawiona

- **Luka** (`src/debug.c`, `ota_run()`): aktualizacja była odrzucana w trakcie druku, ale druk mógł zacząć się w trakcie aktualizacji i zostać ucięty przez restart. **Poprawka:** od początku aktualizacji do restartu nowe zadania dostają „zajęta” (`usb_printer_hold()`).
- **Ryzyko regresji:** małe; blokada jest zdejmowana przy każdym niepowodzeniu.

| Przypadek | Wynik na prawdziwej płytce |
|---|---|
| Plik zmieniony po drodze | odrzucony, działa dotychczasowa wersja |
| Przerwane wysyłanie (37%) | „upload interrupted”, działa dotychczasowa wersja |
| Aktualizacja w trakcie druku | odrzucona, wydruk dokończony |
| Druk w trakcie aktualizacji | odrzucony `0x0507` |
| Prawidłowa aktualizacja | przyjęta i potwierdzona |
| Wersja, która się nie potwierdzi | po 3 minutach płytka sama wróciła do poprzedniej, działającej wersji |
| Zanik zasilania w trakcie zapisu | niesprawdzone; wybór partycji następuje dopiero po sprawdzeniu całości |

Rozmiar, typ układu i nazwa programu są sprawdzane w `check_image()`. Dwie aktualizacje naraz są niemożliwe, bo serwer obsługuje jedno żądanie. Brak drukarki nie cofa wersji: `healthy()` patrzy tylko na Wi-Fi i zdalny dostęp.

**Osobny podpis programu:** ma sens, gdy aktualizacje buduje ktoś inny niż właściciel albo urządzeń jest wiele. Tu jest jedna płytka i jeden właściciel, a kto zna hasło, i tak może ją przejąć. Nie wdrażamy.

## 5.3 Sekrety: nie dotyczy, świadoma decyzja

Hasła są wkompilowane w program, więc pliku `firmware.bin` nie wolno udostępniać. Przeniesienie do NVS ułatwiłoby udostępnianie pliku, ale bez szyfrowania flash nie chroni przed kimś z płytką w ręku. Szyfrowanie i Secure Boot przepalają eFuse nieodwracalnie, więc nie będą robione bez planu odzyskania i wyraźnej zgody właściciela. Do NVS warto wrócić przed publikacją gotowych plików.

## 7. Sieć

- Strona WWW, PDF.js i jego worker są w programie. W zbudowanych plikach nie ma niczego ładowanego z Internetu; znalezione adresy to komunikaty błędów i licencje.
- Internet jest potrzebny tylko do ustawienia zegara (`pool.ntp.org`, `src/wifi.c`). Bez niego druk działa, a zła jest tylko godzina zadania. WebDAV jest wyłączony, dopóki ktoś go nie skonfiguruje.
- Izolacja IoT i port 631 tylko dla zaufanych urządzeń: słuszne, ale to ustawienie sieci, a nie programu. Decyduje właściciel.

## 8. Licencje

Projekt bazowy jest na MIT, ale zawiera JBIG-KIT na GPL (już przed naszą zmianą). Gotowy program jako całość można rozpowszechniać tylko na warunkach GPL, z kodem źródłowym. Na użytek własny nic nie trzeba robić. Do publikacji nie nadają się `.env`, `src/local_config.h`, `firmware.bin` ani wydruki wzorcowe z Windows, które zawierają nazwę użytkownika.

## 6. Co zostało do sprawdzenia na sprzęcie

1. Szarości na papierze: strona jest wydrukowana, brakuje porównania z pierwszym wydrukiem.
2. Brak papieru, otwarta pokrywa, wyjęty kabel USB, zerwane Wi-Fi, anulowanie.
3. Druk z Windows 11 bez sterownika Ricoha i z iPhone'a.
4. Oficjalne testy IPP Everywhere.
5. Praca ciągła 24–72 godziny.

Toner: ta drukarka na zapytanie odpowiada `0`, także zaraz po druku. To oznacza „pusty albo nieznany”, a kod „toner pusty” się nie pojawia. Strona pisze więc „nieznany”, zamiast zgadywać.

## Druga runda: recenzja niezależnego agenta

Poprawione, przetestowane na komputerze i wgrane na płytkę razem z trzecią rundą. Zmienia to odpowiedzi z punktów 3.2, 4.1, 5.1 i 5.2.

| Uwaga | Ocena | Co zrobiono |
|---|---|---|
| Zadanie mogło przepaść tuż po włożeniu papieru, jeśli brakowało go ponad 2 minuty | potwierdzone | 2 minuty liczą się od ustąpienia przyczyny (`log_stall()`) |
| Limit 10 minut i anulowanie dało się obejść niekończącym się rozmiarem kawałka HTTP | potwierdzone | limit i anulowanie są sprawdzane przy każdym odczycie z sieci (`conn_fill()`) |
| Fałszywa płytka mogła podać dwa razy tę samą liczbę i wymusić powtórzenie klucza | potwierdzone | klucz zależy też od losowej liczby komputera; protokół „remote2” |
| Limit strony odrzucał strony poziome | potwierdzone | oba wymiary liczone od dłuższego boku papieru |
| Mikrosekundowe okno między startem druku a aktualizacją | potwierdzone | blokada sprawdzana po zajęciu drukarki, także dla skanera |
| Brak pamięci wyglądał jak awaria drukarki | potwierdzone | osobny kod, poprawione dalej w trzeciej rundzie (R6) |
| Wariant z 2 MB PSRAM tracił skanowanie | potwierdzone | osobne ustawienie w `sdkconfig.defaults.supermini`; ten wariant nie był kompilowany |
| Zdalny serwer można zająć bez hasła | potwierdzone, zostaje | druk na tym nie cierpi, a z sieci lokalnej i tak da się zagłuszyć Wi-Fi |

Testy po zmianach: limity 15 z 15, zabezpieczenie aktualizacji 22 z 22, sterownik 148 015 sprawdzeń bez błędu, wzorce Ricoha zgodne co do bajtu, fuzzing bez błędów, program na ESP32-S3 się kompiluje. Czekanie na papier sprawdzone na prawdziwej funkcji z udawanym zegarem: 0 z 300 porzuconych zadań po poprawce (wcześniej do 300 z 300), a milcząca drukarka nadal kończy zadanie. Na prawdziwej drukarce niesprawdzone.

## Trzecia runda: recenzja GPT (R1–R10)

Wszystkie uwagi się potwierdziły. Recenzowana paczka była sprzed drugiej rundy, więc R1, R3 i część R4 były już wtedy poprawione. Całość jest wgrana na płytkę: aktualizacja przez Wi-Fi potwierdzona, wydruk gęstej strony zakończony poprawnie.

| ID | Co zrobiono | Test regresji |
|---|---|---|
| R1 | `claim_device()` najpierw zajmuje drukarkę, potem sprawdza blokadę; aktualizacja robi to w odwrotnej kolejności, więc jedna strona zawsze widzi drugą. Wspólny mutex niepotrzebny | `usb_logic_test.py`: 300 000 jednoczesnych startów, nigdy oba. W 291 odmówiono obu, co jest bezpieczne |
| R2 | mniej stron niż zadeklarowano = `0x0411`, zadanie przerwane; 0 i `0xFFFFFFFF` oznaczają „nie wiadomo” (tak pisze CUPS) | `limits_test.py`: 1 z 2 odrzucone, 1 z 0 i 2 z 2 przyjęte |
| R3 | budżet strony ustawiany przed odczytem i sprawdzany przy każdym `recv`, tak samo anulowanie | niekończący się rozmiar kawałka na pierwszej i drugiej stronie; anulowanie wolnego nadawcy |
| R4 | trzy stany: czeka, ustąpiło, brak odpowiedzi. Brak kodu nie kasuje oczekiwania przez 5 minut, a po ustąpieniu przyczyny drukarka ma nowe 2 minuty | `usb_logic_test.py`: papier po 5 s do 15 min, pojedynczy brak odpowiedzi, 4 minuty ciszy, drukarka milcząca na stałe |
| R5 | `io.sync()` po każdej stronie, przed zwiększeniem licznika | `ricoh_test`: po każdej stronie wszystko wysłane |
| R6 | brak pamięci = `0x0500` i `aborted-by-system`, także `RASTER_ERR_NOMEM` | `airprint_jobs_test`: brak pamięci i awaria drukarki dają różne błędy |
| R7 | strona sprawdza `job-state`; komunikat końcowy to „Drukarka przyjęła wydruk” | test jednostkowy i prawdziwy Chrome z anulowaniem przez drugiego klienta |
| R8 | po udanej aktualizacji kolejne są odrzucane do restartu, blokada zostaje; gdy timer zawiedzie, restart jest natychmiastowy | tylko przegląd kodu |
| R9 | nowa wersja musi mieć działające Wi-Fi, serwer AirPrint i zdalny dostęp, inaczej wraca poprzednia. Wyłączenie zdalnego dostępu wymaga wgrania po kablu | potwierdzenie sprawdzone na płytce; powrót sprawdzony wcześniej na innej wadliwej wersji |
| R10 | czas `page_end()` i `sync()` liczony osobno, tabela w raporcie poprawiona | wydruk na płytce: 12,5 s konwersji, 0,3 s dekodowania, 1,0 s USB |

**Zostaje bez zmian:** „pamięć drukarki pełna” (104028, 104029) nadal pozwala czekać bez limitu. Taka drukarka zwykle czeka na człowieka, a zadanie można anulować.

**Niekompletny patch:** słuszna uwaga. Nowa paczka zawiera wszystkie nowe pliki także w `zmiany.patch`.

**Przy okazji na płytce:** nadawca zniknął w połowie strony. Do drukarki nie trafił ani bajt, a następne zadanie wydrukowało się normalnie.

**Nadal tylko na komputerze:** brak papieru, otwarta pokrywa, wyjęty kabel USB, druk z Windows 11 i iPhone'a, praca przez 24–72 godziny.

## Czwarta runda: drugi odbiór GPT

Wszystkie siedem uwag potwierdziło się w kodzie i jest poprawione. Wersja jest wgrana na płytkę przez Wi-Fi i potwierdzona, strona próbna wydrukowana.

| ID | Co zrobiono | Test regresji |
|---|---|---|
| R11 | papier wybierany z obu wymiarów i tylko spośród tych, na których strona się mieści (tolerancja 6 mm). Każda strona zadania sprawdzana względem papieru zadania. Strona bokiem = `0x0411`, nic nie idzie do drukarki. Obracania nie dodawałem: robi to klient | `limits_test.py`: Twoje prostokąty w X = 1500 i 5500 odrzucone, druga strona bokiem odrzucona. Dla A4 i Letter czarny prostokąt w każdym z czterech rogów, `DOTCOUNT` zgodny co do punktu |
| R4.2 | osobny czas `wait_end`, ustawiany w chwili ustąpienia przyczyny; `out_progress` oznacza już tylko postęp USB | `usb_logic_test.py`: wznowienie po 105–118 s dla 895 momentów włożenia papieru, 0 strat |
| R9.2 | `bind()` i `listen()` wykonują się w `airprint_start()`, przed utworzeniem wątku, więc błąd portu 631 wraca do `healthy()`. Pętla `accept()` się nie kończy, więc gotowości nie trzeba zerować. Brak samej strony WWW (port 80) nie blokuje druku i jest tylko w dzienniku | drugi serwer na zajętym porcie kończy się błędem. Cofnięcia z tego powodu na płytce nie próbowałem |
| R1.2 | `job_active` jest atomowe, zajęcie przez compare-and-exchange, przy odmowie nic nie jest zapisywane. Po zajęciu sprawdzane jest też, czy drukarki nie odłączono | 300 000 jednoczesnych zakończeń i startów: 0 zablokowań. Ze starym `claim_device()` ten test wykrywa zablokowania (w jednym przebiegu 117) |
| R3.2 | `drain_body()` ma własny budżet: 30 s czekania, więcej tylko przy co najmniej 16 KB/s, łącznie do 10 minut | anulowany klient po bajcie: połączenie zwolnione. Odrzucony dokument przy 100 KB/s: odczytany do końca, klient dostaje odpowiedź |
| R12 | dane po ostatniej zadeklarowanej stronie = `0x0411`, także te z bufora dekodera. Zadeklarowane strony są już wtedy wydrukowane | 1 zadeklarowana i 2 dostarczone: odrzucone; 2 i 2 oraz 0 i 2: przyjęte |
| R10.2 | pomiar po `job_close()`, osobna pozycja „ending the job” | sztuczne 0,7 s przy zamykaniu widoczne w każdym zadaniu |

**Celowo różni się od Twojej propozycji:** opróżnianie po anulowaniu nie jest ucinane od razu. Klient, który nie dostanie odpowiedzi, może wysłać całe zadanie jeszcze raz.

**Świadome ograniczenie:** do 6 mm nadmiaru strony nadal jest obcinane. Drukarka i tak nie drukuje ostatnich 4,6 mm, więc przy Letter na A4 może zniknąć najwyżej około 1,3 mm treści.

**Nowość spoza recenzji:** `completed` oznacza, że drukarka przyjęła dane, a nie że wyszła kartka. Płytka pyta więc drukarkę dalej, a strona WWW pokazuje „Drukowanie”, „Czeka na papier” i dopiero potem „Gotowe” (pole `printing`, funkcje `query_finished()` i `get_status_jobs()`). Stan zadania w IPP się nie zmienił, więc telefon nadal kończy wydruk wcześniej.

**Sprawdzone na sprzęcie w tej rundzie:**
- Brak papieru przy jednej stronie: drukarka zgłosiła 101015, około 2 minuty po włożeniu papieru nadal czekała, a po naciśnięciu Start wydrukowała stronę. To było na poprzedniej wersji programu.
- Nowa wersja: „Drukowanie” zmieniło się w „Gotowe” po wydruku. Czas: 11,7 s czekania, 12,6 s konwersji, 0,3 s dekodowania, 1,0 s USB.

**Nadal niesprawdzone na sprzęcie:** brak papieru w środku dłuższego dokumentu (dopiero tam działa R4.2), stan „Czeka na papier” na nowej wersji, otwarta pokrywa, wyjęty kabel USB, Windows 11 bez sterownika Ricoha, iPhone, praca przez 24–72 godziny.

## Próba na sprzęcie: brak papieru przy 5 stronach

Na wgranej wersji, z jedną kartką w podajniku i 5 ponumerowanymi stronami (`testy/piec-stron.py`):
- drukarka przyjęła całe zadanie (3,7 MB) do swojej pamięci i zgłosiła brak papieru;
- strona WWW dostała stan „Czeka na papier”, po ponad 3 minutach użytkownik dołożył kartki i nacisnął Start;
- wyszło wszystkie 5 stron, a stan zmienił się na „Gotowe” dopiero po wydruku.

Czekania płytki na drukarkę (R4.2) ta próba nie obejmuje, bo drukarka ani razu nie przestała przyjmować danych.

**Do poprawy (zrobione w piątej rundzie):** w trakcie wysyłania zadania płytka nie pyta drukarki o stan, więc strona WWW pokazuje wtedy stan sprzed zadania, a brak papieru widać z opóźnieniem.

## Piąta runda: trzeci odbiór GPT

Wszystkie sześć uwag potwierdziło się w kodzie i jest poprawione. Wersja jest wgrana przez Wi-Fi i potwierdzona, dwie strony próbne przeszły bez błędów.

| ID | Co zrobiono | Test regresji |
|---|---|---|
| R13 | sterownik podaje jawnie, co robi drukarka: `PRINTER_READY`, `WORKING`, `NEEDS_HELP`, a reszta to `UNCLEAR`. Licznik rośnie tylko przy `READY` i zeruje się po każdej innej odpowiedzi, także niepełnej. Gotowość to 100001, 100010, 100011 i 102012 (mało tonera, można drukować) | `usb_logic_test.py`: 16 odpowiedzi, w tym 100026, 102036 i 109999; osobno przerwa bez kodu między odpowiedziami |
| R14 | śledzenie zaczyna się po każdym udanym zadaniu, jeśli sterownik umie pytać o stan. Po minucie bez jasnej odpowiedzi strona pokazuje „Przyjęte, brak potwierdzenia”. Gdy płytka zauważy odłączenie drukarki przed potwierdzeniem, ten opis zostaje przy zadaniu na stałe | prawdziwe `job_close()` bez wcześniejszego kodu; serwer w stanach „brak odpowiedzi” i „odłączona” |
| R3.3 | nieprzekraczalny termin sprawdzany w `conn_fill()` przed każdym `recv` i po nim. Gdy zostało mniej niż 15 s, na dane czeka `select()` z resztą czasu, więc termin działa też wewnątrz `read_line()` | 3 MB szybko, potem niekończący się rozmiar kawałka: przy limicie testowym 20 s połączenie zamknięte po 20,0 s |
| R9.3 | wynik wątku WWW jest osobny: przy błędzie zamykane jest jego gniazdo, zostaje ostrzeżenie, a druk startuje dalej | `airprint_jobs_test`: 0, 1 i 2 dostępne wątki |
| R15 | stan kartki jest zapisany w zadaniu, a nie liczony od najnowszych. Dostaje go tylko zadanie z wydrukowanym dokumentem | dwa wydruki czekają, puste zadanie za nimi nie przejmuje ich stanu |
| R16 | filtr CUPS pamięta papier i rozdzielczość pierwszej strony i odrzuca strony, które nie pasują | A4 po Letter i zmiana rozdzielczości: odrzucone; dwie strony Letter: wydrukowane |

**Dodatkowo:** płytka pyta drukarkę o stan co 5 s także w trakcie zadania. Na sprzęcie widać było „Warming up” i „Printing”, zanim druga strona została wysłana, a oba wydruki przeszły bez błędów USB.

**Granica tego rozwiązania:** „Gotowe” znaczy, że drukarka zgłosiła gotowość. Nie wykryje na przykład anulowania zadania przyciskiem na drukarce.

**Z Twojej listy niesprawdzonych:** brak papieru przy 5 stronach i zachowanie po naciśnięciu Start są już sprawdzone na sprzęcie (rozdział wyżej, na poprzedniej wersji programu). Cofnięcie wadliwej aktualizacji też było sprawdzone na płytce wcześniej, przy celowo zepsutej wersji.

**Nadal niesprawdzone na sprzęcie:** dokument większy niż pamięć drukarki przy braku papieru (R4.2), wyjęty kabel USB i otwarta pokrywa w trakcie druku, Windows 11 bez sterownika Ricoha, iPhone, praca przez 24–72 godziny.

## Szósta runda: czwarty odbiór GPT

Wszystkie sześć uwag i cztery nieaktualne miejsca w raporcie były słuszne i są poprawione. Wersja jest wgrana przez Wi-Fi i potwierdzona, strona próbna wydrukowana.

| ID | Co zrobiono | Test regresji |
|---|---|---|
| R17 | `query_waits()` korzysta z tej samej klasyfikacji co strona WWW: czeka przy każdym kodzie `PRINTER_NEEDS_HELP`. Funkcja `query_error()` usunięta | 8 kodów wymagających człowieka, wznowienie po 250 i 600 s; nieznany kod nadal nie wstrzymuje limitu |
| R18 | stan poprzednich zadań jest rozliczany tuż przed zamknięciem nowego, zawsze ze świeżego odczytu. Do tej chwili platforma go nie nadpisuje | dwa dokumenty bez przerwy: pierwszy skończony, utracony albo nadal drukowany |
| R19 | osobna funkcja `job_taken()`, wywoływana tylko po przyjęciu całego dokumentu. `job_close()` dostaje jak dawniej stan łącza | odrzucony dokument nie zmienia stanu poprzedniego |
| R3.4 | błąd `select()` kończy odczyt, a po `EINTR` czekanie trwa dalej z przeliczoną resztą czasu | błąd, trzy przerwania i zwykły termin 1 s |
| R20 | po błędzie filtr CUPS używa `job_abort()`, jeśli sterownik ją ma | urwana pierwsza strona: 0 stron w strumieniu; urwana druga: 1 strona |
| R21 | jedna kolejność w pasku, nagłówku i etykiecie zadania: najpierw to, co wymaga człowieka, potem druk, potem brak potwierdzenia | 7 stanów, etykieta zadania i pasek porównane razem |

**Nadal niesprawdzone na sprzęcie:** pokrywa i USB w trakcie druku, Windows 11 bez sterownika Ricoha, iPhone, praca przez 24–72 godziny.

### Próba na sprzęcie: brak papieru przy pełnej pamięci drukarki

9 gęstych stron (21,0 MB dla drukarki, `testy/piec-stron.py` z `STRON=9 GESTOSC=1200`), jedna kartka w podajniku, program z szóstej rundy.

| Czas | Zdarzenie |
|---|---|
| 22:34:52 | początek wysyłania |
| 22:36:17 | kod 101015 (brak papieru), wysyłanie trwa dalej |
| około 22:37:15 | drukarka przestaje przyjmować dane, w trakcie czwartej strony (między 7,0 a 9,3 MB) |
| 22:39:15 | mija dawny limit 2 minut, zadanie czeka dalej |
| około 22:40:10 | użytkownik po dołożeniu 8 kartek naciska Start, drukarka się rozgrzewa |
| 22:40:28 | czwarta strona wysłana do końca, bez zerwania zadania i bez resetu |
| 22:43:31 | wysłane 9 stron, odpowiedź IPP 0x0000 |
| 22:43:43 | drukarka zgłasza gotowość |

W dzienniku nie ma błędów USB. Między kartkami od piątej strony były przerwy po około 36 s, bo tak gęste strony płytka liczy wolniej, niż drukarka je drukuje.

Użytkownik potwierdził, że wyszły wszystkie strony.
