# Ricoh SP 112 przez Wi-Fi (ESP32-S3)

Stara laserówka Ricoh SP 112 ma tylko USB i własny język strony (DDST). Płytka ESP32-S3 udaje w sieci drukarkę AirPrint, przelicza strony i wysyła je do drukarki po USB. Nie potrzeba dodatkowego komputera ani sterownika Ricoha.

**Stan:** wersja `v1.1`, działa na prawdziwej drukarce z Windows 11 (wbudowany sterownik) i telefonu z Androidem. Sprawdzony jest też brak papieru w połowie 9-stronicowego dokumentu większego niż pamięć drukarki. Próba z brakiem papieru była robiona na `v1.0`. Niesprawdzone: iPhone, przycisk nowego tonera na prawdziwej płytce, otwarcie pokrywy i wyjęcie USB w trakcie druku.

## Co dodaliśmy do projektu bazowego

- sterownik `components/printers/ricoh_ddst.c`: JBIG liczony linia po linii, strumień taki sam jak z oryginalnego sterownika Windows,
- stan drukarki i komunikaty (brak papieru, pokrywa, toner), także w trakcie druku,
- licznik tonera (`components/airprint/toner.c`): drukarka z naszej próby nie podaje poziomu, więc płytka liczy czarne punkty; po „Założyłem nowy toner” na stronie płytki pokazuje szacowany procent i liczbę stron,
- polska strona WWW (`web/src/lib/pl.ts`, język w `web/.env.production`),
- szyfrowana aktualizacja i dziennik przez Wi-Fi na hasło (`src/remote_auth.h`, `tools/remote.py`), z powrotem do poprzedniej wersji, gdy nowa nie działa,
- limity i odporność na błędne dokumenty oraz testy: `host/ricoh_test.c`, `host/fuzz_test.c`, `host/limits_test.py`, `host/usb_logic_test.py`, `host/toner_test.c`, `host/toner_store_test.py`, `host/remote_auth_test.py`.

## Podłączenie

Płytka ESP32-S3 z PSRAM (używana: 16 MB flash). Port „USB” płytki → kabel OTG → kabel USB drukarki. Zasilanie przez port „COM”. Port „USB” musi dawać 5 V (na używanej płytce: zlutowana zworka USB-OTG).

## Wgranie

1. Skopiuj `.env.example` jako `.env` i wpisz `WIFI_SSID` i `WIFI_PASSWORD` (tylko 2,4 GHz). `python tools/remote.py password` dopisze losowe hasło do aktualizacji przez Wi-Fi.
2. Pierwszy raz kablem: `pio run -e esp32s3 -t upload --upload-port COMx`
3. Następne wersje przez Wi-Fi: `pio run -e esp32s3 -t ota`. Dziennik: `python tools/remote.py log`.

`.env` i zbudowany `firmware.bin` zawierają hasła: nie udostępniaj ich.

## Używanie

Strona drukarki: `http://<HOSTNAME z .env>.local` albo adres IP płytki. Po dołożeniu papieru naciśnij **Start** na drukarce.

## Zanim użyjesz

- **Tylko w zaufanej sieci domowej.** Druk i strona WWW nie mają logowania ani szyfrowania, więc każdy w tej samej sieci może drukować. Nie wystawiaj płytki do Internetu.
- Kto ma płytkę w ręku, może odczytać z niej hasło do Wi-Fi: pamięć flash nie jest szyfrowana.
- Lutowanie zworki, zasilanie i wgrywanie robisz na własną odpowiedzialność. Sprawdzone na jednej drukarce i jednej płytce, bez gwarancji.
- Projekt hobbystyczny, niezwiązany z firmami Ricoh ani Apple. Nazwy i znaki należą do ich właścicieli i służą tu tylko do opisania zgodności. Repozytorium nie zawiera sterownika ani programów Ricoha.

## Dokumenty

- [raport-techniczny.md](raport-techniczny.md): jak to działa, pomiary i ograniczenia,
- [odpowiedz-na-recenzje.md](odpowiedz-na-recenzje.md): uwagi z kolejnych recenzji, poprawki i próby na sprzęcie,
- [testy/](testy/): strony próbne i skrypty do drukowania.

## Licencje i źródła

Projekt bazowy: [ngxson/esp32-usb-to-airprint](https://github.com/ngxson/esp32-usb-to-airprint) (MIT). Zawiera JBIG-KIT (GPL-2.0 lub nowsza), więc gotowy program jako całość można rozpowszechniać tylko na warunkach GPL, razem ze źródłami. Format DDST poznany z [theChaosCoder/ricoh-sp112-ddst](https://github.com/theChaosCoder/ricoh-sp112-ddst) i [nyejon/ricoh-sp112-cups](https://github.com/nyejon/ricoh-sp112-cups); kod nie jest z nich przejęty.
