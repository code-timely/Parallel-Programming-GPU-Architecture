/* P1: multi-producer / single-consumer using the lock-free FIFO semaphore. */
#include <pthread.h>
#include <assert.h>
#include "common.h"
#include "custom_semaphore.h"

static volatile int32_t *array;
static padded_counter    write_counter;     /* global production counter == value == slot id */
static custom_sem_t      empty_slots;
static custom_sem_t      full_slots;
static int32_t          *out;               /* consumed values, printed after timing */

static void *produce(void *param) {
    const producer_args *a = (const producer_args *)param;

    for (int32_t i = 0; i < a->total_products; i++) {
        custom_sem_wait(&empty_slots);

        /* One lock-free step claims both the slot and the value. */
        int32_t c = cas_fetch_inc(&write_counter.v);
        array[slot_of(c, a->array_size)] = c;

        custom_sem_post(&full_slots);
    }
    return NULL;
}

static void consume(int32_t total, int32_t size) {
    int32_t rp = 0;                                  /* consumer-private */
    for (int32_t i = 0; i < total; i++) {
        custom_sem_wait(&full_slots);

        volatile int32_t *slot = &array[(size_t)rp * SLOT_STRIDE];
        /* a producer may have posted before an earlier producer stored its value */
        while (*slot == -1) cpu_relax();

        out[i] = *slot;
        *slot  = -1;
        custom_sem_post(&empty_slots);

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
    custom_sem_init(&empty_slots, N);
    custom_sem_init(&full_slots, 0);

    /* --- START TIMING (allocation/initialisation excluded) --- */
    double t0 = now_sec();

    for (int32_t i = 0; i < P; i++) {
        if (pthread_create(&tid[i], NULL, produce, &arg) != 0) { perror("pthread_create"); exit(1); }
    }
    consume(n * P, N);
    for (int32_t i = 0; i < P; i++) pthread_join(tid[i], NULL);

    double t1 = now_sec();
    /* --- STOP TIMING --- */

    fprintf(stderr, "Execution time (P1): %f seconds\n", t1 - t0);
    print_results(out, (int64_t)n * P);

    custom_sem_destroy(&full_slots);
    custom_sem_destroy(&empty_slots);
    free((void *)array); free(out); free(tid);
    return 0;
}
