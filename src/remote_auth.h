// The password of the remote access of a normal board (REMOTE_PASSWORD,
// debug.c remote_server_start; the other end is tools/remote.py). Plain C and
// mbedTLS, no ESP-IDF: host/remote_auth_test.py runs it against remote.py.
//
//   key    SHA-256(password)
//   nonce  16 random bytes from GET /challenge, good for one request within a minute,
//          and 16 of the client's: a false board that repeats its half cannot make
//          the client use a key twice
//   auth   HMAC-SHA256(key, "remote2\nauth\n<method>\n<path>\n<body size>\n<nonce>")
//   body   AES-256-GCM with a key of its own, HMAC-SHA256(key, "remote2\n<label>\n<nonce>"),
//          an IV of zeros and the 16-byte tag at the end. Label: "request <path>" / "reply <path>".
//
// The body is encrypted because a firmware image holds the WiFi password and
// this one, and the log the names of what was printed.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mbedtls/gcm.h"

#define REMOTE_NONCE_LEN 16         // the board's half
#define REMOTE_ID_LEN 32            // both halves
#define REMOTE_TAG_LEN 16
#define REMOTE_PASSWORD_MIN 20      // recorded traffic allows guessing offline: only a long one

bool remote_auth_init(const char *password);    // false: too short, nothing is let in
// Keeps the nonce and writes it as hex
void remote_auth_challenge(int64_t now_us, const uint8_t nonce[REMOTE_NONCE_LEN], char hex[2 * REMOTE_NONCE_LEN + 1]);
// Is this request from somebody who knows the password? Uses the nonce up.
bool remote_auth_check(int64_t now_us, const char *method, const char *path, size_t body, const char *nonce_hex,
                       const char *mac_hex, uint8_t id[REMOTE_ID_LEN]);

typedef struct {
    mbedtls_gcm_context gcm;
} remote_stream_t;

int remote_stream_begin(remote_stream_t *s, bool encrypt, const char *kind, const char *path,
                        const uint8_t id[REMOTE_ID_LEN]);
int remote_stream_update(remote_stream_t *s, const uint8_t *in, uint8_t *out, size_t n);
// Ends the stream (always call it after begin) and gives its tag
int remote_stream_end(remote_stream_t *s, uint8_t tag[REMOTE_TAG_LEN]);
bool remote_equal(const uint8_t *a, const uint8_t *b, size_t n);    // in constant time
