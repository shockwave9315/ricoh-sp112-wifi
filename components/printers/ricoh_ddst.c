// Ricoh SP 112: a host-based mono laser speaking DDST. The host renders; the
// printer takes PJL with each page as one JBIG image (jbig/: JBIG-KIT,
// GPL-2.0+, jbig/COPYING). The stream is the one Ricoh's Windows driver
// writes, byte for byte but for the time and the names (host/ricoh_test.c
// ref). The format was first learned from two CUPS filters that print on real
// SP 112s (https://github.com/theChaosCoder/ricoh-sp112-ddst and
// https://github.com/nyejon/ricoh-sp112-cups); no code is taken from them.
//
//   ESC%-12345X@PJL                 the job: time, name, COMPRESS=JBIG, user
//   @PJL SET PAGESTATUS=START       a page: paper, size in pixels, resolution
//   @PJL SET IMAGELEN=n  + n bytes  the JBIG image: its 20-byte header and 64 KB,
//                                   then pieces of 64 KB
//   @PJL SET PAGESTATUS=END
//   @PJL EOJ  ESC%-12345X
//
// The JBIG image is the whole sheet from the paper's corner: one plane, no
// layers, stripes of 128 lines, two-line template, typical prediction, no
// adaptive template (pbmtojbg -q -o 3 -p 72 -m 0). It is encoded line by line
// (jbig85), so no bitmap of the page (4.3 MB) is needed.
//
// A page is kept compressed (PSRAM) and sent when it is complete: a laser does
// not wait for data that trickles in at the client's pace (see
// brother_laser.c). A page there is no memory for ends the job before any of
// it is sent; the pages before it print. It is kept in the pieces it is sent
// in, not in one growing block: that would need twice the room to move.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "jbig85.h"
#include "printer_driver.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define PIECE_MALLOC(n) heap_caps_malloc_prefer((n), 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT)
// what the pages leave for everything else (WiFi and lwIP buffers may live there)
#define PIECE_ROOM(n) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= (n) + 192 * 1024)
#else
#define PIECE_MALLOC(n) malloc(n)
#ifndef PIECE_ROOM      // host/ricoh_test.c runs out of memory on purpose
#define PIECE_ROOM(n) true
#endif
#endif

#define OUT_DPI 600
#define BIH 20                  // the JBIG header, on top of the first piece
#define PIECE 65536             // bytes of JBIG after one IMAGELEN
#define MAX_PIECES 96           // 6 MB; noise, the worst a sheet can hold, is under 5
#define STRIPE 128
#define REQ_VENDOR_IN 0xc1      // bmRequestType: vendor, interface, device to host
#define REQ_TONER 0x95          // 8 bytes; the toner band in the last two
#define REQ_STATUS 0x09         // text lines, one of them CODE=nnnnnn
#define BIH_ORDER 18            // offset of the order byte in the JBIG header

// the sheet in pixels at 600 dpi, as the Windows driver sends it. Same order
// as PAPERS.
typedef struct {
    const char *pjl;
    int width, height;
} ricoh_paper_t;

static const ricoh_paper_t RICOH_PAPERS[] = {
    {"A4", 4961, 7016},
    {"LETTER", 5100, 6600},
    {"A5", 3496, 4961},
};

// Clustered-dot screen (45 degrees, 106 lines per inch): lasers print isolated
// dots poorly, so dots grow from the centres of the cells
static const uint8_t CLUSTER[8][8] = {
    {24, 10, 12, 26, 35, 47, 49, 37}, {8, 0, 2, 14, 45, 59, 61, 51},  {22, 6, 4, 16, 43, 57, 63, 53},
    {30, 20, 18, 28, 33, 41, 55, 39}, {34, 46, 48, 36, 25, 11, 13, 27}, {44, 58, 60, 50, 9, 1, 3, 15},
    {42, 56, 62, 52, 23, 7, 5, 17},   {32, 40, 54, 38, 31, 21, 19, 29},
};

// The darkness (0..255) above which the n-th dot of a cell prints. Toner
// spreads, so mid-tones get fewer dots than their darkness asks for: 50 % gray
// is 42 % dots. The curve is the Windows driver's, measured on a gray ramp it
// printed to a file (65 steps).
static const uint8_t TONE[64] = {
    0, 2, 4, 8, 11, 15, 21, 29, 34, 39, 44, 49, 53, 58, 63, 67,
    73, 79, 83, 88, 92, 96, 101, 106, 111, 120, 126, 132, 137, 142, 146, 151,
    154, 158, 164, 169, 173, 178, 183, 187, 191, 194, 197, 200, 203, 206, 211, 215,
    218, 221, 226, 233, 238, 240, 241, 243, 245, 246, 248, 250, 251, 252, 253, 254,
};

typedef struct {
    printer_io_t io;
    int err;
    const ricoh_paper_t *paper;
    int scale;                  // output pixels per source pixel (2 at 300 dpi)
    uint8_t thresh[8][8];       // toner where darkness is above
    int bytes;                  // per output line
    int src_w, bytes_pp;
    int y;                      // next output line
    bool in_page;
    bool job_sent;              // the job header went out
    struct jbg85_enc_state enc;
    size_t enc_len;             // JBIG bytes of this page so far
    uint8_t *lines;             // the last three lines (the encoder looks back two)
    uint8_t *piece[MAX_PIECES]; // them, as they are sent: BIH + PIECE bytes, then PIECE each
    int npieces;                // allocated; the next page uses them again
    bool full;                  // no memory for the rest of the page
    uint32_t pages, dots;
    uint64_t bytes_out;
} ricoh_job_t;

static void emit(ricoh_job_t *j, const void *data, size_t len)
{
    if (j->err || !len)
        return;
    if (j->io.write(j->io.ctx, data, len) < 0)
        j->err = -1;
    else
        j->bytes_out += len;
}

static void emit_str(ricoh_job_t *j, const char *s)
{
    emit(j, s, strlen(s));
}

static void send_job_header(ricoh_job_t *j)
{
    char h[256], ts[32];
    time_t now = time(NULL);
    struct tm tm;
    if (j->job_sent)
        return;
    localtime_r(&now, &tm);
    strftime(ts, sizeof(ts), "%Y/%m/%d %H:%M:%S", &tm);
    snprintf(h, sizeof(h),
             "\x1b%%-12345X@PJL\r\n"
             "@PJL SET TIMESTAMP=%s\r\n"
             "@PJL SET FILENAME=Document\r\n"
             "@PJL SET COMPRESS=JBIG\r\n"
             "@PJL SET USERNAME=AirPrint\r\n"
             "@PJL SET COVER=OFF\r\n"
             "@PJL SET HOLD=OFF\r\n",
             ts);
    emit_str(j, h);
    j->job_sent = true;
}

static size_t piece_size(int k)
{
    return k ? PIECE : BIH + PIECE;
}

static void send_page(ricoh_job_t *j)
{
    char h[384];
    send_job_header(j);
    snprintf(h, sizeof(h),
             "@PJL SET PAGESTATUS=START\r\n"
             "@PJL SET COPIES=1\r\n"
             "@PJL SET MEDIASOURCE=TRAY1\r\n"
             "@PJL SET MEDIATYPE=PLAINRECYCLE\r\n"
             "@PJL SET PAPER=%s\r\n"
             "@PJL SET PAPERWIDTH=%d\r\n"
             "@PJL SET PAPERLENGTH=%d\r\n"
             "@PJL SET RESOLUTION=%d\r\n",
             j->paper->pjl, j->paper->width, j->paper->height, OUT_DPI);
    emit_str(j, h);
    // jbig85 leaves the order byte 0; the printer's own driver has
    // ILEAVE | SMID there (the same data with one plane and no layers)
    j->piece[0][BIH_ORDER] = 3;
    size_t left = j->enc_len;
    for (int k = 0; left && !j->err; k++) {
        size_t n = left < piece_size(k) ? left : piece_size(k);
        snprintf(h, sizeof(h), "@PJL SET IMAGELEN=%u\r\n", (unsigned)n);
        emit_str(j, h);
        emit(j, j->piece[k], n);
        left -= n;
    }
    snprintf(h, sizeof(h), "@PJL SET DOTCOUNT=%u\r\n@PJL SET PAGESTATUS=END\r\n", (unsigned)j->dots);
    emit_str(j, h);
}

// The encoder's output
static void jbig_out(unsigned char *start, size_t len, void *user)
{
    ricoh_job_t *j = user;
    while (len && !j->full) {
        int k = j->enc_len < piece_size(0) ? 0 : 1 + (int)((j->enc_len - piece_size(0)) / PIECE);
        size_t off = k ? (j->enc_len - piece_size(0)) % PIECE : j->enc_len;
        if (k == j->npieces) {
            // the first piece is needed in any case; more only if there is room
            uint8_t *p = k < MAX_PIECES && (!k || PIECE_ROOM(piece_size(k))) ? PIECE_MALLOC(piece_size(k)) : NULL;
            if (!p) {
                j->full = true;
                return;
            }
            j->piece[j->npieces++] = p;
        }
        size_t n = piece_size(k) - off < len ? piece_size(k) - off : len;
        memcpy(j->piece[k] + off, start, n);
        j->enc_len += n;
        start += n;
        len -= n;
    }
}

static uint8_t *line_buf(ricoh_job_t *j, int y)
{
    return j->lines + (size_t)((y + 3) % 3) * j->bytes;
}

// Encodes output line j->y from line_buf(j, j->y)
static void put_line(ricoh_job_t *j)
{
    if (!j->full)
        jbg85_enc_lineout(&j->enc, line_buf(j, j->y), line_buf(j, j->y - 1), line_buf(j, j->y - 2));
    j->y++;
}

static void white_until(ricoh_job_t *j, int y)
{
    while (j->y < y && j->y < j->paper->height && !j->full) {
        memset(line_buf(j, j->y), 0, j->bytes);
        put_line(j);
    }
}

static void *job_begin(const printer_driver_t *d, const printer_io_t *io, int dpi, int paper, int sides)
{
    if (paper < 0 || paper >= d->npapers || (dpi != 300 && dpi != 600))
        return NULL;
    ricoh_job_t *j = calloc(1, sizeof(*j));
    if (!j)
        return NULL;
    j->io = *io;
    j->paper = &RICOH_PAPERS[paper];
    j->scale = OUT_DPI / dpi;
    j->bytes = (j->paper->width + 7) / 8;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            j->thresh[y][x] = TONE[CLUSTER[y][x]];
    j->lines = malloc((size_t)j->bytes * 3);
    if (!j->lines) {
        free(j);
        return NULL;
    }
    return j;   // the header is sent with the first page
}

static int page_begin(void *job, int src_w, int src_h, int bytes_pp)
{
    ricoh_job_t *j = job;
    if (j->err)
        return j->err;
    j->src_w = src_w;
    j->bytes_pp = bytes_pp;
    j->y = 0;
    j->dots = 0;
    j->enc_len = 0;
    j->full = false;
    jbg85_enc_init(&j->enc, j->paper->width, j->paper->height, jbig_out, j);
    jbg85_enc_options(&j->enc, JBG_LRLTWO | JBG_TPBON, STRIPE, 0);
    j->in_page = true;
    return 0;
}

static int page_line(void *job, int y, const uint8_t *px)
{
    ricoh_job_t *j = job;
    int first = y * j->scale;
    white_until(j, first);          // a gap is white
    if (!px) {
        white_until(j, first + j->scale);
        return j->full ? PRINTER_PAGE_TOO_COMPLEX : 0;
    }
    int n = j->paper->width / j->scale;
    if (n > j->src_w)
        n = j->src_w;
    for (int k = 0; k < j->scale && j->y < j->paper->height && !j->full; k++) {
        uint8_t *row = line_buf(j, j->y);
        const uint8_t *th = j->thresh[j->y & 7];
        const uint8_t *s = px;
        memset(row, 0, j->bytes);
        for (int x = 0; x < n; x++, s += j->bytes_pp) {
            // white stays exactly 255: the weights add up to 256
            int d = 255 - (j->bytes_pp == 3 ? (s[0] * 77 + s[1] * 150 + s[2] * 29) >> 8 : s[0]);
            if (!d)
                continue;
            for (int o = x * j->scale; o < (x + 1) * j->scale; o++)
                if (d > th[o & 7]) {
                    row[o >> 3] |= 0x80 >> (o & 7);
                    j->dots++;
                }
        }
        put_line(j);
    }
    return j->full ? PRINTER_PAGE_TOO_COMPLEX : 0;
}

static int page_end(void *job)
{
    ricoh_job_t *j = job;
    if (!j->in_page)
        return j->err;
    j->in_page = false;
    white_until(j, j->paper->height);   // the rest of the sheet
    if (j->full)
        return PRINTER_PAGE_TOO_COMPLEX;    // nothing of it was sent
    send_page(j);
    // the page's last bytes too: the next page may take long to arrive
    if (!j->err && j->io.sync && j->io.sync(j->io.ctx, NULL) < 0)
        j->err = -1;
    if (!j->err) {
        j->pages++;
        if (j->io.toner)
            j->io.toner(j->io.ctx, j->dots);
    }
    return j->err;
}

static int job_finish(ricoh_job_t *j)
{
    if (j->job_sent)
        emit_str(j, "@PJL EOJ\r\n\x1b%-12345X\r\n");
    int ret = j->err;
    for (int k = 0; k < j->npieces; k++)
        free(j->piece[k]);
    free(j->lines);
    free(j);
    return ret;
}

static int job_end(void *job)
{
    ricoh_job_t *j = job;
    if (j->in_page)
        page_end(j);
    return job_finish(j);
}

// An aborted job: the page in progress never reached the printer and is
// dropped; the ones before it are complete, so the stream ends properly
static int job_abort(void *job)
{
    return job_finish(job);
}

static void job_stats(void *job, char *buf, size_t n)
{
    ricoh_job_t *j = job;
    snprintf(buf, n, "%u pages, %llu bytes to the printer%s", (unsigned)j->pages, (unsigned long long)j->bytes_out,
             j->full ? " (no memory for the next page)" : "");
}

// The button's test page, A4: a frame 1 mm inside the printable area, a black
// square in the top left corner (which way is up), a gray ramp in 11 steps,
// lines 1, 2 and 4 pixels wide, a 2 mm checkerboard. No text (no font here).
static int test_page(const printer_driver_t *d, const printer_io_t *io, int dpi, const char *label)
{
    ricoh_job_t *j = job_begin(d, io, dpi, 0, PRINTER_SIDES_ONE);
    if (!j)
        return -1;
    int w = j->paper->width / j->scale, h = j->paper->height / j->scale;
    uint8_t *line = malloc(w);
    int ret = line ? page_begin(j, w, h, 1) : -1;
    int mm = dpi * 10 / 254;    // pixels in 1 mm (rounded down)
    int fx0 = d->margin_left * dpi / 2540 + mm, fx1 = w - d->margin_right * dpi / 2540 - mm;
    int fy0 = d->margin_top * dpi / 2540 + mm, fy1 = h - d->margin_bottom * dpi / 2540 - mm;
    int t = mm / 2;             // the frame's width
    for (int y = 0; y < h && !ret; y++) {
        memset(line, 255, w);
        if (y >= fy0 && y < fy1) {
            if (y < fy0 + t || y >= fy1 - t)
                memset(line + fx0, 0, fx1 - fx0);
            memset(line + fx0, 0, t);
            memset(line + fx1 - t, 0, t);
        }
        if (y >= fy0 + 3 * mm && y < fy0 + 11 * mm)
            memset(line + fx0 + 3 * mm, 0, 8 * mm);
        int top = y - 30 * mm, band = top / (20 * mm);      // rows of 15 mm, every 20 mm
        if (top >= 0 && top % (20 * mm) < 15 * mm)
            for (int x = 15 * mm; x < w - 15 * mm; x++) {
                int cx = x - 15 * mm;
                if (band == 0 && cx / (16 * mm) < 11 && cx % (16 * mm) < 14 * mm)
                    line[x] = (uint8_t)(255 - cx / (16 * mm) * 255 / 10);
                else if (band == 1 && cx / (60 * mm) < 3 && !((cx >> (cx / (60 * mm))) & 1))
                    line[x] = 0;
                else if (band == 2 && !((cx / (2 * mm) + top / (2 * mm)) & 1))
                    line[x] = 0;
            }
        ret = page_line(j, y, line);
        if ((y & 63) == 63 && io->progress)
            io->progress(io->ctx, y + 1, h);
    }
    free(line);
    int end = ret ? job_abort(j) : job_end(j);
    return ret ? -1 : end;
}

// ---------------------------------------------------------------------------
// status. Requests, toner bands and codes: nyejon/ricoh-sp112-cups,
// docs/toner-status.md (found there in Ricoh's Windows monitor).

// The six digits of the reply's only CODE= line, -1 if there is no such line
// (s: len bytes and a 0)
static int status_code(const char *s, size_t len)
{
    int code = -1;
    for (const char *p = s; *p;) {
        size_t n = strcspn(p, "\r\n\f");
        if (n >= 5 && !memcmp(p, "CODE=", 5)) {
            // a line that was cut off, or a second one: nothing to rely on
            if (n != 11 || p + n == s + len || strspn(p + 5, "0123456789") != 6 || code >= 0)
                return -1;
            code = atoi(p + 5);
        }
        p += n + (p[n] != 0);
    }
    return code;
}

// "CODE=100001;TONER=4;", each only if the printer answered
static void query(int (*ctrl_in)(void *, uint8_t, uint8_t, uint16_t, uint16_t, uint8_t *, size_t), void *ctx,
                  char *data, size_t n)
{
    size_t p = 0;
    data[0] = 0;
    uint8_t *buf = malloc(1024 + 1);
    if (!buf)
        return;
    int got = ctrl_in(ctx, REQ_VENDOR_IN, REQ_STATUS, 0, 0x100, buf, 1024);
    if (got > 0) {
        buf[got] = 0;
        int code = status_code((char *)buf, (size_t)got);
        if (code >= 0)
            p = (size_t)snprintf(data, n, "CODE=%d;", code);
    }
    if (ctrl_in(ctx, REQ_VENDOR_IN, REQ_TONER, 0, 0, buf, 8) == 8 && p < n)
        snprintf(data + p, n - p, "TONER=%d;", buf[6] | buf[7] << 8);
    free(buf);
}

static const struct {
    int code;
    int activity;
    const char *reason;         // NULL: only a message
    const char *message;
} CODES[] = {
    {100001, PRINTER_READY, NULL, ""},
    {100003, PRINTER_WORKING, NULL, "Warming up"},
    {100006, PRINTER_WORKING, NULL, "Canceling"},
    {100010, PRINTER_READY, NULL, "Energy saver"},
    {100011, PRINTER_READY, NULL, "Energy saver"},
    {100013, PRINTER_WORKING, NULL, "Printing"},
    {100014, PRINTER_WORKING, NULL, "Printing"},
    {100026, PRINTER_WORKING, NULL, "Starting up"},
    {101012, PRINTER_NEEDS_HELP, "media-needed-error", "Wrong paper size"},
    {101013, PRINTER_NEEDS_HELP, "media-needed-error", "Wrong paper size"},
    {101015, PRINTER_NEEDS_HELP, "media-empty-error", "Out of paper or not fed"},
    {101016, PRINTER_NEEDS_HELP, "media-needed-error", "Wrong paper type"},
    {101019, PRINTER_NEEDS_HELP, "media-empty-error", "Out of paper or not fed"},
    {102003, PRINTER_NEEDS_HELP, "cover-open-error", "Cover open"},
    {102012, PRINTER_READY, "marker-supply-low-warning", "Toner low"},
    {102016, PRINTER_NEEDS_HELP, "marker-supply-empty-error", "Toner empty"},
    {102035, PRINTER_NEEDS_HELP, "marker-supply-missing-error", "Toner cartridge missing"},
    {102036, PRINTER_NEEDS_HELP, "media-needed-warning", "Turn the paper over"},
    {102037, PRINTER_NEEDS_HELP, "marker-supply-empty-error", "Toner empty"},
    {102038, PRINTER_NEEDS_HELP, "cover-open-error", "Open the front output cover"},
    {102084, PRINTER_WORKING, "other-warning", "Cooling down"},
    {104028, PRINTER_NEEDS_HELP, "other-error", "Printer memory full"},
    {104029, PRINTER_NEEDS_HELP, "other-error", "Printer memory full"},
};

static int field(const char *data, const char *key)
{
    const char *p = data ? strstr(data, key) : NULL;
    return p ? atoi(p + strlen(key)) : -1;
}

static void status(const char *state, const char *detail, const char *data, airprint_status_t *st)
{
    (void)state;
    (void)detail;
    int code = field(data, "CODE="), band = field(data, "TONER=");
    const char *reason = NULL;
    for (size_t i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++)
        if (CODES[i].code == code) {
            reason = CODES[i].reason;
            st->activity = CODES[i].activity;
            snprintf(st->message, sizeof(st->message), "%s", CODES[i].message);
        }
    if (code >= 104030 && code <= 104050) {
        reason = "other-error";
        st->activity = PRINTER_NEEDS_HELP;
        snprintf(st->message, sizeof(st->message), "Printer fault %d", code);
    } else if (!st->message[0] && code >= 101000) {
        // an unknown code: shown as it is, not taken for ready
        reason = "other-warning";
        snprintf(st->message, sizeof(st->message), "Printer code %d", code);
    }
    const int max = sizeof(st->reasons) / sizeof(st->reasons[0]);
    if (reason && st->nreasons < max)
        st->reasons[st->nreasons++] = reason;
    // bands of 10 %: the middle of one. 0 is "empty or unknown": empty only if
    // the code says so.
    int level = code == 102016 || code == 102037 ? 0 : band >= 1 && band <= 10 ? band * 10 - 5 : -2;
    if (level > 0 && level <= 10 && !(reason && strstr(reason, "marker-supply")) && st->nreasons < max) {
        st->reasons[st->nreasons++] = "marker-supply-low-warning";
        if (!st->message[0])
            snprintf(st->message, sizeof(st->message), "Toner low");
    }
    st->nsupplies = 1;
    st->supply[0].name = "Black";
    st->supply[0].color = "#000000";
    st->supply[0].type = "toner";
    st->supply[0].level = level;
}

static const printer_paper_t PAPERS[] = {
    {"A4", "iso_a4_210x297mm", 21000, 29700},
    {"Letter", "na_letter_8.5x11in", 21590, 27940},
    {"A5", "iso_a5_148x210mm", 14800, 21000},
};

// USB id and model name as nyejon/ricoh-sp112-cups found them on an SP 112;
// 4.62 mm (0.182 in) borders as in Ricoh's Windows driver
const printer_driver_t ricoh_sp112_driver = {
    .id = "ricoh-sp112",
    .make_model = "Ricoh SP 112",
    .usb_mfg = "RICOH",
    .usb_mdl = "SP 112 DDST",
    .usb_vid = 0x05ca,
    .usb_pid = 0x0447,
    .color = false,
    .scanner = PRINTER_SCANNER_NONE,
    .resolutions = {300, 600},
    .nresolutions = 2,
    .papers = PAPERS,
    // A5 works but is not offered: every paper listed is announced as loaded
    // (media-ready), and a phone may then pick A5 with A4 in the tray
    .npapers = 2,
    // the cartridge: 1200 pages by ISO/IEC 19752, as Ricoh says
    .page_dots = 4961 * 7016 / 20,
    .toner_pages = 1200,
    .margin_left = 463,
    .margin_right = 463,
    .margin_top = 463,
    .margin_bottom = 463,
    .job_begin = job_begin,
    .page_begin = page_begin,
    .page_line = page_line,
    .page_end = page_end,
    .job_end = job_end,
    .job_abort = job_abort,
    .job_stats = job_stats,
    .test_page = test_page,
    .query = query,
    .status = status,
};
