// Exercise a pending job across an attached-driver change without sockets or hardware.
#include <errno.h>
#include <pthread.h>
static int threads_left = 1 << 30;     // pthread_create works this often
static int counted_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *arg)
{
    return threads_left-- > 0 ? pthread_create(t, a, f, arg) : EAGAIN;
}
#define pthread_create counted_create
#include <sys/select.h>
static int select_fails;                // select() fails this often, with select_errno
static int select_errno;
static int failing_select(int n, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
    if (select_fails-- > 0) {
        errno = select_errno;
        return -1;
    }
    return select(n, r, w, e, tv);
}
#define select failing_select
#include "../components/airprint/airprint.c"

extern const printer_driver_t canon_mf220_driver;
extern const printer_driver_t canon_mg2500_driver;

static size_t written;
static int closes;
static int capture_write(void *ctx, const uint8_t *data, size_t len)
{
    written += len;
    return 0;
}
static int capture_close(void *ctx, bool ok)
{
    closes++;
    return 0;
}

static conn_t tiny_urf(void)
{
    conn_t c = {.len = 46, .remaining = 46};
    memcpy(c.buf, "UNIRAST\0", 8);
    c.buf[11] = 1; // one page
    c.buf[12] = 8; // gray
    c.buf[27] = 1; // width
    c.buf[31] = 1; // height
    c.buf[34] = 2;
    c.buf[35] = 88; // 600 dpi
    c.buf[45] = 128; // one white line
    return c;
}

// Both fake drivers accept an opaque token, so a dispatch regression is
// reported by counters instead of interpreting another driver's allocation.
static airprint_config_t *switch_cfg;
static printer_driver_t replacement;
static int switch_at, token, calls[6], wrong_calls;

static void check_owner(void *job, int stage)
{
    if (job != &token)
        wrong_calls++;
    calls[stage]++;
    if (switch_at == stage)
        switch_cfg->driver = &replacement;
}

static void *owner_begin(const printer_driver_t *d, const printer_io_t *io, int dpi, int paper, int sides)
{
    check_owner(&token, 0);
    return &token;
}
static int owner_page(void *job, int w, int h, int bpp) { check_owner(job, 1); return 0; }
static int owner_line(void *job, int y, const uint8_t *px) { check_owner(job, 2); return 0; }
static int owner_page_end(void *job) { check_owner(job, 3); return 0; }
static void owner_stats(void *job, char *buf, size_t n) { check_owner(job, 4); buf[0] = 0; }
static int owner_end(void *job) { check_owner(job, 5); return 0; }
static int wrong_page(void *job, int w, int h, int bpp) { wrong_calls++; return 0; }
static int wrong_line(void *job, int y, const uint8_t *px) { wrong_calls++; return 0; }
static int wrong_end(void *job) { wrong_calls++; return 0; }
static void wrong_stats(void *job, char *buf, size_t n) { wrong_calls++; buf[0] = 0; }

static int driver_switch_tests(airprint_config_t *cfg)
{
    printer_driver_t owner = canon_mf220_driver;
    owner.job_begin = owner_begin;
    owner.page_begin = owner_page;
    owner.page_line = owner_line;
    owner.page_end = owner_page_end;
    owner.job_stats = owner_stats;
    owner.job_end = owner_end;
    replacement = owner;
    replacement.duplex = false;
    replacement.resolutions[0] = 300;
    replacement.nresolutions = 1;
    replacement.page_begin = wrong_page;
    replacement.page_line = wrong_line;
    replacement.page_end = replacement.job_end = wrong_end;
    replacement.job_stats = wrong_stats;
    switch_cfg = cfg;
    int failed = 0;
    for (switch_at = 0; switch_at <= 4; switch_at++) {
        memset(calls, 0, sizeof(calls));
        wrong_calls = closes = 0;
        cfg->driver = &owner;
        job_t pending = {.id = 10 + switch_at, .state = JOB_PENDING, .sides = PRINTER_SIDES_LONG_EDGE};
        s_prn[0].active = &pending;
        conn_t c = tiny_urf();
        c.buf[11] = 2;
        memcpy(c.buf + 46, c.buf + 12, 34);
        c.len = c.remaining = 80;
        int status = print_document(&c, &pending);
        if (status != IPP_OK || pending.state != JOB_COMPLETED || s_prn[0].active || closes != 1 || wrong_calls ||
            calls[0] != 1 || calls[1] != 2 || calls[2] != 2 || calls[3] != 2 || calls[4] != 1 || calls[5] != 1) {
            fprintf(stderr, "FAIL driver switch at callback %d: status %x, wrong %d, callbacks %d/%d/%d/%d/%d/%d\n",
                    switch_at, status, wrong_calls, calls[0], calls[1], calls[2], calls[3], calls[4], calls[5]);
            failed = 1;
        }
    }
    if (!failed)
        puts("driver changes: all pages, statistics and cleanup use the allocating driver");
    return failed;
}

static int full_line(void *job, int y, const uint8_t *px) { return PRINTER_PAGE_TOO_COMPLEX; }
static int broken_line(void *job, int y, const uint8_t *px) { return -1; }

// No memory for a page is not a printer error
static int no_memory_test(airprint_config_t *cfg)
{
    printer_driver_t d = canon_mf220_driver;
    d.job_begin = owner_begin;
    d.page_begin = owner_page;
    d.page_end = owner_page_end;
    d.job_stats = NULL;
    d.job_abort = NULL;
    d.job_end = owner_end;
    cfg->driver = &d;
    switch_at = -1;
    for (int k = 0; k < 2; k++) {
        d.page_line = k ? broken_line : full_line;
        job_t j = {.id = 20 + k, .state = JOB_PENDING, .sides = PRINTER_SIDES_ONE};
        s_prn[0].active = &j;
        conn_t c = tiny_urf();
        int status = print_document(&c, &j);
        if (j.state != JOB_ABORTED || status != (k ? IPP_DEVICE_ERROR : IPP_INTERNAL_ERROR) ||
            strcmp(j.reason, k ? "printer-stopped" : "aborted-by-system")) {
            fprintf(stderr, "FAIL no memory %d: status %x, state %d, %s\n", k, status, j.state, j.reason);
            return 1;
        }
    }
    puts("no memory for a page: an error of the server, not of the printer");
    return 0;
}

// The print server starts without the web page, not the other way round
static int start_test(const airprint_config_t *driver_cfg)
{
    static airprint_config_t cfg;
    cfg = *driver_cfg;
    cfg.web_port = 18632;
    for (int threads = 0; threads < 3; threads++) {
        cfg.port = 18640 + threads;
        threads_left = threads;
        int r = airprint_start(&cfg);
        if ((r == 0) != (threads > 0)) {
            fprintf(stderr, "FAIL start with %d threads: %d\n", threads, r);
            return 1;
        }
    }
    puts("start: without a thread for the web page it still prints, without one for IPP it fails");
    return 0;
}

// Two documents without a pause, as query_task and the platform see them: the
// second one runs out of paper, the first one was done (or lost) before it.
static int jobs_now;
static void platform_status(void *ctx, airprint_status_t *st) { st->connected = true; st->jobs = jobs_now; }
static void platform_taken(void *ctx) { jobs_now = PRINTER_JOBS_PRINTING; }
static int settle_test(airprint_config_t *cfg)
{
    static const int FIRST[] = {PRINTER_JOBS_DONE, PRINTER_JOBS_LOST, PRINTER_JOBS_PRINTING};
    cfg->driver = &canon_mf220_driver;
    cfg->get_status = platform_status;
    cfg->job_taken = platform_taken;
    for (int k = 0; k < 3; k++) {
        memset(s_jobs, 0, sizeof(s_jobs));
        for (int i = 0; i < 3; i++) {
            job_t *j = &s_jobs[i];
            *j = (job_t){.id = i + 1, .state = JOB_PENDING, .sides = PRINTER_SIDES_ONE};
            s_prn[0].active = j;
            conn_t c = tiny_urf();
            if (i == 2)
                c.buf[12] = 7;              // refused: not a raster
            print_document(&c, j);
            airprint_status_t st;
            get_status_jobs(&s_prn[0], &st);    // somebody looks: remembered for 2 s
            if (i == 0)
                jobs_now = FIRST[k];
        }
        bool ok = s_jobs[0].in_printer == (k == 2) && s_jobs[0].unconfirmed == (k == 1) && s_jobs[1].in_printer &&
                  s_jobs[2].state == JOB_ABORTED && !s_jobs[2].in_printer && jobs_now == PRINTER_JOBS_PRINTING;
        if (!ok) {
            fprintf(stderr, "FAIL two jobs, the first %d: %d %d, %d, %d\n", k, s_jobs[0].in_printer, s_jobs[0].unconfirmed,
                    s_jobs[1].in_printer, s_jobs[2].in_printer);
            return 1;
        }
    }
    puts("the job before is settled before the next one counts, and a refused one changes nothing");
    return 0;
}

// The limit holds whatever select() does
static int late_test(void)
{
    int fd[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fd))
        return 1;
    static const struct { int fails, err; double from, to; } T[] = {{0, 0, .9, 1.3}, {1, ENOMEM, 0, .3}, {3, EINTR, .9, 1.3}};
    for (int i = 0; i < 3; i++) {
        conn_t c = {.fd = fd[0], .deadline_us = now_us() + 1000000};
        select_fails = T[i].fails;
        select_errno = T[i].err;
        int64_t t0 = now_us();
        int r = conn_fill(&c);
        double t = (now_us() - t0) / 1e6;
        if (r != -1 || !c.body_eof || t < T[i].from || t > T[i].to) {
            fprintf(stderr, "FAIL deadline %d: %d after %.1f s\n", i, r, t);
            return 1;
        }
    }
    select_fails = 1;
    select_errno = EINTR;
    conn_t c = {.fd = fd[0], .deadline_us = now_us() + 1000000};
    if (write(fd[1], "x", 1) != 1 || conn_fill(&c) != 0 || c.len != 1)
        return 1;
    puts("a deadline holds when select() fails or is interrupted");
    return 0;
}

int main(void)
{
    airprint_config_t cfg = {.driver = &canon_mf220_driver, .job_write = capture_write, .job_close = capture_close};
    s_cfg = &cfg;
    if (airprint_add_printer(&cfg) != 0)
        return 1;
    for (int change = 0; change < 3; change++) {
        job_t pending = {.id = change + 1, .state = JOB_PENDING,
                         .sides = change == 2 ? PRINTER_SIDES_ONE : PRINTER_SIDES_LONG_EDGE};
        s_prn[0].active = &pending;
        cfg.driver = change ? &canon_mg2500_driver : &canon_mf220_driver;
        written = 0;
        closes = 0;
        conn_t c = tiny_urf();
        int status = print_document(&c, &pending);
        if (s_prn[0].active || closes != 1 ||
            (change == 1 ? status == IPP_OK || pending.state != JOB_ABORTED || written != 0
                    : status != IPP_OK || pending.state != JOB_COMPLETED || written == 0)) {
            fprintf(stderr, "FAIL pending duplex, changed=%d: status %x, state %d, bytes %zu, closes %d, active %d\n",
                    change, status, pending.state, written, closes, s_prn[0].active != NULL);
            return 1;
        }
    }
    puts("pending duplex: supported job prints; simplex change aborts before output and releases slot");
    return driver_switch_tests(&cfg) || no_memory_test(&cfg) || settle_test(&cfg) || late_test() || start_test(&cfg);
}
