#!/usr/bin/env python3
"""Where the firmware keeps the toner counts, with a fake flash and fake USB
slots: toner_store and log_answer are cut out of src/airprint_esp.c.

  toner_store_test.py      (needs gcc)
"""
import os
import subprocess
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
S = open(os.path.join(ROOT, "src/airprint_esp.c"), encoding="utf-8").read().replace("\r\n", "\n")


def cut(start, end="\n}\n"):
    i = S.index(start)
    return S[i:S.index(end, i) + len(end)]


C = r'''
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "toner.h"
typedef int esp_err_t; typedef int nvs_handle_t;
enum { ESP_OK, NVS_READONLY, NVS_READWRITE, ESP_ERR_NVS_NOT_FOUND = 0x1102, ESP_ERR_NVS_INVALID_LENGTH = 0x110c };
#define USB_PRINTER_SLOTS 2
#define TAG ""
static int lines, warned; static size_t longest; static char last[400];
static void say(const char *t, const char *f, ...) { va_list a; va_start(a, f); int n = vsnprintf(last, sizeof(last), f, a); va_end(a); lines++; if ((size_t)n > longest) longest = n; }
#define ESP_LOGI(...) say(__VA_ARGS__)
#define ESP_LOGW(...) (warned++, say(__VA_ARGS__))
static const char *esp_err_to_name(esp_err_t e) { return "error"; }
static struct { char key[16]; uint8_t d[64]; size_t n; } flash[8]; static int broken_read, broken_write, writes;
static esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h) { return ESP_OK; }
static void nvs_close(nvs_handle_t h) {}
static esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }
static esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *d, size_t n)
{ if (broken_write || strlen(k) > 15) return -1; int i = 0; while (flash[i].n && strcmp(flash[i].key, k)) i++; strcpy(flash[i].key, k); memcpy(flash[i].d, d, n); flash[i].n = n; writes++; return 0; }
static esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *d, size_t *n)
{ if (broken_read) return -1; for (int i = 0; i < 8; i++) if (flash[i].n && !strcmp(flash[i].key, k)) { if (*n < flash[i].n) return ESP_ERR_NVS_INVALID_LENGTH; *n = flash[i].n; memcpy(d, flash[i].d, *n); return 0; } return ESP_ERR_NVS_NOT_FOUND; }
static const printer_driver_t *drv[2]; static bool live[2];
static bool slot_live(int s) { return live[s]; }
static const printer_driver_t *print_job_driver(int s) { return drv[s]; }
int64_t airprint_http_webdav_length(airprint_http_t *h) { return -1; }
int airprint_http_read_body(airprint_http_t *h, void *b, size_t n) { return -1; }
void airprint_http_send_ex(airprint_http_t *h, const char *s, const char *t, const char *e, const void *b, size_t n) {}
void airprint_status_changed(int p) {}
void events_poke(void) {}
''' + cut("#define ANSWERS_LOGGED", "\n") + cut("static void log_answer(") + cut("#define TONER_NVS", "\n") + cut("static bool toner_failed(") + \
    cut("static bool toner_save(") + cut("static void toner_store(") + r'''
static int fails;
static void check(const char *what, bool ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); fails += !ok; }
static void round_(void) { for (int i = 0; i < 2; i++) toner_store(i, drv[i]); }
static void now(bool a, bool b) { live[0] = a; live[1] = b; round_(); round_(); }
static int pages(int s) { airprint_status_t st = {0}; toner_status(s, &st); return st.toner.counted ? st.toner.pages : -1; }
static int saved(const char *k) { for (int i = 0; i < 8; i++) if (flash[i].n && !strcmp(flash[i].key, k)) return ((toner_data_t *)flash[i].d)->pages; return -1; }
static void print_(int s, int n) { while (n--) toner_page(s, 1000000); }

int main(void)
{
    const printer_driver_t *R = printer_driver_find("ricoh-sp112"), *X = printer_driver_find("canon-mf220");
    drv[0] = drv[1] = R;
    now(false, false);
    check("printer off at the start: its count shows, the empty slot has none", pages(0) == 0 && pages(1) == -1);
    now(true, false); print_(0, 5); round_();
    check("pages are saved", saved("ricoh-sp112.0") == 5);
    int w = writes; round_(); round_(); check("and only when there are new ones", writes == w);
    now(false, false); now(true, false); check("off and on: goes on", pages(0) == 5);
    print_(0, 1); live[0] = false; live[1] = true; print_(1, 2); round_(); round_();
    check("back in the other slot: the count goes with it", pages(1) == 8 && pages(0) == -1 && saved("ricoh-sp112.0") == 8);
    now(true, false); check("and back again", pages(0) == 8 && pages(1) == -1);
    now(true, true); print_(1, 3); round_();
    check("a second printer of the model has its own", pages(0) == 8 && pages(1) == 3 && saved("ricoh-sp112.1") == 3);
    now(false, true); now(true, true);
    check("the first goes away and comes back: nothing lost", saved("ricoh-sp112.0") == 8 && saved("ricoh-sp112.1") == 3);
    now(true, false);
    drv[0] = X; now(true, false); check("another model: no count", pages(0) == -1);
    drv[0] = R; now(true, false); check("the first model again: from flash", pages(0) == 8);
    broken_write = 1; print_(0, 2); drv[0] = X; round_(); round_(); broken_write = 0; round_(); round_(); drv[0] = R; round_(); round_();
    check("flash fails while the model changes: saved later", pages(0) == 10 && saved("ricoh-sp112.0") == 10);
    check("and the log tells it once", warned == 1);
    drv[0] = X; round_(); drv[0] = R; broken_read = 1; warned = 0; print_(0, 1); round_(); round_(); int hidden = pages(0); broken_read = 0; round_(); round_();
    check("flash cannot be read: no new count over the old one", hidden == -1 && pages(0) == 11 && saved("ricoh-sp112.0") == 11);

    uint8_t a[1024] = {0}; lines = 0; longest = 0;
    memset(a, 'x', 1000); log_answer(0, 9, a, sizeof(a)); check("a long answer: in lines the log does not cut", lines == 7 && longest < 230);
    lines = 0; log_answer(0, 9, a, sizeof(a)); check("the same again: not told", lines == 0);
    uint8_t t[8] = {0, 0, 0, 0, 0, 0, 0x12, 0xff}; log_answer(0, 0x95, t, 8); check("the toner answer in hex", strstr(last, "00 00 00 00 00 00 12 ff"));
    lines = 0; for (int i = 0; i < 200; i++) { t[0] = i; log_answer(i & 1, i, t, 8); } check("a limited number of them", lines <= 16);
    lines = 0; log_answer(0, 9, a, -1); log_answer(0, 9, a, 0); check("no answer: nothing", lines == 0);
    return fails != 0;
}
'''
with tempfile.TemporaryDirectory() as d:
    open(d + "/t.c", "w").write(C)
    subprocess.check_call(["make", "-s", "-f", os.environ.get("TONER_MAKEFILE", "Makefile"), "TONER_STORE=" + d + "/t", "toner_store"], cwd=os.path.dirname(os.path.abspath(__file__)))
    raise SystemExit(subprocess.call([d + "/t"], stderr=subprocess.DEVNULL))
