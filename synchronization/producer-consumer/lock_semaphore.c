#include "lock_semaphore.h"

void lock_sem_init(lock_sem_t *sem, int32_t initial_value) {
    if (!sem) {
        fprintf(stderr, "lock_sem_init: null semaphore pointer\n");
        exit(1);
    }
    sem->count = initial_value;
    pthread_mutex_init(&sem->lock, NULL);
}

/* Busy-wait semaphore protected by an internal mutex. */
void lock_sem_wait(lock_sem_t *sem) {
    if (!sem) {
        fprintf(stderr, "lock_sem_wait: null semaphore pointer\n");
        exit(1);
    }
    for (;;) {
        pthread_mutex_lock(&sem->lock);
        if (sem->count > 0) {
            sem->count--;
            pthread_mutex_unlock(&sem->lock);
            return;
        }
        pthread_mutex_unlock(&sem->lock);
        cpu_relax();
    }
}

void lock_sem_post(lock_sem_t *sem) {
    if (!sem) {
        fprintf(stderr, "lock_sem_post: null semaphore pointer\n");
        exit(1);
    }
    pthread_mutex_lock(&sem->lock);
    sem->count++;
    pthread_mutex_unlock(&sem->lock);
}

void lock_sem_destroy(lock_sem_t *sem) {
    if (!sem) return;
    pthread_mutex_destroy(&sem->lock);
}
