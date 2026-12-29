// The toner used, counted by the server: for a printer that does not tell
// what is left (a cartridge with a chip that never counts down). A driver
// reports the dots of every page the printer took (printer_io_t.toner); its
// page_dots and toner_pages turn them into pages at 5 % coverage, the
// measure cartridges are sold by. An estimate: no more than that.
//
// Kept in memory; the platform loads and saves it, from a task whose stack is
// not in PSRAM (flash is written with the cache off). Any thread may call.
#pragma once

#include "airprint.h"
#include "printer_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

// As it is saved: a change of the layout needs another key
typedef struct {
    uint64_t dots, last_dots;           // of this cartridge, of the one before (0 = none)
    int64_t since;                      // when counting began, unix time (0 = the clock was not set)
    uint32_t pages, last_pages;         // sheets
    uint32_t capacity;                  // pages at 5 % a full cartridge prints
    uint32_t known;                     // TONER_*
} toner_data_t;

// counted from a new cartridge (what is left can be told); so was the one before
#define TONER_KNOWN 1u
#define TONER_LAST_KNOWN 2u

#define TONER_MIN_CAPACITY 100
#define TONER_MAX_CAPACITY 20000

// A page went to the printer. Counted, too, before toner_load.
void toner_page(int printer, uint32_t dots);
// The printer's model and what was saved for it (NULL: nothing yet). A model
// without page_dots has no counter.
void toner_load(int printer, const printer_driver_t *d, const toner_data_t *saved);
// The printer is at another number now: its count goes with it, in place of what
// was counted there; `from` has none then
void toner_move(int from, int to);
// Something new to save? Then it is taken as saved, until toner_unsaved.
bool toner_to_save(int printer, toner_data_t *out);
void toner_unsaved(int printer);
// A new cartridge (or only its capacity); false: no counter, or a capacity out of range
bool toner_replaced(int printer, int capacity);
bool toner_set_capacity(int printer, int capacity);
// Adds the count to a status; where the printer tells no level, the estimated one
void toner_status(int printer, airprint_status_t *st);
// POST /api/toner "<printer> <new|capacity> <pages>", from the web page only
bool toner_http(airprint_http_t *h, const char *method, const char *path);

#ifdef __cplusplus
}
#endif
