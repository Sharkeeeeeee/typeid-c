/* Tests for the monotonic generator under a controlled clock: a fixed
 * millisecond, a clock that goes backwards, counter exhaustion, and recovery.
 * Uses TYPEID_NOW_MS() to inject the time, so no sleeping and no flakiness. */
#include <stdint.h>

static uint64_t fake_ms;
#define TYPEID_NOW_MS() (fake_ms)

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

int main(void) {
    test_fixed_clock();
    test_counter_exhaustion();
    test_clock_goes_backwards();
    test_new_uses_clock();
    test_invalid_prefix_keeps_state();
    printf("%d checks, %d failures (generator, fake clock)\n", checks, failures);
    return failures ? 1 : 0;
}
