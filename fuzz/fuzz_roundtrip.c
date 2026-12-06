/* libFuzzer harness for everything except typeid_parse_n (see fuzz_parse.c):
 * UUID strings, base32 suffixes, prefix + UUID round trips, and the monotonic
 * generator driven by an arbitrary (even backwards-running) clock.
 *
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined fuzz/fuzz_roundtrip.c -o fuzz_roundtrip
 *   ./fuzz_roundtrip -max_total_time=60 -max_len=256 fuzz/corpus_roundtrip
 *
 * The first input byte picks the mode; the rest is that mode's input.
 */
#include <stdint.h>

static uint64_t fake_ms;
#define TYPEID_NOW_MS() (fake_ms)

#define TYPEID_IMPLEMENTATION
#include "../typeid.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Lowercase hex of the 16 bytes without hyphens, to compare with input. */
static void hex32(const uint8_t u[16], char out[33]) {
    static const char hex[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 16; i++) {
        out[2 * i] = hex[u[i] >> 4];
        out[2 * i + 1] = hex[u[i] & 15];
    }
    out[32] = '\0';
}

/* Any string typeid_uuid_parse accepts must decode to bytes that format back
 * to the same digits (case-insensitively) and parse again identically. */
static void fuzz_uuid(const uint8_t *data, size_t size) {
    uint8_t u[16], again[16];
    typeid_t tid;
    char canon[TYPEID_UUID_STR_SIZE], want[33], got[33];
    size_t i, n = 0;

    if (typeid_uuid_parse((const char *)data, size, u) != TYPEID_OK) return;

    memset(&tid, 0, sizeof tid);
    memcpy(tid.uuid, u, 16);
    typeid_uuid_string(&tid, canon);
    if (strlen(canon) != 36) abort();
    if (typeid_uuid_parse(canon, 36, again) != TYPEID_OK || memcmp(u, again, 16) != 0)
        abort();

    for (i = 0; i < size && n < 32; i++)
        if (data[i] != '-') want[n++] = (char)tolower(data[i]);
    want[n] = '\0';
    hex32(u, got);
    if (n != 32 || strcmp(want, got) != 0) abort();
}

/* A valid suffix is canonical lowercase base32: re-encoding gives it back. */
static void fuzz_suffix(const uint8_t *data, size_t size) {
    uint8_t u[16];
    char out[TYPEID_SUFFIX_LEN + 1];
    if (typeid_decode_suffix((const char *)data, size, u) != TYPEID_OK) return;
    if (size != TYPEID_SUFFIX_LEN) abort();
    typeid_encode_suffix(u, out);
    if (memcmp(out, data, TYPEID_SUFFIX_LEN) != 0) abort();
}

/* Independent reference for the spec's prefix rule,
 * ^([a-z]([a-z_]{0,61}[a-z])?)?$, written differently from the library. */
static int ref_prefix_valid(const char *p, size_t len) {
    size_t i;
    int ok = len <= 63;
    for (i = 0; ok && i < len; i++) {
        int letter = p[i] >= 'a' && p[i] <= 'z';
        int edge = i == 0 || i == len - 1;
        ok = letter || (p[i] == '_' && !edge);
    }
    return ok;
}

/* 16 bytes of UUID plus an arbitrary prefix: build, print, parse back. */
static void fuzz_build(const uint8_t *data, size_t size) {
    char prefix[TYPEID_PREFIX_MAX + 2];
    char buf[TYPEID_STR_SIZE];
    typeid_t built, parsed;
    size_t plen, len;
    typeid_err e;

    if (size < 16) return;
    plen = size - 16;
    if (plen > TYPEID_PREFIX_MAX + 1) plen = TYPEID_PREFIX_MAX + 1;
    memcpy(prefix, data + 16, plen);
    prefix[plen] = '\0';
    if (strlen(prefix) != plen) return; /* embedded NUL: a different, shorter prefix */

    if (typeid_prefix_valid(prefix, plen) != ref_prefix_valid(prefix, plen)) abort();

    e = typeid_from_uuid(&built, prefix, data);
    if (e != TYPEID_OK) {
        /* Only an invalid prefix may be refused, and the validator must agree. */
        if (e != TYPEID_ERR_PREFIX || typeid_prefix_valid(prefix, plen)) abort();
        return;
    }
    if (!typeid_prefix_valid(prefix, plen)) abort();
    if (typeid_to_string(&built, buf, sizeof buf, &len) != TYPEID_OK) abort();
    if (len != plen + (plen ? 1 : 0) + TYPEID_SUFFIX_LEN) abort();
    if (typeid_parse_n(&parsed, buf, len) != TYPEID_OK) abort();
    if (!typeid_equal(&built, &parsed) || memcmp(built.uuid, data, 16) != 0) abort();
    if (typeid_parse_expect(&parsed, buf, prefix) != TYPEID_OK) abort();
}

/* Drive the generator with a clock that moves by arbitrary signed steps
 * (two bytes each): every ID must sort strictly after the previous one, and
 * its timestamp may never decrease. */
static void fuzz_gen(const uint8_t *data, size_t size) {
    typeid_gen_t gen;
    typeid_t prev, cur;
    char a[TYPEID_STR_SIZE], b[TYPEID_STR_SIZE];
    size_t i;
    int have_prev = 0;
    long budget = 6000; /* keep each input fast */

    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    for (i = 0; i + 1 < size; i += 2) {
        int16_t step = (int16_t)(((unsigned)data[i] << 8) | data[i + 1]);
        /* The low bit of the step picks a burst of IDs within one tick. */
        int burst = 1 + (step & 3) * 700;
        int k;
        if (budget <= 0) return;
        if (step < 0 && (uint64_t)(-(int64_t)step) > fake_ms) fake_ms = 1;
        else fake_ms = (uint64_t)((int64_t)fake_ms + step);
        for (k = 0; k < burst; k++) {
            if (typeid_gen_next(&gen, &cur, "fz") != TYPEID_OK) abort();
            if (have_prev) {
                if (typeid_compare(&prev, &cur) >= 0) abort();
                if (typeid_timestamp_ms(&cur) < typeid_timestamp_ms(&prev)) abort();
                typeid_to_string(&prev, a, sizeof a, NULL);
                typeid_to_string(&cur, b, sizeof b, NULL);
                if (strcmp(a, b) >= 0) abort();
            }
            prev = cur;
            have_prev = 1;
            budget--;
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0) return 0;
    switch (data[0] & 3) {
    case 0: fuzz_uuid(data + 1, size - 1); break;
    case 1: fuzz_suffix(data + 1, size - 1); break;
    case 2: fuzz_build(data + 1, size - 1); break;
    default: fuzz_gen(data + 1, size - 1); break;
    }
    return 0;
}
