/*
 * common.h - helpers shared by P1..P4 (multi-producer / single-consumer)
 */
#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>

#define CACHE_LINE    64
#define CACHE_ALIGNED __attribute__((aligned(CACHE_LINE)))

/* Optional experiment: build with -DPAD_SLOTS to give every array slot its
 * own cache line (removes false sharing between slots, costs 16x memory). */
#ifdef PAD_SLOTS
#define SLOT_STRIDE (CACHE_LINE / sizeof(int32_t))
#else
#define SLOT_STRIDE 1
#endif

/* ---------- low level atomics (x86, cmpxchg only) ---------- */

/* PAUSE: cheaper, friendlier spinning (less bus traffic, helps SMT siblings) */
static inline void cpu_relax(void) {
    __asm__ volatile ("pause" ::: "memory");
}

/* lock cmpxchg. Returns the value that was *observed* in *ptr.
 * The CAS succeeded iff the returned value == expected. On failure the
 * caller gets the fresh value for free and does not need to re-read *ptr. */
static inline int32_t cas_val(int32_t expected, int32_t desired, volatile int32_t *ptr) {
    __asm__ volatile ("lock cmpxchgl %2, %1"
                      : "+a"(expected), "+m"(*ptr)
                      : "r"(desired)
                      : "memory", "cc");
    return expected;
}

/* The class-style interface: 1 if *ptr was oldVal and is now newVal. */
static inline unsigned char CompareAndSet(int32_t oldVal, int32_t newVal, volatile int32_t *ptr) {
    return cas_val(oldVal, newVal, ptr) == oldVal;
}

/* Wrap-around-safe (defined behaviour) 32-bit addition. */
static inline int32_t wrap_add(int32_t a, int32_t b) {
    return (int32_t)((uint32_t)a + (uint32_t)b);
}

/* Lock-free fetch-and-increment built only from cmpxchg. Returns old value. */
static inline int32_t cas_fetch_inc(volatile int32_t *ptr) {
    int32_t cur = *ptr;
    for (;;) {
        int32_t seen = cas_val(cur, wrap_add(cur, 1), ptr);
        if (seen == cur) return cur;
        cur = seen;
        cpu_relax();
    }
}

/* ---------- shared program scaffolding ---------- */

typedef struct {
    int32_t total_products;
    int32_t array_size;
} producer_args;

/* Counter alone on its own cache line. */
typedef struct {
    volatile int32_t v;
} CACHE_ALIGNED padded_counter;

/* Slot index (in int32_t units) for the c-th produced item. */
static inline size_t slot_of(int32_t c, int32_t size) {
    return (size_t)((uint32_t)c % (uint32_t)size) * SLOT_STRIDE;
}

static inline volatile int32_t *alloc_array(int32_t N) {
    size_t bytes = (size_t)N * SLOT_STRIDE * sizeof(int32_t);
    bytes = (bytes + CACHE_LINE - 1) & ~(size_t)(CACHE_LINE - 1);
    void *p = NULL;
    if (posix_memalign(&p, CACHE_LINE, bytes) != 0) { perror("posix_memalign"); exit(1); }
    return (volatile int32_t *)p;
}

static inline void init_array(volatile int32_t *array, int32_t N) {
    for (int32_t i = 0; i < N; i++)
        array[(size_t)i * SLOT_STRIDE] = -1;      /* -1 == empty slot */
}

static inline void parse_args(int argc, char **argv, int32_t *N, int32_t *P, int32_t *n) {
    if (argc < 4) {
        fprintf(stderr, "usage: %s <N> <P> <n>\n", argv[0]);
        exit(1);
    }
    long a = strtol(argv[1], NULL, 10);
    long b = strtol(argv[2], NULL, 10);
    long c = strtol(argv[3], NULL, 10);
    if (a <= 0 || b <= 0 || c <= 0 || (int64_t)b * c > INT32_MAX) {
        fprintf(stderr, "N, P, n must be > 0 and P*n must fit in int32\n");
        exit(1);
    }
    *N = (int32_t)a; *P = (int32_t)b; *n = (int32_t)c;
}

static inline double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* Printing happens AFTER the timer is stopped (stdout I/O is not part of the
 * synchronisation cost we want to measure). */
static inline void print_results(const int32_t *out, int64_t total) {
    static char buf[1 << 16];
    setvbuf(stdout, buf, _IOFBF, sizeof buf);
    for (int64_t i = 0; i < total; i++)
        printf("%d ", out[i]);
    printf("\n");
    fflush(stdout);
}

#endif
