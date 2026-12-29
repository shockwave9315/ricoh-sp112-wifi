// Damaged documents and requests, with the sanitizers on: URF and PWG raster
// through the server's decoder into the Ricoh driver, and IPP requests.
//   fuzz_test <seconds> <seed>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ipp.h"
#include "printer_driver.h"
#include "raster.h"

extern const printer_driver_t ricoh_sp112_driver;

static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }

typedef struct { const uint8_t *p; size_t n, o; } src_t;
static int src_read(void *ctx, uint8_t *b, size_t n)
{
    src_t *s = ctx;
    size_t k = s->n - s->o < n ? s->n - s->o : n;
    if (k > 1 && rnd() % 4 == 0)
        k = 1 + rnd() % k;
    memcpy(b, s->p + s->o, k);
    s->o += k;
    return (int)k;
}
static int src_exact(void *ctx, uint8_t *b, size_t n)
{
    size_t got = 0;
    while (got < n) {
        int k = src_read(ctx, b + got, n - got);
        if (k <= 0)
            return -1;
        got += (size_t)k;
    }
    return (int)n;
}

static size_t sent;
static int wr(void *ctx, const uint8_t *d, size_t n)
{
    static volatile uint8_t x;
    for (size_t i = 0; i < n; i += 97)
        x ^= d[i];
    sent += n;
    return 0;
}
static void *job;
static long lines;
static int page_begin(void *u, const raster_page_t *pg)
{
    if (!printer_driver_has_dpi(&ricoh_sp112_driver, pg->dpi))
        return 2;
    static printer_io_t io = {.write = wr};
    int paper = printer_driver_paper_for(&ricoh_sp112_driver, pg->width, pg->height, pg->dpi);
    if (paper < 0)
        return 2;
    if (!job)
        job = ricoh_sp112_driver.job_begin(&ricoh_sp112_driver, &io, pg->dpi, paper, 0);
    return ricoh_sp112_driver.page_begin(job, pg->width, pg->height, pg->bytes_pp) ? 4 : 0;
}
static int line(void *u, int y, const uint8_t *px) { return ++lines > 9000 ? 5 : ricoh_sp112_driver.page_line(job, y, px); }
static int page_end(void *u, const raster_page_t *pg) { return ricoh_sp112_driver.page_end(job); }

static void be(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

int main(int argc, char **argv)
{
    int secs = argc > 1 ? atoi(argv[1]) : 10;
    rs = (argc > 2 ? strtoul(argv[2], NULL, 10) : 1) * 2654435761u | 1;
    static uint8_t b[70000];
    long docs = 0, ok = 0, reqs = 0, rok = 0;
    time_t end = time(NULL) + secs;
    while (time(NULL) < end) {
        if (rnd() % 3) {
            // a document: a header that is right or nearly, then packets or noise
            bool urf = rnd() % 2;
            int w = rnd() % 8 ? 2480 : 1 + rnd() % 20100, h = rnd() % 4 ? 1 + rnd() % 60 : rnd() % 31000, bpp = rnd() % 2 ? 1 : 3;
            size_t n;
            memset(b, 0, 2000);
            if (urf) {
                memcpy(b, "UNIRAST", 8);
                be(b + 8, rnd() % 3);
                b[12] = bpp * 8; b[13] = bpp == 1 ? 0 : 1;
                be(b + 24, w); be(b + 28, h); be(b + 32, rnd() % 8 ? 300 : 600);
                n = 44;
            } else {
                memcpy(b, "RaS2", 4);
                uint8_t *q = b + 4;
                be(q + 276, 300); be(q + 280, 300); be(q + 372, w); be(q + 376, h); be(q + 388, bpp * 8); be(q + 400, bpp == 1 ? 18 : 19);
                n = 1800;
            }
            size_t head = n, total = n + rnd() % 60000;
            while (n < total) {
                b[n++] = rnd() % 16;                        // line repeat
                for (int x = 0; x < w && n < total;) {
                    int k = 1 + rnd() % 128;
                    if (k > w - x && rnd() % 200)
                        k = w - x;
                    if (rnd() % 20 == 0) { b[n++] = 128; break; }
                    if (rnd() % 2 || k == 1) { b[n++] = k - 1; for (int i = 0; i < bpp; i++) b[n++] = rnd(); }
                    else { b[n++] = 257 - k; for (int i = 0; i < k * bpp && n < total; i++) b[n++] = rnd(); }
                    x += k;
                }
            }
            for (int m = rnd() % 4; m > 0; m--)
                b[rnd() % 3 ? rnd() % n : rnd() % head] = rnd();
            src_t s = {malloc(n), n, 0};                    // exact size, for the sanitizer
            memcpy((void *)s.p, b, n);
            raster_cb_t cb = {page_begin, line, page_end};
            lines = 0;
            int r = raster_decode(src_read, &s, &cb, NULL);
            if (job)
                (r > 0 ? ricoh_sp112_driver.job_end : ricoh_sp112_driver.job_abort)(job);
            job = NULL;
            free((void *)s.p);
            docs++;
            ok += r > 0;
        } else {
            size_t n = 0;
            be(b, 0x01010002); b[1] = rnd() % 3; be(b + 4, rnd());
            n = 8;
            for (int g = rnd() % 200; g > 0; g--) {
                if (rnd() % 10 == 0) { b[n++] = 1 + rnd() % 5; continue; }
                static const uint8_t TAGS[] = {0x21, 0x22, 0x23, 0x30, 0x31, 0x32, 0x33, 0x34, 0x37, 0x41, 0x44, 0x45, 0x47, 0x49, 0x4a};
                b[n++] = TAGS[rnd() % sizeof(TAGS)];
                for (int part = 0; part < 2; part++) {
                    size_t len = rnd() % 50 ? rnd() % 40 : rnd() % 3000;
                    size_t say = rnd() % 300 ? len : rnd() % 65536;
                    if (n + len + 40 > 60000) len = say = 0;
                    b[n++] = say >> 8; b[n++] = say;
                    for (size_t i = 0; i < len; i++) b[n++] = rnd();
                }
            }
            if (rnd() % 10) b[n++] = 3;
            src_t s = {malloc(n), n, 0};
            memcpy((void *)s.p, b, n);
            ipp_request_t *q = malloc(sizeof(*q));
            int r = ipp_request_read(q, src_exact, &s);
            if (!r) {
                char t[64];
                ipp_attr_str(ipp_find(q, 0, "job-name"), t, sizeof(t));
                for (int i = 0; i < q->nattrs; i++) { ipp_attr_str(&q->attrs[i], t, sizeof(t)); ipp_attr_int(&q->attrs[i], 0); ipp_attr_is(&q->attrs[i], "a4"); }
                rok++;
            }
            ipp_request_free(q);
            free(q);
            free((void *)s.p);
            reqs++;
        }
    }
    printf("fuzz_test seed %s: %ld documents (%ld printed), %ld requests (%ld accepted), no errors\n", argc > 2 ? argv[2] : "1", docs, ok, reqs, rok);
    return 0;
}
