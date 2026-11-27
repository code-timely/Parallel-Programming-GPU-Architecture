#include "custom_semaphore.h"

void custom_sem_init(custom_sem_t *sem, int32_t initial_value) {
    if (!sem) {
        fprintf(stderr, "custom_sem_init: null semaphore pointer\n");
        exit(1);
    }
    sem->ticket = 0;
    sem->count  = initial_value;
    __asm__ volatile ("" ::: "memory");
}

/* Busy-wait, FIFO via ticket. */
void custom_sem_wait(custom_sem_t *sem) {
    if (!sem) {
        fprintf(stderr, "custom_sem_wait: null semaphore pointer\n");
        exit(1);
    }

    int32_t my_ticket = cas_fetch_inc(&sem->ticket);   /* join the queue */

    /* Wrap-around-safe form of (count - my_ticket > 0). */
    while ((int32_t)((uint32_t)sem->count - (uint32_t)my_ticket) <= 0)
        cpu_relax();
}

void custom_sem_post(custom_sem_t *sem) {
    if (!sem) {
        fprintf(stderr, "custom_sem_post: null semaphore pointer\n");
        exit(1);
    }
    (void)cas_fetch_inc(&sem->count);
}

void custom_sem_destroy(custom_sem_t *sem) {
    if (!sem) return;
    sem->ticket = 0;
    sem->count  = 0;
}
