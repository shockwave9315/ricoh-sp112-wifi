#include "remote_auth.h"

#include <stdio.h>
#include <string.h>

#include "mbedtls/md.h"
#include "mbedtls/sha256.h"

#define NONCES 4                    // handed out and not used yet
#define NONCE_US (60 * 1000000LL)

static uint8_t s_key[32];
static bool s_ready;
static struct {
    bool used;                      // holds a nonce that is still good
    int64_t t;
    uint8_t nonce[REMOTE_NONCE_LEN];
} s_nonce[NONCES];

static void to_hex(const uint8_t *p, size_t n, char *hex)
{
    for (size_t i = 0; i < n; i++)
        snprintf(hex + 2 * i, 3, "%02x", p[i]);
}

static bool from_hex(const char *hex, uint8_t *p, size_t n)
{
    if (!hex || strlen(hex) != 2 * n)
        return false;
    for (size_t i = 0; i < 2 * n; i++) {
        char c = hex[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0)
            return false;
        p[i / 2] = (uint8_t)(i % 2 ? p[i / 2] | v : v << 4);
    }
    return true;
}

static int hmac(const char *text, uint8_t out[32])
{
    return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), s_key, sizeof(s_key),
                           (const uint8_t *)text, strlen(text), out);
}

bool remote_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    volatile uint8_t d = 0;
    for (size_t i = 0; i < n; i++)
        d |= a[i] ^ b[i];
    return d == 0;
}

bool remote_auth_init(const char *password)
{
    s_ready = strlen(password) >= REMOTE_PASSWORD_MIN &&
              mbedtls_sha256((const uint8_t *)password, strlen(password), s_key, 0) == 0;
    memset(s_nonce, 0, sizeof(s_nonce));
    return s_ready;
}

void remote_auth_challenge(int64_t now_us, const uint8_t nonce[REMOTE_NONCE_LEN], char hex[2 * REMOTE_NONCE_LEN + 1])
{
    int k = 0;                      // a free place, else the oldest
    for (int i = 0; i < NONCES; i++) {
        if (!s_nonce[i].used) {
            k = i;
            break;
        }
        if (s_nonce[i].t < s_nonce[k].t)
            k = i;
    }
    memcpy(s_nonce[k].nonce, nonce, REMOTE_NONCE_LEN);
    s_nonce[k].t = now_us;
    s_nonce[k].used = true;
    to_hex(nonce, REMOTE_NONCE_LEN, hex);
}

bool remote_auth_check(int64_t now_us, const char *method, const char *path, size_t body, const char *nonce_hex,
                       const char *mac_hex, uint8_t id[REMOTE_ID_LEN])
{
    uint8_t mac[32], want[32];
    char text[160];
    if (!s_ready || !from_hex(nonce_hex, id, REMOTE_ID_LEN) || !from_hex(mac_hex, mac, sizeof(mac)))
        return false;
    int k = -1;
    for (int i = 0; i < NONCES; i++) {
        if (s_nonce[i].used && now_us - s_nonce[i].t > NONCE_US)
            s_nonce[i].used = false;
        if (s_nonce[i].used && !memcmp(s_nonce[i].nonce, id, REMOTE_NONCE_LEN))
            k = i;
    }
    if (k < 0)
        return false;
    int n = snprintf(text, sizeof(text), "remote2\nauth\n%s\n%s\n%lu\n%s", method, path, (unsigned long)body, nonce_hex);
    if (n >= (int)sizeof(text) || hmac(text, want) || !remote_equal(mac, want, sizeof(mac)))
        return false;
    s_nonce[k].used = false;        // once
    return true;
}

int remote_stream_begin(remote_stream_t *s, bool encrypt, const char *kind, const char *path,
                        const uint8_t id[REMOTE_ID_LEN])
{
    static const uint8_t iv[12];    // the key is used for this stream only
    uint8_t key[32];
    char text[128], hex[2 * REMOTE_ID_LEN + 1];
    mbedtls_gcm_init(&s->gcm);
    to_hex(id, REMOTE_ID_LEN, hex);
    int n = snprintf(text, sizeof(text), "remote2\n%s %s\n%s", kind, path, hex);
    if (!s_ready || n >= (int)sizeof(text) || hmac(text, key))
        return -1;
    int r = mbedtls_gcm_setkey(&s->gcm, MBEDTLS_CIPHER_ID_AES, key, 256);
    memset(key, 0, sizeof(key));
    return r ? r : mbedtls_gcm_starts(&s->gcm, encrypt ? MBEDTLS_GCM_ENCRYPT : MBEDTLS_GCM_DECRYPT, iv, sizeof(iv));
}

int remote_stream_update(remote_stream_t *s, const uint8_t *in, uint8_t *out, size_t n)
{
    size_t got = 0;
    int r = mbedtls_gcm_update(&s->gcm, in, n, out, n, &got);
    return r ? r : got == n ? 0 : -1;
}

int remote_stream_end(remote_stream_t *s, uint8_t tag[REMOTE_TAG_LEN])
{
    size_t got = 0;
    uint8_t rest[16];
    int r = mbedtls_gcm_finish(&s->gcm, rest, sizeof(rest), &got, tag, REMOTE_TAG_LEN);
    mbedtls_gcm_free(&s->gcm);
    return r ? r : got == 0 ? 0 : -1;
}
