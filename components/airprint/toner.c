#include "toner.h"

#include "events.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#define LOGI(...) ESP_LOGI("toner", __VA_ARGS__)
#else
#define LOGI(...) (fprintf(stderr, "toner: " __VA_ARGS__), fputc('\n', stderr))
#endif

static struct {
    toner_data_t d;             // before toner_load: only what was printed since the start
    uint32_t page_dots;         // 0 = not loaded, or no counter
    bool dirty;
} s_toner[AIRPRINT_MAX_PRINTERS];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

static bool valid(int i)
{
    return i >= 0 && i < AIRPRINT_MAX_PRINTERS;
}

static int64_t clock_now(void)
{
    time_t t = time(NULL);
    return t > 1600000000 ? (int64_t)t : 0;
}

void toner_page(int i, uint32_t dots)
{
    if (!valid(i))
        return;
    pthread_mutex_lock(&s_lock);
    s_toner[i].d.dots += dots;
    s_toner[i].d.pages++;
    if (!s_toner[i].d.since)
        s_toner[i].d.since = clock_now();
    s_toner[i].dirty = true;
    pthread_mutex_unlock(&s_lock);
}

void toner_load(int i, const printer_driver_t *d, const toner_data_t *saved)
{
    if (!valid(i))
        return;
    pthread_mutex_lock(&s_lock);
    toner_data_t now = {0};
    if (!s_toner[i].page_dots)
        now = s_toner[i].d;     // printed before this; another model's count was saved
    toner_data_t *t = &s_toner[i].d;
    if (saved) {
        *t = *saved;
        t->dots += now.dots;
        t->pages += now.pages;
        if (!t->since)
            t->since = now.since;
    } else {
        *t = now;
    }
    if (t->capacity < TONER_MIN_CAPACITY || t->capacity > TONER_MAX_CAPACITY)
        t->capacity = d->toner_pages;
    s_toner[i].page_dots = d->page_dots;
    s_toner[i].dirty = d->page_dots && now.pages;
    if (!d->page_dots)
        *t = (toner_data_t){0};
    pthread_mutex_unlock(&s_lock);
}

void toner_move(int from, int to)
{
    if (!valid(from) || !valid(to) || from == to)
        return;
    pthread_mutex_lock(&s_lock);
    toner_data_t now = {0};
    if (!s_toner[to].page_dots)
        now = s_toner[to].d;    // printed before this
    s_toner[to] = s_toner[from];
    s_toner[to].d.dots += now.dots;
    s_toner[to].d.pages += now.pages;
    s_toner[to].dirty |= now.pages != 0;
    memset(&s_toner[from], 0, sizeof(s_toner[from]));
    pthread_mutex_unlock(&s_lock);
}

bool toner_to_save(int i, toner_data_t *out)
{
    if (!valid(i))
        return false;
    pthread_mutex_lock(&s_lock);
    bool save = s_toner[i].page_dots && s_toner[i].dirty;
    if (save) {
        *out = s_toner[i].d;
        s_toner[i].dirty = false;
    }
    pthread_mutex_unlock(&s_lock);
    return save;
}

void toner_unsaved(int i)
{
    if (!valid(i))
        return;
    pthread_mutex_lock(&s_lock);
    s_toner[i].dirty = true;
    pthread_mutex_unlock(&s_lock);
}

static bool set(int i, int capacity, bool replaced)
{
    if (!valid(i) || capacity < TONER_MIN_CAPACITY || capacity > TONER_MAX_CAPACITY)
        return false;
    pthread_mutex_lock(&s_lock);
    toner_data_t *t = &s_toner[i].d;
    bool ok = s_toner[i].page_dots != 0;
    if (ok) {
        if (replaced) {
            LOGI("[%d] new cartridge of %d pages; the one before: %u sheets, toner for %u pages", i, capacity,
                 (unsigned)t->pages, (unsigned)(t->dots / s_toner[i].page_dots));
            if (t->pages) {     // pressed twice: the one before stays
                t->last_dots = t->dots;
                t->last_pages = t->pages;
                t->known = t->known & TONER_KNOWN ? TONER_LAST_KNOWN : 0;
            }
            t->dots = 0;
            t->pages = 0;
            t->since = clock_now();
            t->known |= TONER_KNOWN;
        }
        t->capacity = (uint32_t)capacity;
        s_toner[i].dirty = true;
    }
    pthread_mutex_unlock(&s_lock);
    return ok;
}

bool toner_replaced(int i, int capacity)
{
    return set(i, capacity, true);
}

bool toner_set_capacity(int i, int capacity)
{
    return set(i, capacity, false);
}

void toner_status(int i, airprint_status_t *st)
{
    if (!valid(i))
        return;
    pthread_mutex_lock(&s_lock);
    const toner_data_t *t = &s_toner[i].d;
    uint32_t page = s_toner[i].page_dots;
    if (page) {
        st->toner.counted = true;
        st->toner.known = t->known & TONER_KNOWN;
        st->toner.last_known = t->known & TONER_LAST_KNOWN;
        st->toner.capacity = (int)t->capacity;
        st->toner.pages = (int)t->pages;
        st->toner.used10 = (int)(t->dots * 10 / page);
        st->toner.last_pages = (int)t->last_pages;
        st->toner.last_used10 = (int)(t->last_dots * 10 / page);
        st->toner.since = t->since;
        // never 0 %: whether it is empty is for the printer to say
        if (st->toner.known && st->nsupplies == 1 && st->supply[0].level == -2) {
            int64_t left = 100 - (int64_t)(t->dots / page) * 100 / t->capacity;
            for (int k = 0; k < st->nreasons; k++) {    // the printer knows better when it runs out
                if (!strcmp(st->reasons[k], "marker-supply-low-warning") && left > 10)
                    left = 10;
                if (!strcmp(st->reasons[k], "marker-supply-empty-error"))
                    left = 1;
            }
            st->supply[0].level = left < 1 ? 1 : (int)left;
            st->toner.estimated = true;
        }
    }
    pthread_mutex_unlock(&s_lock);
}

static void reply(airprint_http_t *h, const char *status, const char *text)
{
    airprint_http_send_ex(h, status, "text/plain; charset=utf-8", "Cache-Control: no-store\r\n", text, strlen(text));
}

bool toner_http(airprint_http_t *h, const char *method, const char *path)
{
    if (strcmp(path, "/api/toner") != 0)
        return false;
    char body[48], what[12];
    int printer, pages, end = 0;
    // the length is only told for a request with the page's own header, which
    // another site's page cannot send
    int64_t n = airprint_http_webdav_length(h);
    bool ok = !strcmp(method, "POST") && n > 0 && n < (int64_t)sizeof(body) &&
              airprint_http_read_body(h, body, (size_t)n) == (int)n;
    if (ok) {
        body[n] = 0;
        ok = sscanf(body, "%4d %11s %6d%n", &printer, what, &pages, &end) == 3 && end == (int)n &&
             (!strcmp(what, "new") ? toner_replaced(printer, pages)
                                   : !strcmp(what, "capacity") && toner_set_capacity(printer, pages));
    }
    if (ok) {
        airprint_status_changed(printer);
        events_poke();
        reply(h, "200 OK", "Saved");
    } else {
        reply(h, "400 Bad Request", "Invalid toner request");
    }
    return true;
}
