/* P4: multi-producer / single-consumer using condition variables.
 * POSIX mutexes are used ONLY to protect the condition variables' counters. */
#include <pthread.h>
#include <assert.h>
#include "common.h"

/* counter + mutex + condvar, on their own cache line(s) */
typedef struct {
    pthread_mutex_t m;
    pthread_cond_t  c;
    int32_t         count;
} CACHE_ALIGNED cv_sem_t;

static volatile int32_t *array;
static padded_counter    write_counter;
static cv_sem_t          empty_slots;
static cv_sem_t          full_slots;
static int32_t          *out;

static inline void cv_wait(cv_sem_t *s) {
    pthread_mutex_lock(&s->m);
    while (s->count == 0)
        pthread_cond_wait(&s->c, &s->m);
    s->count--;
    pthread_mutex_unlock(&s->m);
}

static inline void cv_post(cv_sem_t *s) {
    pthread_mutex_lock(&s->m);
    s->count++;
    pthread_cond_signal(&s->c);
    pthread_mutex_unlock(&s->m);
}

static void *produce(void *param) {
    const producer_args *a = (const producer_args *)param;

    for (int32_t i = 0; i < a->total_products; i++) {
        cv_wait(&empty_slots);

        int32_t c = cas_fetch_inc(&write_counter.v);
        array[slot_of(c, a->array_size)] = c;

        cv_post(&full_slots);
    }
    return NULL;
}

static void consume(int32_t total, int32_t size) {
    int32_t rp = 0;
    for (int32_t i = 0; i < total; i++) {
        cv_wait(&full_slots);

        volatile int32_t *slot = &array[(size_t)rp * SLOT_STRIDE];
        while (*slot == -1) cpu_relax();

        out[i] = *slot;
        *slot  = -1;
        cv_post(&empty_slots);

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
    pthread_mutex_init(&empty_slots.m, NULL); pthread_cond_init(&empty_slots.c, NULL); empty_slots.count = N;
    pthread_mutex_init(&full_slots.m,  NULL); pthread_cond_init(&full_slots.c,  NULL); full_slots.count  = 0;

    /* --- START TIMING --- */
    double t0 = now_sec();

    for (int32_t i = 0; i < P; i++) {
        if (pthread_create(&tid[i], NULL, produce, &arg) != 0) { perror("pthread_create"); exit(1); }
    }
    consume(n * P, N);
    for (int32_t i = 0; i < P; i++) pthread_join(tid[i], NULL);

    double t1 = now_sec();
    /* --- STOP TIMING --- */

    fprintf(stderr, "Execution time (P4): %f seconds\n", t1 - t0);
    print_results(out, (int64_t)n * P);

    pthread_mutex_destroy(&full_slots.m);  pthread_cond_destroy(&full_slots.c);
    pthread_mutex_destroy(&empty_slots.m); pthread_cond_destroy(&empty_slots.c);
    free((void *)array); free(out); free(tid);
    return 0;
}
