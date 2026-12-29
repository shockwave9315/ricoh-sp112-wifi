#!/usr/bin/env python3
"""The firmware's decisions about jobs, with a fake clock and no hardware:
the real functions are cut out of src/ into a C program.

  usb_logic_test.py      (needs gcc)

- a job and a firmware update that start together: never both
- a job that ends while another one starts: the printer is not left taken
- a job held up without paper: how long it is kept
- when the printer is done with a job it took
"""
import os
import re
import subprocess
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def cut(name, start):
    s = open(os.path.join(ROOT, name), encoding="utf-8").read().replace("\r\n", "\n")
    i = s.index(start)
    return s[i:s.index("\n}\n", i) + 3]


USB, ESP = "src/usb_printer.c", "src/airprint_esp.c"
C = r'''
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "airprint.h"
#include "printer_driver.h"
typedef uint32_t TickType_t; typedef int esp_err_t;
enum { ESP_OK, ESP_ERR_TIMEOUT = 0x107, pdTRUE = 1 };
#define configTICK_RATE_HZ 1000
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0
#define OUT_STALL_LIMIT_MS 120000
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_RETURN_ON_ERROR(x, ...) do { esp_err_t e_ = (x); if (e_) return e_; } while (0)
typedef struct { int num_bytes; } usb_transfer_t;
typedef struct {
    int slot, out_free;
    pthread_mutex_t *lock;
    volatile bool waiting, stalled, gone, connected;
    atomic_bool job_active; bool held;
    volatile TickType_t out_progress, wait_end;
    usb_transfer_t *fill;
} printer_t;
#define xSemaphoreTake(l, t) pthread_mutex_lock(l)
#define xSemaphoreGive(l) pthread_mutex_unlock(l)
extern const printer_driver_t ricoh_sp112_driver;
static const char *trouble = "CODE=101015;TONER=0;";
static TickType_t now, paper_out, paper_in, ready, unheard_from, unheard_to;
static int64_t heard; static bool waits;
static usb_transfer_t X;
static TickType_t xTaskGetTickCount(void) { return now; }
static esp_err_t usb_printer_port_status(int s, uint8_t *st) { *st = 0x18; return 0; }   // the SP 112 says "no error" here
static esp_err_t job_check(printer_t *p) { return p->stalled ? ESP_ERR_TIMEOUT : 0; }
''' + cut(ESP, "static int query_activity(") + "#define WAIT_UNHEARD_US (5 * 60 * 1000000LL)\n" + cut(ESP, "static bool query_waits(") + "#define READY_ANSWERS 3\n" + cut(ESP, "static bool query_finished(") + "#define UNHEARD_US (60 * 1000000LL)\n" + cut(ESP, "static int query_jobs(") + r'''
static int xQueueReceive(int q, usb_transfer_t **f, TickType_t w);
static printer_t P;
static printer_t *slot_of(int s) { return &P; }
''' + cut(USB, "void usb_printer_set_waiting(") + r'''
static int xQueueReceive(int q, usb_transfer_t **f, TickType_t w)
{
    now += w;
    if (now % 2000 < 200 && now >= 3000) {     // query_task
        const char *d = now >= unheard_from && now < unheard_to ? "TONER=0;"
                        : now >= paper_out && now < paper_in ? trouble : "CODE=100003;TONER=0;";
        waits = query_waits(&ricoh_sp112_driver, d, now * 1000LL, &heard, waits);
        usb_printer_set_waiting(0, waits);
    }
    if (now >= ready) { P.out_progress = now; *f = &X; return pdTRUE; }
    return 0;
}
''' + cut(USB, "static bool log_stall(") + cut(USB, "static esp_err_t get_fill_buffer(") + cut(USB, "static atomic_bool s_hold;") + cut(USB, "static bool claim_device(") + r'''
static bool lost(int in, int again, int from, int to)
{
    now = 0; P = (printer_t){0}; heard = 0; waits = false;
    paper_out = 0; paper_in = in * 1000; ready = in * 1000 + again * 1000;
    unheard_from = from * 1000; unheard_to = to * 1000;
    return get_fill_buffer(&P) != 0;
}
#define ROUNDS 300000
// job_close and job_taken, with a USB job that ended well
typedef struct { int slot, cancel_timer; bool job_running; int jobs, ready; int64_t jobs_since, clear_at; } slot_t;
static pthread_mutex_t s_query_lock = PTHREAD_MUTEX_INITIALIZER;
static int job_sent; static const printer_driver_t *job_drv;
static esp_err_t usb_printer_job_end(int s, bool failed) { return job_sent ? ESP_OK : -1; }
static void esp_timer_stop(int t) {}
static int64_t esp_timer_get_time(void) { return 1000; }
static const printer_driver_t *print_job_driver(int s) { return job_drv; }
''' + cut(ESP, "static int job_close(") + cut(ESP, "static void job_taken(") + r'''
static int after_close(bool ok, int sent, const printer_driver_t *d) { slot_t s = {0}; job_sent = sent; job_drv = d; if (job_close(&s, ok) == 0 && ok) job_taken(&s); return s.jobs; }
static int after_refused(void) { slot_t s = {.jobs = PRINTER_JOBS_PRINTING, .clear_at = -99000000}; job_sent = 1; job_drv = &ricoh_sp112_driver; job_close(&s, 1); return query_jobs(s.jobs, 1000, s.clear_at); }
static int fails;
static void check(const char *what, bool ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); fails += !ok; }

static pthread_barrier_t bar;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static printer_t Q = {.lock = &mx, .connected = true};
static void *releaser(void *a) { for (int i = 0; i < ROUNDS; i++) { pthread_barrier_wait(&bar); for (volatile int k = i % 60; k > 0; k--) ; Q.job_active = false; pthread_barrier_wait(&bar); } return 0; }
static bool job, update;
static void *job_side(void *a) { for (int i = 0; i < ROUNDS; i++) { pthread_barrier_wait(&bar); job = claim_device(&Q); pthread_barrier_wait(&bar); pthread_barrier_wait(&bar); } return 0; }

int main(void)
{
    int n = 0;
    for (int t = 5; t < 900; t++) for (int w = 2; w <= 60; w += 29) n += lost(t, w, 0, 0);
    check("paper put in after 5 s .. 15 min: the job goes on", n == 0);
    for (int t = 200, f = 10; f < 190; f++) n += lost(t, 20, f, f + 3);
    check("one answer missed while waiting", n == 0);
    n = 0;
    for (int t = 5; t < 900; t++) for (int w = 105; w <= 118; w++) n += lost(t, w, 0, 0);
    check("it goes on up to 118 s after the paper: the whole limit counts from then", n == 0);
    n = 0;
    static const char *const HELP[] = {"CODE=101012;", "CODE=102003;", "CODE=102016;", "CODE=102035;", "CODE=102036;", "CODE=102038;", "CODE=104028;", "CODE=104035;"};
    for (int i = 0; i < 8; i++) { trouble = HELP[i]; n += lost(250, 5, 0, 0) || lost(600, 5, 0, 0); }
    check("every code that needs somebody is waited for", n == 0);
    trouble = "CODE=109999;"; check("an unknown code is not", lost(250, 5, 0, 0)); trouble = "CODE=101015;TONER=0;";
    check("no answers for 4 min while waiting", !lost(400, 20, 100, 340));
    check("a printer that went silent: given up in the end", lost(100000, 0, 100, 100000) && now < 600000);
    check("a printer that just takes nothing: given up after 2 min", lost(0, 100000, 0, 0) && now >= 120000 && now < 150000);

    pthread_t th; int both = 0, none = 0, jobs = 0;
    pthread_barrier_init(&bar, NULL, 2);
    pthread_create(&th, NULL, job_side, NULL);
    for (int i = 0; i < ROUNDS; i++) {
        Q.job_active = false; usb_printer_hold(false); job = update = false;
        pthread_barrier_wait(&bar);
        for (volatile int k = i % 60; k > 0; k--) ;
        usb_printer_hold(true);                 // debug.c ota_run
        update = !Q.job_active;                 // main.c device_busy
        pthread_barrier_wait(&bar);
        both += job && update; none += !job && !update; jobs += job;
        pthread_barrier_wait(&bar);
    }
    pthread_join(th, NULL);
    printf("     together: %d rounds, job %d, neither %d\n", ROUNDS, jobs, none);
    check("a job and an update never both start", both == 0 && jobs > 0 && jobs < ROUNDS);
    pthread_create(&th, NULL, releaser, NULL);
    int got = 0, stuck = 0;
    for (int i = 0; i < ROUNDS; i++) {          // usb_printer_job_end against the next claim
        usb_printer_hold(false); Q.job_active = true;
        pthread_barrier_wait(&bar);
        for (volatile int k = 60 - i % 60; k > 0; k--) ;
        bool mine = claim_device(&Q);
        pthread_barrier_wait(&bar);
        got += mine; stuck += !mine && Q.job_active;
    }
    pthread_join(th, NULL);
    printf("     end and start: %d rounds, started %d, left taken %d\n", ROUNDS, got, stuck);
    check("a job ending as another starts leaves the printer free or taken by it", stuck == 0 && got > 0 && got < ROUNDS);
    Q.job_active = false; Q.connected = false;
    check("an unplugged printer is not taken", !claim_device(&Q) && !Q.job_active);

    // as the SP 112 answered on 2026-12-29: paper out, put in, Start pressed
    static const char *const SAYS[] = {"CODE=100011;", "CODE=100003;", "CODE=100013;", "CODE=101015;", "TONER=0;", "", "CODE=101015;",
                                       "CODE=100003;", "CODE=100013;", "CODE=100001;", "CODE=100001;", "CODE=100001;"};
    int ready_n = 0, done_at = -1;
    for (int i = 0; i < 12 && done_at < 0; i++)
        if (query_finished(query_activity(&ricoh_sp112_driver, SAYS[i]), &ready_n))
            done_at = i;
    check("a job is done after the sheet, not while it waits for paper", done_at == 11);
    static const struct { const char *says; bool done; } CODE[] = {
        {"CODE=100001;", 1}, {"CODE=100010;", 1}, {"CODE=100011;TONER=0;", 1}, {"CODE=102012;", 1}, {"CODE=101015;", 0}, {"CODE=100003;", 0},
        {"CODE=100013;", 0}, {"CODE=100026;", 0}, {"CODE=102036;", 0}, {"CODE=102084;", 0}, {"CODE=104028;", 0}, {"CODE=104035;", 0},
        {"CODE=109999;", 0}, {"CODE=100099;", 0}, {"TONER=0;", 0}, {"", 0}};
    int wrong = 0;
    for (int i = 0; i < 16; i++) {
        ready_n = 0;
        bool done = false;
        for (int k = 0; k < 3; k++) done = query_finished(query_activity(&ricoh_sp112_driver, CODE[i].says), &ready_n);
        if (done != CODE[i].done) { printf("     %s\n", CODE[i].says); wrong++; }
    }
    check("done only on a code that means ready", !wrong);
    static const char *const GAP[] = {"CODE=100001;", "CODE=100001;", "TONER=0;", "TONER=0;", "CODE=100001;", "CODE=100001;", "CODE=100001;"};
    ready_n = 0; done_at = -1;
    for (int i = 0; i < 7 && done_at < 0; i++) if (query_finished(query_activity(&ricoh_sp112_driver, GAP[i]), &ready_n)) done_at = i;
    check("three such answers in a row, without a gap", done_at == 6);
    static const printer_driver_t mute = {0};
    check("a job taken whole is followed, whatever was answered before", after_close(1, 1, &ricoh_sp112_driver) == PRINTER_JOBS_PRINTING);
    check("not a failed one, nor on a printer that cannot be asked", after_close(1, 0, &ricoh_sp112_driver) == PRINTER_JOBS_DONE &&
          after_close(0, 1, &ricoh_sp112_driver) == PRINTER_JOBS_DONE && after_close(1, 1, &mute) == PRINTER_JOBS_DONE);
    check("a refused document leaves the job before as it was", after_refused() == PRINTER_JOBS_UNHEARD);
    check("nothing clear for over a minute: not confirmed", query_jobs(PRINTER_JOBS_PRINTING, 61000000, 0) == PRINTER_JOBS_UNHEARD &&
          query_jobs(PRINTER_JOBS_PRINTING, 59000000, 0) == PRINTER_JOBS_PRINTING && query_jobs(PRINTER_JOBS_DONE, 99000000, 0) == PRINTER_JOBS_DONE);
    return fails != 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + "/t.c", "w").write(C)
    c = os.path.join(ROOT, "components")
    j = [os.path.join(c, "printers/jbig", x) for x in ("jbig.c", "jbig85.c", "jbig_ar.c")]
    subprocess.check_call(["gcc", "-O2", "-w", "-I" + c + "/airprint/include", "-I" + c + "/printers/jbig", "-I" + c + "/printers/include",
                           d + "/t.c", c + "/printers/ricoh_ddst.c", c + "/airprint/printer_driver.c", *j, "-lpthread", "-o", d + "/t"])
    raise SystemExit(subprocess.call([d + "/t"]))
