/* P3: multi-producer / single-consumer using Linux (POSIX) semaphores. */
#include <pthread.h>
#include <semaphore.h>
#include <errno.h>
#include <assert.h>
#include "common.h"

typedef struct { sem_t s; } CACHE_ALIGNED padded_sem_t;   /* one cache line each */

static volatile int32_t *array;
static padded_counter    write_counter;
static padded_sem_t      empty_slots;
static padded_sem_t      full_slots;
static int32_t          *out;

static inline void sem_wait_retry(sem_t *s) {
    while (sem_wait(s) == -1 && errno == EINTR) ;
}

static void *produce(void *param) {
    const producer_args *a = (const producer_args *)param;

    for (int32_t i = 0; i < a->total_products; i++) {
        sem_wait_retry(&empty_slots.s);

        int32_t c = cas_fetch_inc(&write_counter.v);
        array[slot_of(c, a->array_size)] = c;

        sem_post(&full_slots.s);
    }
    return NULL;
}

static void consume(int32_t total, int32_t size) {
    int32_t rp = 0;
    for (int32_t i = 0; i < total; i++) {
        sem_wait_retry(&full_slots.s);

        volatile int32_t *slot = &array[(size_t)rp * SLOT_STRIDE];
        while (*slot == -1) cpu_relax();

        out[i] = *slot;
        *slot  = -1;
        sem_post(&empty_slots.s);

        if (++rp == size) rp = 0;
    }
}

int main(int argc, char *argv[]) {
    int32_t N, P, n;
    parse_args(argc, argv, &N, &P, &n);

    array = alloc_array(N);
    out   = (int32_t *)malloc((size_t)n * P * sizeof(int32_t));
    pthread_t *tid = (pthread_t *)malloc((size_t)P * sizeof(pthread_t));
    producer_args arg = { .total_products = n, .array_size = N };
    assert(array && out && tid);

    init_array(array, N);
    write_counter.v = 0;
    sem_init(&empty_slots.s, 0, (unsigned)N);
    sem_init(&full_slots.s, 0, 0);

    /* --- START TIMING --- */
    double t0 = now_sec();

    for (int32_t i = 0; i < P; i++) {
        if (pthread_create(&tid[i], NULL, produce, &arg) != 0) { perror("pthread_create"); exit(1); }
    }
    consume(n * P, N);
    for (int32_t i = 0; i < P; i++) pthread_join(tid[i], NULL);

    double t1 = now_sec();
    /* --- STOP TIMING --- */

    fprintf(stderr, "Execution time (P3): %f seconds\n", t1 - t0);
    print_results(out, (int64_t)n * P);

    sem_destroy(&full_slots.s);
    sem_destroy(&empty_slots.s);
    free((void *)array); free(out); free(tid);
    return 0;
}
