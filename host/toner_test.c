// The toner counter against a store that is read late, fails or changes printers
#include <stdio.h>
#include <string.h>

#include "toner.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int64_t airprint_http_webdav_length(airprint_http_t *h) { return -1; }
int airprint_http_read_body(airprint_http_t *h, void *b, size_t n) { return -1; }
void airprint_status_changed(int printer) {}
void events_poke(void) {}
void airprint_http_send_ex(airprint_http_t *h, const char *s, const char *t, const char *e, const void *b, size_t n) {}

static airprint_status_t at(int level)
{
    airprint_status_t st = {.nsupplies = 1, .supply = {{.level = level}}};
    toner_status(0, &st);
    return st;
}

int main(void)
{
    const printer_driver_t *d = printer_driver_find("ricoh-sp112"), *other = printer_driver_find("canon-mf220");
    const uint32_t page = d->page_dots;
    toner_data_t s;
    CHECK(page == 1740318 && d->toner_pages == 1200 && !other->page_dots);
    // before the saved count is there: no count to see or to save, no reset, but nothing is lost
    toner_page(0, page);
    CHECK(!at(-2).toner.counted && !toner_to_save(0, &s) && !toner_replaced(0, 1200));
    toner_data_t saved = {.dots = 9ull * page, .pages = 7, .capacity = 1200, .known = 1, .since = 1700000000};
    toner_load(0, d, &saved);
    CHECK(at(-2).toner.used10 == 100 && at(-2).toner.pages == 8 && at(-2).supply[0].level == 100);
    CHECK(toner_to_save(0, &s) && s.pages == 8 && s.since == 1700000000 && !toner_to_save(0, &s));
    // a save that failed is tried again, with what came since
    toner_page(0, page);
    CHECK(toner_to_save(0, &s));
    toner_unsaved(0);
    CHECK(toner_to_save(0, &s) && s.pages == 9);
    toner_unsaved(0);
    toner_page(0, page);
    CHECK(toner_to_save(0, &s) && s.pages == 10 && s.dots == 12ull * page);
    // the printer's own warning beats the estimate
    airprint_status_t low = {.nsupplies = 1, .supply = {{.level = -2}}, .nreasons = 1, .reasons = {"marker-supply-low-warning"}};
    toner_status(0, &low);
    CHECK(low.supply[0].level == 10);
    low.supply[0].level = -2;
    low.reasons[0] = "marker-supply-empty-error";
    toner_status(0, &low);
    CHECK(low.supply[0].level == 1);
    // in another slot now, with a page printed there meanwhile
    toner_page(1, page);
    toner_move(0, 1);
    CHECK(!at(-2).toner.counted && toner_to_save(1, &s) && s.pages == 11 && s.known == TONER_KNOWN);
    toner_move(1, 0);
    CHECK(at(-2).toner.pages == 11 && !toner_to_save(1, &s) && !toner_to_save(0, &s));
    // what the printer itself says comes first
    CHECK(at(35).supply[0].level == 35 && !at(35).toner.estimated && at(0).supply[0].level == 0);
    // far beyond its capacity: 1 %, not 0 or less
    for (int i = 0; i < 1500; i++)
        toner_page(0, page);
    CHECK(at(-2).supply[0].level == 1 && at(-2).toner.used10 == 15130);
    // black pages for years do not overflow
    for (int i = 0; i < 100000; i++)
        toner_page(0, 4961 * 7016);
    CHECK(at(-2).toner.used10 > 20000000 && at(-2).supply[0].level == 1);
    toner_to_save(0, &s);
    // another model has no counter; back again, the saved one goes on
    toner_load(0, other, NULL);
    CHECK(!at(-2).toner.counted && !toner_replaced(0, 1200));
    toner_load(0, d, &saved);
    CHECK(at(-2).toner.pages == 7);
    // whether the cartridge before was counted from new, too
    saved.known = 0;
    toner_load(0, d, &saved);
    CHECK(toner_replaced(0, 1200) && at(-2).toner.known && !at(-2).toner.last_known && at(-2).toner.last_pages == 7);
    CHECK(toner_replaced(0, 1200) && !at(-2).toner.last_known);
    toner_page(0, page);
    CHECK(toner_replaced(0, 1200) && at(-2).toner.last_known && at(-2).toner.last_pages == 1);
    // a damaged capacity; printers that do not exist
    saved.capacity = 0;
    toner_load(0, d, &saved);
    CHECK(at(-2).toner.capacity == 1200);
    toner_page(-1, 1);
    toner_page(AIRPRINT_MAX_PRINTERS, 1);
    CHECK(!toner_set_capacity(AIRPRINT_MAX_PRINTERS, 1200) && !toner_set_capacity(0, 99) && toner_set_capacity(0, 100));
    printf("toner_test: %d failed\n", fails);
    return fails != 0;
}
