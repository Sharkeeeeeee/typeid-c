/* Tests for the monotonic generator under a controlled clock: a fixed
 * millisecond, a clock that goes backwards, counter exhaustion, and recovery.
 * Uses TYPEID_NOW_MS() to inject the time, so no sleeping and no flakiness, and
 * TYPEID_RANDOM() to inject reproducible bytes and failures. */
#include <stddef.h>
#include <stdint.h>

static uint64_t fake_ms;
#define TYPEID_NOW_MS() (fake_ms)

/* A splitmix64 byte stream: the bytes do not depend on how they are split into
 * requests. Fails once `rng_calls_left` reaches 0 (negative: never). */
static uint64_t rng_pos;
static int rng_calls;
static int rng_calls_left = -1;

static int fake_random(void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t i;
    if (rng_calls_left == 0) return -1;
    if (rng_calls_left > 0) rng_calls_left--;
    rng_calls++;
    for (i = 0; i < n; i++, rng_pos++) {
        uint64_t x = (rng_pos / 8 + 1) * 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        x ^= x >> 31;
        p[i] = (uint8_t)(x >> (8 * (rng_pos % 8)));
    }
    return 0;
}
#define TYPEID_RANDOM(buf, n) fake_random((buf), (n))

#define TYPEID_IMPLEMENTATION
#include "../typeid.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, ...)                                              \
    do {                                                              \
        checks++;                                                     \
        if (!(cond)) {                                                \
            failures++;                                               \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);      \
            fprintf(stderr, __VA_ARGS__);                             \
            fprintf(stderr, "\n");                                    \
        }                                                             \
    } while (0)

/* Generates `n` IDs and checks each sorts strictly after the previous one
 * (both as a struct and as a string). Returns the last ID. */
static typeid_t run(typeid_gen_t *gen, int n, const char *what) {
    typeid_t prev, cur;
    char a[TYPEID_STR_SIZE], b[TYPEID_STR_SIZE];
    int i;
    memset(&prev, 0, sizeof prev);
    memset(&cur, 0, sizeof cur);
    for (i = 0; i < n; i++) {
        typeid_err e = typeid_gen_next(gen, &cur, "evt");
        CHECK(e == TYPEID_OK, "[%s] gen_next failed: %s", what, typeid_strerror(e));
        if (e != TYPEID_OK) break;
        CHECK((cur.uuid[6] >> 4) == 7, "[%s] not version 7", what);
        CHECK((cur.uuid[8] >> 6) == 2, "[%s] wrong variant", what);
        if (i > 0) {
            CHECK(typeid_compare(&prev, &cur) < 0, "[%s] #%d not after previous", what, i);
            typeid_to_string(&prev, a, sizeof a, NULL);
            typeid_to_string(&cur, b, sizeof b, NULL);
            CHECK(strcmp(a, b) < 0, "[%s] #%d string order broken", what, i);
            CHECK(typeid_timestamp_ms(&cur) >= typeid_timestamp_ms(&prev),
                  "[%s] #%d timestamp went backwards", what, i);
        }
        prev = cur;
    }
    return cur;
}

static void test_fixed_clock(void) {
    typeid_gen_t gen;
    typeid_t last;
    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    /* Fewer IDs than the 12-bit counter allows: the timestamp is the clock. */
    last = run(&gen, 1000, "fixed");
    CHECK(typeid_timestamp_ms(&last) == fake_ms, "timestamp %llu != clock",
          (unsigned long long)typeid_timestamp_ms(&last));
}

static void test_counter_exhaustion(void) {
    typeid_gen_t gen;
    typeid_t last;
    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    /* More IDs than one millisecond can hold (4096): the generator borrows
     * following milliseconds instead of repeating or going backwards. */
    last = run(&gen, 20000, "exhaustion");
    CHECK(typeid_timestamp_ms(&last) > fake_ms, "never borrowed a millisecond");
    CHECK(typeid_timestamp_ms(&last) <= fake_ms + 20000 / 2048 + 1,
          "borrowed too many milliseconds: +%llu",
          (unsigned long long)(typeid_timestamp_ms(&last) - fake_ms));
    /* Once the real clock passes the borrowed time, timestamps follow it. */
    fake_ms = typeid_timestamp_ms(&last) + 1000;
    last = run(&gen, 10, "after-borrow");
    CHECK(typeid_timestamp_ms(&last) == fake_ms, "did not catch up with the clock");
}

static void test_clock_goes_backwards(void) {
    typeid_gen_t gen;
    typeid_t before, after;
    typeid_gen_init(&gen);
    fake_ms = 1700000005000ULL;
    before = run(&gen, 50, "forward");
    /* An NTP step or VM restore moves the clock back by 5 seconds. */
    fake_ms -= 5000;
    after = run(&gen, 50, "backwards");
    CHECK(typeid_compare(&before, &after) < 0, "ID after clock rollback sorts earlier");
    CHECK(typeid_timestamp_ms(&after) >= typeid_timestamp_ms(&before),
          "timestamp moved backwards after rollback");
    /* The sequence stays ordered across the rollback itself. */
    {
        typeid_t t;
        typeid_gen_next(&gen, &t, "evt");
        CHECK(typeid_compare(&after, &t) < 0, "order broken right after rollback");
    }
}

static void test_new_uses_clock(void) {
    typeid_t t;
    fake_ms = 1234567890123ULL;
    CHECK(typeid_new(&t, "usr") == TYPEID_OK, "typeid_new failed");
    CHECK(typeid_timestamp_ms(&t) == fake_ms, "typeid_new ignored TYPEID_NOW_MS");
    fake_ms = 0xFFFFFFFFFFFFULL; /* the largest 48-bit timestamp */
    CHECK(typeid_new(&t, "usr") == TYPEID_OK, "typeid_new failed at max time");
    CHECK(typeid_timestamp_ms(&t) == 0xFFFFFFFFFFFFULL, "48-bit timestamp mangled");
}

static void test_invalid_prefix_keeps_state(void) {
    typeid_gen_t gen, copy;
    typeid_t t;
    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    typeid_gen_next(&gen, &t, "evt");
    copy = gen;
    CHECK(typeid_gen_next(&gen, &t, "Bad") == TYPEID_ERR_PREFIX, "bad prefix accepted");
    CHECK(gen.last_ms == copy.last_ms && gen.counter == copy.counter,
          "a failed call advanced the generator");
}

#define FILL_MAX 10000
static typeid_t batch[FILL_MAX + 1];

/* With the same clock and random bytes, a batch is exactly what repeated
 * typeid_gen_next() calls return, whatever its size. */
static void test_fill_matches_next(void) {
    static const size_t sizes[] = {0, 1, 2, 24, 25, 26, 50, 51, 1000, FILL_MAX};
    size_t s, i;
    for (s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        const size_t n = sizes[s];
        typeid_gen_t a, b;
        typeid_t want, guard;
        int calls;
        typeid_gen_init(&a);
        typeid_gen_init(&b);
        fake_ms = 1700000000000ULL;
        memset(batch, 0xAA, sizeof batch);
        guard = batch[n];
        rng_pos = 0;
        rng_calls = 0;
        CHECK(typeid_gen_fill(&a, batch, n, "evt") == TYPEID_OK, "fill %u failed", (unsigned)n);
        calls = rng_calls;
        CHECK((size_t)calls == (n + 24) / 25, "fill %u made %d random calls", (unsigned)n, calls);
        CHECK(memcmp(&batch[n], &guard, sizeof guard) == 0, "fill %u wrote past the end",
              (unsigned)n);
        rng_pos = 0;
        for (i = 0; i < n; i++) {
            typeid_gen_next(&b, &want, "evt");
            CHECK(typeid_equal(&batch[i], &want), "fill %u differs from gen_next at %u",
                  (unsigned)n, (unsigned)i);
            if (i > 0)
                CHECK(typeid_compare(&batch[i - 1], &batch[i]) < 0, "fill %u: #%u not after previous",
                      (unsigned)n, (unsigned)i);
        }
        CHECK(a.last_ms == b.last_ms && a.counter == b.counter, "fill %u: generator state",
              (unsigned)n);
    }
    /* The documented limit on how far a batch runs ahead of the clock. */
    CHECK(typeid_timestamp_ms(&batch[FILL_MAX - 1]) - fake_ms <= FILL_MAX / 4096 + 1,
          "fill ran too far ahead of the clock");
}

/* Batches, single IDs and a clock rollback in one sequence stay ordered. */
static void test_fill_continues_sequence(void) {
    typeid_gen_t gen;
    typeid_t before, after;
    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    typeid_gen_next(&gen, &before, "evt");
    fake_ms -= 5000;
    CHECK(typeid_gen_fill(&gen, batch, 100, "evt") == TYPEID_OK, "fill after rollback");
    CHECK(typeid_compare(&before, &batch[0]) < 0, "batch not after the previous ID");
    typeid_gen_next(&gen, &after, "evt");
    CHECK(typeid_compare(&batch[99], &after) < 0, "ID not after the previous batch");
    fake_ms += 10000;
    CHECK(typeid_gen_fill(&gen, batch, 1, "evt") == TYPEID_OK, "fill after recovery");
    CHECK(typeid_timestamp_ms(&batch[0]) == fake_ms, "batch did not follow the clock");
}

static void test_fill_random_failure(void) {
    typeid_gen_t gen;
    typeid_t before, after;
    typeid_gen_init(&gen);
    fake_ms = 1700000000000ULL;
    typeid_gen_next(&gen, &before, "evt");
    rng_calls_left = 0;
    CHECK(typeid_gen_fill(&gen, batch, 100, "evt") == TYPEID_ERR_RANDOM, "failure not reported");
    CHECK(typeid_gen_fill(&gen, batch, 0, "evt") == TYPEID_OK, "empty batch needs no random");
    rng_calls_left = 2; /* fail part way through the batch */
    CHECK(typeid_gen_fill(&gen, batch, 100, "evt") == TYPEID_ERR_RANDOM, "late failure ignored");
    rng_calls_left = -1;
    CHECK(typeid_gen_next(&gen, &after, "evt") == TYPEID_OK, "generator unusable after failure");
    CHECK(typeid_compare(&before, &after) < 0, "order broken after failure");
    CHECK(typeid_compare(&batch[49], &after) < 0, "ID reissued after a partial batch");
}

int main(void) {
    test_fixed_clock();
    test_counter_exhaustion();
    test_clock_goes_backwards();
    test_new_uses_clock();
    test_invalid_prefix_keeps_state();
    test_fill_matches_next();
    test_fill_continues_sequence();
    test_fill_random_failure();
    printf("%d checks, %d failures (generator, fake clock)\n", checks, failures);
    return failures ? 1 : 0;
}
