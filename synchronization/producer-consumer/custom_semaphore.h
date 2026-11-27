#ifndef CUSTOM_SEMAPHORE_H
#define CUSTOM_SEMAPHORE_H

#include "common.h"

/*
 * Lock-free, FIFO, busy-waiting semaphore built only from cmpxchg.
 *
 *   ticket : next ticket to hand out        (hammered by waiters)
 *   count  : initial_value + number of posts (hammered by posters, spun on by waiters)
 *
 * A waiter draws ticket t and may proceed once count > t.
 * Tickets are served in the order they were drawn => FIFO.
 * Each field lives on its own cache line to avoid false sharing.
 */
typedef struct {
    volatile int32_t ticket CACHE_ALIGNED;
    volatile int32_t count  CACHE_ALIGNED;
} custom_sem_t;

void custom_sem_init(custom_sem_t *sem, int32_t initial_value);
void custom_sem_wait(custom_sem_t *sem);
void custom_sem_post(custom_sem_t *sem);
void custom_sem_destroy(custom_sem_t *sem);

#endif
