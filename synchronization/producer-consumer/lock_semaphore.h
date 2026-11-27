#ifndef LOCK_SEMAPHORE_H
#define LOCK_SEMAPHORE_H

#include <pthread.h>
#include "common.h"

typedef struct {
    volatile int32_t count;
    pthread_mutex_t  lock;
} CACHE_ALIGNED lock_sem_t;

void lock_sem_init(lock_sem_t *sem, int32_t initial_value);
void lock_sem_wait(lock_sem_t *sem);
void lock_sem_post(lock_sem_t *sem);
void lock_sem_destroy(lock_sem_t *sem);

#endif
