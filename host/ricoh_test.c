// Checks the Ricoh SP 112 driver without a printer: prints pages through it,
// takes the PJL apart, and compares each JBIG image byte for byte with what
// JBIG-KIT's page encoder writes with the settings of Ricoh's own driver;
// decodes it back and compares the pixels.
//   ricoh_test                 the checks
//   ricoh_test random n seed   n A4 pages of random text-like marks
//   ricoh_test page out.prn    the driver's test page
//   ricoh_test ref in.prn...   pages Ricoh's Windows driver printed to a file
//                              (600 dpi): their pixels, printed again through
//                              our driver, must give the same stream but for
//                              the time and the names. The files hold the
//                              Windows user name: keep them out of the repo.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long room = 1L << 40;    // what PIECE_ROOM finds free
#define PIECE_ROOM(n) (room >= (long)(n) ? (room -= (long)(n), 1) : 0)
#include "../components/printers/ricoh_ddst.c"
#include "jbig.h"

typedef struct { uint8_t *p; size_t n, cap, fail_at; } buf_t;
static printer_driver_t drv;    // the driver with its unlisted A5 too
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void add(buf_t *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2;
        b->p = realloc(b->p, b->cap);
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static int wr(void *ctx, const uint8_t *d, size_t n)
{
    buf_t *b = ctx;
    if (b->fail_at && b->n + n > b->fail_at)
        return -1;
    add(b, d, n);
    return 0;
}
static size_t synced;
static int counted;
static uint32_t counted_dots;
static void count(void *ctx, uint32_t dots) { counted++; counted_dots = dots; }
static int sy(void *ctx, const char *what) { synced = ((buf_t *)ctx)->n; return what ? -1 : 0; }
static void enc_out(unsigned char *d, size_t n, void *u) { add(u, d, n); }

typedef struct { int w, h, pieces; char paper[16]; long dots; buf_t img; } page_t;

// The stream's grammar, strictly; returns the number of pages, -1 if broken
static int parse(const buf_t *b, page_t *pg, int max)
{
    size_t o = 0;
    int np = 0, in = 0, head = 0;
    static const char UEL[] = "\x1b%-12345X";
    if (b->n < 14 || memcmp(b->p, "\x1b%-12345X@PJL\r\n", 15))
        return -1;
    o = 15;
    while (o < b->n) {
        char l[200];
        size_t k = 0;
        while (o + k + 1 < b->n && k < 199 && memcmp(b->p + o + k, "\r\n", 2))
            l[k] = b->p[o + k], k++;
        if (k == 199 || o + k + 1 >= b->n)
            return -2;
        l[k] = 0;
        o += k + 2;
        page_t *g = &pg[np];
        if (!strcmp(l, "@PJL EOJ"))
            return !in && b->n - o == 11 && !memcmp(b->p + o, UEL, 9) ? np : -3;
        if (strncmp(l, "@PJL SET ", 9))
            return -4;
        char *v = l + 9;
        if (!strcmp(v, "PAGESTATUS=START")) {
            if (in || np == max || head != 6)
                return -5;
            in = 1;
            memset(g, 0, sizeof(*g));
        } else if (!strcmp(v, "PAGESTATUS=END")) {
            if (!in)
                return -6;
            in = 0;
            np++;
        } else if (!in) {
            head++;
        } else if (!strncmp(v, "PAPER=", 6)) {
            snprintf(g->paper, sizeof(g->paper), "%.15s", v + 6);
        } else if (sscanf(v, "PAPERWIDTH=%d", &g->w) || sscanf(v, "PAPERLENGTH=%d", &g->h) || sscanf(v, "DOTCOUNT=%ld", &g->dots)) {
        } else if (!strncmp(v, "IMAGELEN=", 9)) {
            size_t n = strtoul(v + 9, NULL, 10);
            if (!n || n > PIECE + (g->pieces ? 0 : BIH) || o + n > b->n || (g->pieces && (g->img.n - BIH) % PIECE))
                return -7;
            add(&g->img, b->p + o, n);
            g->pieces++;
            o += n;
        }
    }
    return -8;
}

// Equal, but for zero bytes at the end of a stripe: JBIG-KIT's page encoder
// leaves them out, jbig85 and Ricoh's driver do not
static bool same_jbig(const buf_t *a, const buf_t *ref)
{
    size_t i = 0, k = 0;
    while (i < a->n && k < ref->n) {
        if (a->p[i] == ref->p[k])
            i++, k++;
        else if (!a->p[i] && ref->p[k] == 0xff && k + 1 < ref->n && ref->p[k + 1] == 2)
            i++;
        else
            return false;
    }
    return i == a->n && k == ref->n;
}

// the image against JBIG-KIT, and its pixels
static uint8_t *check_image(page_t *g, const char *what)
{
    struct jbg_dec_state ds;
    jbg_dec_init(&ds);
    size_t used = 0;
    int r = jbg_dec_in(&ds, g->img.p, g->img.n, &used);
    CHECK(r == JBG_EOK && used == g->img.n, "%s: decoder says %d, %zu of %zu", what, r, used, g->img.n);
    CHECK((int)jbg_dec_getwidth(&ds) == g->w && (int)jbg_dec_getheight(&ds) == g->h, "%s: size", what);
    size_t bpl = (g->w + 7) / 8, sz = bpl * g->h;
    uint8_t *bm = calloc(1, sz + 1);
    if (r != JBG_EOK)
        return bm;
    memcpy(bm, jbg_dec_getimage(&ds, 0), sz);
    jbg_dec_free(&ds);
    uint8_t *cp = malloc(sz);
    memcpy(cp, bm, sz);
    unsigned char *planes[1] = {cp};
    struct jbg_enc_state es;
    buf_t ref = {0};
    jbg_enc_init(&es, g->w, g->h, 1, planes, enc_out, &ref);
    jbg_enc_layers(&es, 0);
    jbg_enc_options(&es, JBG_ILEAVE | JBG_SMID, JBG_LRLTWO | JBG_TPBON, 0, 0, -1);
    jbg_enc_out(&es);
    jbg_enc_free(&es);
    CHECK(same_jbig(&g->img, &ref), "%s: differs from JBIG-KIT (%zu, %zu bytes)", what, g->img.n, ref.n);
    long dots = 0;
    for (size_t i = 0; i < sz; i++)
        dots += __builtin_popcount(bm[i]);
    CHECK(dots == g->dots, "%s: DOTCOUNT %ld, %ld dots", what, g->dots, dots);
    free(ref.p);
    free(cp);
    return bm;
}

static uint32_t rs = 1;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; return rs ^= rs << 5; }

enum { TEXT, NOISE, GRAY, WHITE, BLACK };
static void src_line(int kind, uint8_t *l, int w, int bpp, int y)
{
    for (int x = 0; x < w; x++) {
        int v = kind == WHITE ? 255 : kind == BLACK ? 0 : kind == GRAY ? 255 * x / w
              : kind == NOISE ? (int)(rnd() & 255) : ((x * 7 + y * 3) % 97 < 9 && (y / 40) % 3 == 0) ? 0 : 255;
        memset(l + (size_t)x * bpp, v, bpp);
    }
}

static void one(const char *what, int paper, int dpi, int bpp, int kind, int dw, int dh, long mem, int pages)
{
    buf_t out = {0};
    printer_io_t io = {.write = wr, .sync = sy, .toner = count, .ctx = &out};
    counted = 0;
    const printer_driver_t *d = &drv;
    int sw = d->papers[paper].width * dpi / 2540 + dw, sh = d->papers[paper].height * dpi / 2540 + dh;
    room = mem;
    ricoh_job_t *j = d->job_begin(d, &io, dpi, paper, 0);
    uint8_t *l = malloc((size_t)sw * bpp);
    for (int p = 0; p < pages; p++) {
        CHECK(!d->page_begin(j, sw, sh, bpp), "%s begin", what);
        for (int y = 0; y < sh; y++) {
            src_line(kind, l, sw, bpp, y);
            CHECK(!d->page_line(j, y, kind == WHITE && y % 2 ? NULL : l), "%s line %d", what, y);
        }
        CHECK(!d->page_end(j), "%s end", what);
        CHECK(synced == out.n, "%s: page %d not flushed", what, p + 1);
        CHECK(counted == p + 1, "%s: page %d counted %d", what, p + 1, counted);
    }
    CHECK(!d->job_end(j), "%s job end", what);
    page_t pg[4];
    int n = parse(&out, pg, 4);
    CHECK(n == pages, "%s: stream: %d", what, n);
    CHECK(n < 1 || (long)counted_dots == pg[n - 1].dots, "%s: %u dots counted, %ld in the stream", what, (unsigned)counted_dots, pg[n - 1].dots);
    for (int p = 0; p < n; p++) {
        CHECK(!strcmp(pg[p].paper, RICOH_PAPERS[paper].pjl) && pg[p].w == RICOH_PAPERS[paper].width && pg[p].h == RICOH_PAPERS[paper].height, "%s paper", what);
        uint8_t *bm = check_image(&pg[p], what);
        size_t bpl = (pg[p].w + 7) / 8;
        if (kind == TEXT || kind == BLACK || kind == WHITE) {   // black and white must come through exactly
            int sc = 600 / dpi, bad = 0;
            for (int y = 0; y < pg[p].h; y++)
                for (int x = 0; x < pg[p].w; x++) {
                    int sx = x / sc, sy = y / sc, ink = sx < sw && sy < sh && (kind == BLACK || (kind == TEXT && (sx * 7 + sy * 3) % 97 < 9 && (sy / 40) % 3 == 0));
                    bad += ink != ((bm[y * bpl + x / 8] >> (7 - x % 8)) & 1);
                }
            CHECK(!bad, "%s: %d wrong pixels", what, bad);
        }
        if (kind == GRAY)
            for (int c = 0; c < 10; c++) {      // coverage follows the tone curve
                long ink = 0, tot = 0;
                int x0 = pg[p].w * c / 10 & ~7, x1 = pg[p].w * (c + 1) / 10 & ~7;
                for (int y = 0; y < 800; y++)
                    for (int x = x0; x < x1; x++)
                        ink += (bm[y * bpl + x / 8] >> (7 - x % 8)) & 1, tot++;
                // the Windows driver's curve, averaged over the tenth
                static const double WANT[10] = {.867, .750, .637, .544, .455, .387, .309, .228, .145, .069};
                double got = (double)ink / tot, want = WANT[c];
                CHECK(got - want < .02 && want - got < .02, "%s: tenth %d: %.3f for %.3f", what, c, got, want);
            }
        printf("  %-28s page %d: %8zu bytes, %d pieces\n", what, p + 1, pg[p].img.n, pg[p].pieces);
        free(bm);
        free(pg[p].img.p);
    }
    free(l);
    free(out.p);
}

static int sy_dead(void *ctx, const char *what) { return -1; }

// a page the printer did not take is not counted as printed
static void uncounted(const char *what, size_t fail_at, bool sync_fails, bool abort)
{
    buf_t out = {.fail_at = fail_at};
    printer_io_t io = {.write = wr, .sync = sync_fails ? sy_dead : NULL, .toner = count, .ctx = &out};
    room = 1L << 30;
    counted = 0;
    void *j = drv.job_begin(&drv, &io, 600, 0, 0);
    uint8_t *l = malloc(4961);
    CHECK(!drv.page_begin(j, 4961, 7016, 1), "%s: begin", what);
    for (int y = 0; y < 7016; y++) {
        src_line(NOISE, l, 4961, 1, y);
        drv.page_line(j, y, l);
    }
    int e = abort ? drv.job_abort(j) : drv.page_end(j);
    CHECK(!counted && (abort || e < 0), "%s: counted %d, %d", what, counted, e);
    if (!abort)
        drv.job_abort(j);
    free(l);
    free(out.p);
}

// a page left at line `stop`, then abort (or job_end)
static void cut(const char *what, long mem, int stop, bool abort, int want, size_t fail_at)
{
    buf_t out = {.fail_at = fail_at};
    printer_io_t io = {.write = wr, .ctx = &out};
    const printer_driver_t *d = &drv;
    room = mem;
    void *j = d->job_begin(d, &io, 600, 0, 0);
    uint8_t *l = malloc(4961);
    int r = d->page_begin(j, 4961, 7016, 1);
    for (int y = 0; y < stop && !r; y++) {
        src_line(NOISE, l, 4961, 1, y);
        r = d->page_line(j, y, l);
    }
    int e = abort ? d->job_abort(j) : d->job_end(j);
    page_t pg[4];
    if (fail_at) {
        CHECK(e < 0, "%s: a dead printer must fail the job (%d, %d)", what, r, e);
    } else if (!want) {
        CHECK(!e && !out.n, "%s: %zu bytes sent", what, out.n);
    } else {
        int n = parse(&out, pg, 4);
        CHECK(!e && n == want, "%s: stream %d", what, n);
        for (int p = 0; p < n; p++) {
            free(check_image(&pg[p], what));
            free(pg[p].img.p);
        }
    }
    free(l);
    free(out.p);
}

// No memory for the second page: it is refused with nothing of it sent, the
// first one is complete, and the job still ends properly
static void full(void)
{
    buf_t out = {0};
    printer_io_t io = {.write = wr, .ctx = &out};
    static uint8_t l[4961];
    room = 400000;
    void *j = drv.job_begin(&drv, &io, 600, 0, 0);
    int r = drv.page_begin(j, 4961, 7016, 1);
    for (int y = 0; y < 7016 && !r; y++) {
        src_line(TEXT, l, 4961, 1, y);
        r = drv.page_line(j, y, l);
    }
    CHECK(!r && !drv.page_end(j), "the first page");
    size_t sent = out.n;
    int y = 0;
    r = drv.page_begin(j, 4961, 7016, 1);
    for (; y < 7016 && !r; y++) {
        src_line(NOISE, l, 4961, 1, y);
        r = drv.page_line(j, y, l);
    }
    CHECK(r == PRINTER_PAGE_TOO_COMPLEX && y < 7016 && out.n == sent, "full: r %d at line %d, %zu bytes more", r, y, out.n - sent);
    char stats[160];
    drv.job_stats(j, stats, sizeof(stats));
    CHECK(strstr(stats, "no memory"), "%s", stats);
    CHECK(!drv.job_abort(j), "the end of the job");
    page_t pg[4];
    int n = parse(&out, pg, 4);
    CHECK(n == 1, "full: %d pages", n);
    free(check_image(&pg[0], "full"));
    free(pg[0].img.p);
    free(out.p);
}

// the stream without the values that differ from job to job
static void neutral(const buf_t *b, buf_t *o)
{
    static const char *const KEYS[] = {"@PJL SET TIMESTAMP=", "@PJL SET FILENAME=", "@PJL SET USERNAME="};
    size_t i = 0;
    while (i < b->n) {
        size_t skip = 0;
        for (int k = 0; k < 3 && i < 400; k++) {
            size_t n = strlen(KEYS[k]);
            if (i + n < b->n && !memcmp(b->p + i, KEYS[k], n)) {
                add(o, KEYS[k], n);
                for (skip = n; i + skip < b->n && b->p[i + skip] != '\r';)
                    skip++;
                break;
            }
        }
        if (!skip)
            add(o, b->p + i, skip = 1);
        i += skip;
    }
}

static void against_ricoh(const char *path)
{
    buf_t in = {0}, out = {0}, a = {0}, b = {0};
    FILE *f = fopen(path, "rb");
    uint8_t t[65536];
    size_t n;
    CHECK(f, "%s: cannot open", path);
    if (!f)
        return;
    while ((n = fread(t, 1, sizeof(t), f)) > 0)
        add(&in, t, n);
    fclose(f);
    static page_t pg[16];
    int np = parse(&in, pg, 16);
    CHECK(np > 0, "%s: stream %d", path, np);
    if (np <= 0)
        return;
    int paper = 0;
    while (paper < 2 && strcmp(RICOH_PAPERS[paper].pjl, pg[0].paper))
        paper++;
    printer_io_t io = {.write = wr, .ctx = &out};
    void *j = drv.job_begin(&drv, &io, 600, paper, 0);
    for (int p = 0; p < np; p++) {
        uint8_t *bm = check_image(&pg[p], path), *l = malloc(pg[p].w);
        size_t bpl = (pg[p].w + 7) / 8;
        CHECK(!ricoh_sp112_driver.page_begin(j, pg[p].w, pg[p].h, 1), "%s begin", path);
        for (int y = 0; y < pg[p].h; y++) {
            for (int x = 0; x < pg[p].w; x++)
                l[x] = (bm[y * bpl + x / 8] >> (7 - x % 8)) & 1 ? 0 : 255;
            CHECK(!ricoh_sp112_driver.page_line(j, y, l), "%s line", path);
        }
        CHECK(!ricoh_sp112_driver.page_end(j), "%s end", path);
        free(l);
        free(bm);
        free(pg[p].img.p);
    }
    CHECK(!ricoh_sp112_driver.job_end(j), "%s job end", path);
    neutral(&in, &a);
    neutral(&out, &b);
    size_t d = 0;
    while (d < a.n && d < b.n && a.p[d] == b.p[d])
        d++;
    CHECK(a.n == b.n && d == a.n, "%s: differs from Ricoh's driver at byte %zu (%zu, ours %zu)", path, d, a.n, b.n);
    printf("  %s: %d page(s), %zu bytes: %s\n", path, np, a.n, a.n == b.n && d == a.n ? "identical to Ricoh's driver" : "DIFFERENT");
    free(in.p); free(out.p); free(a.p); free(b.p);
}

// Random marks: the content decides how each stripe's data ends, which fixed
// pages rarely hit (an early version cut a stuffed 0 after 0xff there and
// broke one page in twenty)
static void random_page(void)
{
    enum { W = 4961, H = 7016 };
    buf_t out = {0};
    printer_io_t io = {.write = wr, .ctx = &out};
    void *j = drv.job_begin(&drv, &io, 600, 0, 0);
    static uint8_t l[W];
    struct { int x, w; } m[80];
    int left = 0;
    CHECK(!drv.page_begin(j, W, H, 1), "begin");
    for (int y = 0; y < H; y++) {
        if (left-- <= 0) {
            left = 2 + rnd() % 14;
            int n = rnd() % 4 ? rnd() % 80 : 0;
            memset(l, 255, W);
            for (int i = 0; i < n; i++) {
                m[i].x = rnd() % (W - 64);
                m[i].w = 1 + rnd() % 60;
                memset(l + m[i].x, 0, m[i].w);
            }
        }
        CHECK(!drv.page_line(j, y, l), "line");
    }
    CHECK(!drv.page_end(j) && !drv.job_end(j), "end");
    page_t pg[2];
    int n = parse(&out, pg, 2);
    CHECK(n == 1, "random page: stream %d", n);
    if (n == 1) {
        free(check_image(&pg[0], "random page"));
        free(pg[0].img.p);
    }
    free(out.p);
}

// Dots of a flat gray, in percent: the Windows driver's (its gray ramp
// printed to a file), within one dot of the 64 in a cell
static void tones(void)
{
    static const struct { int gray, permille; } T[] = {
        {255, 0}, {252, 31}, {244, 66}, {228, 112}, {204, 186}, {180, 263}, {152, 357}, {128, 417},
        {100, 508}, {76, 587}, {52, 694}, {28, 790}, {16, 821}, {8, 900}, {4, 937}, {0, 1000},
    };
    buf_t out = {0};
    printer_io_t io = {.write = wr, .ctx = &out};
    ricoh_job_t *j = drv.job_begin(&drv, &io, 600, 0, 0);
    long before = 0;
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
        long n = 0;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                n += 255 - T[i].gray > j->thresh[y][x];
        CHECK(labs(n * 1000 / 64 - T[i].permille) <= 16, "gray %d: %ld of 64 dots, Ricoh %d permille", T[i].gray, n,
              T[i].permille);
        CHECK(n >= before, "gray %d lighter than the one before", T[i].gray);
        before = n;
    }
    drv.job_abort(j);
    free(out.p);
}

// a printer that answers the two status requests
typedef struct { const char *text; int len; uint8_t toner[8]; int toner_len; int calls; } fake_t;
static int fake_in(void *ctx, uint8_t type, uint8_t req, uint16_t value, uint16_t index, uint8_t *buf, size_t len)
{
    fake_t *f = ctx;
    f->calls++;
    CHECK(type == 0xc1 && !value, "request type");
    if (req == 0x95) {
        CHECK(len == 8 && !index, "toner request");
        if (f->toner_len > 0)
            memcpy(buf, f->toner, (size_t)f->toner_len);
        return f->toner_len;
    }
    CHECK(req == 0x09 && index == 0x100 && len == 1024, "status request");
    int n = f->len ? f->len : f->text ? (int)strlen(f->text) : -1;
    if (n > 0)
        memcpy(buf, f->text, (size_t)n);
    return n;
}

static void asks(const char *text, int len, int band, int toner_len, const char *want)
{
    fake_t f = {.text = text, .len = len, .toner_len = toner_len, .toner = {[6] = (uint8_t)band, [7] = (uint8_t)(band >> 8)}};
    char data[96];
    ricoh_sp112_driver.query(fake_in, &f, data, sizeof(data));
    CHECK(!strcmp(data, want), "query: \"%s\", not \"%s\"", data, want);
    CHECK(f.calls == 2, "both requests");
}

static void says(const char *data, const char *message, const char *reasons, int level)
{
    airprint_status_t st = {.connected = true};
    char r[200] = "";
    ricoh_sp112_driver.status(NULL, NULL, data, &st);
    for (int i = 0; i < st.nreasons; i++)
        snprintf(r + strlen(r), sizeof(r) - strlen(r), "%s%s", i ? "," : "", st.reasons[i]);
    CHECK(!strcmp(st.message, message) && !strcmp(r, reasons), "%s: \"%s\" (%s)", data ? data : "nothing", st.message, r);
    CHECK(st.nsupplies == 1 && st.supply[0].level == level, "%s: toner %d", data ? data : "nothing", st.supply[0].level);
}

static void statuses(void)
{
    asks("CODE=100011\r\n", 0, 4, 8, "CODE=100011;TONER=4;");
    asks("MODEL=X\r\nCODE=101015\r\nOTHER=1\r\n", 0, 10, 8, "CODE=101015;TONER=10;");
    asks("CODE=100001\0\0\0", 14, 4, 8, "CODE=100001;TONER=4;");   // padded with zeros
    asks("CODE=100001", 0, 4, 8, "TONER=4;");                       // cut off?
    asks("CODE=1000\r\n", 0, 4, 8, "TONER=4;");
    asks("CODE=10001x\r\n", 0, 4, 8, "TONER=4;");
    asks("CODE=100001\r\nCODE=102003\r\n", 0, 4, 8, "TONER=4;");
    asks("XCODE=100001\r\n", 0, 4, 8, "TONER=4;");
    asks("CODE=100001\r\n", 0, 4, 6, "CODE=100001;");               // a short toner reply
    asks(NULL, 0, 0, -1, "");
    static char big[1024];
    memset(big, 'A', sizeof(big));
    asks(big, sizeof(big), 0x1234, 8, "TONER=4660;");

    says(NULL, "", "", -2);
    says("CODE=100001;TONER=4;", "", "", 35);
    says("CODE=100035;TONER=10;", "", "", 95);
    says("CODE=100011;TONER=2;", "Energy saver", "", 15);
    says("CODE=100013;TONER=7;", "Printing", "", 65);
    says("CODE=100007;TONER=0;", "", "", -2);
    says("CODE=100001;TONER=1;", "Toner low", "marker-supply-low-warning", 5);
    says("CODE=100001;TONER=11;", "", "", -2);
    says("TONER=4;", "", "", 35);
    says("CODE=101015;TONER=4;", "Out of paper or not fed", "media-empty-error", 35);
    says("CODE=101012;TONER=1;", "Wrong paper size", "media-needed-error,marker-supply-low-warning", 5);
    says("CODE=102003;", "Cover open", "cover-open-error", -2);
    says("CODE=102012;TONER=1;", "Toner low", "marker-supply-low-warning", 5);
    says("CODE=102016;TONER=0;", "Toner empty", "marker-supply-empty-error", 0);
    says("CODE=102037;TONER=1;", "Toner empty", "marker-supply-empty-error", 0);
    says("CODE=102035;TONER=0;", "Toner cartridge missing", "marker-supply-missing-error", -2);
    says("CODE=102084;TONER=4;", "Cooling down", "other-warning", 35);
    says("CODE=104029;TONER=4;", "Printer memory full", "other-error", 35);
    says("CODE=104030;TONER=4;", "Printer fault 104030", "other-error", 35);
    says("CODE=104050;TONER=4;", "Printer fault 104050", "other-error", 35);
    says("CODE=199999;TONER=4;", "Printer code 199999", "other-warning", 35);
}

int main(int argc, char **argv)
{
    drv = ricoh_sp112_driver;
    drv.npapers = 3;
    if (argc == 4 && !strcmp(argv[1], "random")) {
        rs = strtoul(argv[3], NULL, 10) * 2654435761u | 1;
        for (int i = atoi(argv[2]); i > 0; i--)
            random_page();
        printf("ricoh_test random (seed %s): %d checks, %d failed\n", argv[3], checks, fails);
        return fails != 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "ref")) {
        for (int i = 2; i < argc; i++)
            against_ricoh(argv[i]);
        printf("ricoh_test ref: %d checks, %d failed\n", checks, fails);
        return fails != 0;
    }
    if (argc == 3 && !strcmp(argv[1], "page")) {
        buf_t out = {0};
        printer_io_t io = {.write = wr, .ctx = &out};
        int r = ricoh_sp112_driver.test_page(&ricoh_sp112_driver, &io, 600, "");
        FILE *f = fopen(argv[2], "wb");
        if (r || !f || fwrite(out.p, 1, out.n, f) != out.n || fclose(f))
            return 1;
        page_t pg[4];
        CHECK(parse(&out, pg, 4) == 1, "test page");
        free(check_image(&pg[0], "test page"));
        free(pg[0].img.p);
        free(out.p);
        printf("test page: %d checks, %d failed\n", checks, fails);
        return fails != 0;
    }
    const long MEM = 1L << 40;
    tones();
    statuses();
    for (int i = 0; i < 10; i++)
        random_page();
    one("A4 text", 0, 600, 1, TEXT, 1, 0, MEM, 2);
    one("A4 text RGB", 0, 600, 3, TEXT, 0, 0, MEM, 1);
    one("A4 text 300 dpi", 0, 300, 1, TEXT, 0, 0, MEM, 1);
    one("Letter text", 1, 600, 1, TEXT, 0, 0, MEM, 1);
    one("A5 text", 2, 600, 1, TEXT, 0, 0, MEM, 1);
    one("A4 gray ramp", 0, 600, 1, GRAY, 0, 0, MEM, 1);
    one("A4 noise (worst case)", 0, 600, 1, NOISE, 0, 0, MEM, 1);
    one("A4 white", 0, 600, 1, WHITE, 0, 0, MEM, 1);
    one("A4 black", 0, 600, 3, BLACK, 0, 0, MEM, 1);
    one("small source on A4", 0, 600, 1, TEXT, -700, -900, MEM, 1);
    one("big source on A4", 0, 600, 1, TEXT, 300, 200, MEM, 1);
    uncounted("the printer stops taking the page", 1000, false, false);
    uncounted("the page's end does not reach it", 0, true, false);
    uncounted("a page aborted", 0, false, true);
    cut("abort, spooled", MEM, 3000, true, 0, 0);
    full();
    cut("end within a page", MEM, 3000, false, 1, 0);
    cut("no lines, abort", MEM, 0, true, 0, 0);
    cut("write error", MEM, 7016, false, 0, 300000);
    printf("ricoh_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
