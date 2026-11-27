#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <sys/time.h>

static inline void custom_lock(volatile int* lock_var) {
    // Spin until we successfully swap 0 (unlocked) to 1 (locked)
    while (!__sync_bool_compare_and_swap(lock_var, 0, 1)) {
        // Optimization: Wait passively while locked to reduce bus traffic
        while (*lock_var == 1) {
            __asm__ volatile("pause" ::: "memory"); // x86 pause instruction (optional but highly recommended for spinlocks)
        }
    }
}

static inline void custom_unlock(volatile int* lock_var) {
    // Release the lock (memory barrier included)
    __sync_lock_release(lock_var);
}

typedef struct list_node list_node; 

struct list_node {
    int32_t val;
    list_node* next;
    volatile int lock; // P5: 0 means unlocked, 1 means locked
}; 

typedef struct {
    int32_t num_vertices;
    list_node** adjList; 
} graph;

typedef struct {
    int opcode; 
    int32_t u;
    int32_t v;
} operation;

typedef struct {
    int thread_id;
    int start_idx;
    int end_idx;
    operation* ops;
    graph* g;
} thread_data;

bool insert_edge(graph* g, int32_t u, int32_t v) {
    list_node* prev = g->adjList[u];
    custom_lock(&prev->lock);
    
    list_node* curr = prev->next;
    if (curr != NULL) custom_lock(&curr->lock);
    
    while (curr != NULL && curr->val < v) {
        custom_unlock(&prev->lock);
        prev = curr;
        curr = curr->next;
        if (curr != NULL) custom_lock(&curr->lock);
    }
    
    if (curr != NULL && curr->val == v) {
        custom_unlock(&prev->lock);
        custom_unlock(&curr->lock);
        return false;
    }
    
    list_node* new_node = (list_node*)malloc(sizeof(list_node));
    new_node->val = v;
    new_node->next = curr;
    new_node->lock = 0; // Initialize as unlocked
    
    prev->next = new_node;
    
    custom_unlock(&prev->lock);
    if (curr != NULL) custom_unlock(&curr->lock);
    return true;
}

bool delete_edge(graph* g, int32_t u, int32_t v) {
    list_node* prev = g->adjList[u];
    custom_lock(&prev->lock);
    
    list_node* curr = prev->next;
    if (curr != NULL) custom_lock(&curr->lock);
    
    while (curr != NULL && curr->val < v) {
        custom_unlock(&prev->lock);
        prev = curr;
        curr = curr->next;
        if (curr != NULL) custom_lock(&curr->lock);
    }
    
    if (curr != NULL && curr->val == v) {
        prev->next = curr->next;
        
        custom_unlock(&curr->lock);
        custom_unlock(&prev->lock);
        
        free(curr); // Lock is already dropped, safe to free
        return true;
    }
    
    custom_unlock(&prev->lock);
    if (curr != NULL) custom_unlock(&curr->lock);
    return false;
}

bool search_edge(graph* g, int32_t u, int32_t v) {
    list_node* prev = g->adjList[u];
    custom_lock(&prev->lock);
    
    list_node* curr = prev->next;
    if (curr != NULL) custom_lock(&curr->lock);
    
    while (curr != NULL && curr->val < v) {
        custom_unlock(&prev->lock);
        prev = curr;
        curr = curr->next;
        if (curr != NULL) custom_lock(&curr->lock);
    }
    
    bool found = (curr != NULL && curr->val == v);
    
    custom_unlock(&prev->lock);
    if (curr != NULL) custom_unlock(&curr->lock);
    
    return found;
}

void* worker_thread(void* arg) {
    thread_data* tdata = (thread_data*)arg;
    for (int i = tdata->start_idx; i < tdata->end_idx; i++) {
        operation op = tdata->ops[i];
        if (op.opcode == 0) insert_edge(tdata->g, op.u, op.v);
        else if (op.opcode == 1) delete_edge(tdata->g, op.u, op.v);
        else if (op.opcode == 2) search_edge(tdata->g, op.u, op.v);
    }
    return NULL;
}

int main(int argc, char* argv[]) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <op_file> <num_ops> <thread_count>\n", argv[0]);
        return 1;
    }
    
    char* filename = argv[1];
    int num_ops = atoi(argv[2]);
    int thread_count = atoi(argv[3]);

    int32_t max_vertices = 10000; 
    graph* g = (graph*)malloc(sizeof(graph));
    g->num_vertices = max_vertices;
    g->adjList = (list_node**)malloc(max_vertices * sizeof(list_node*));
    
    for (int i = 0; i < max_vertices; i++) {
        g->adjList[i] = (list_node*)malloc(sizeof(list_node));
        g->adjList[i]->val = -1; 
        g->adjList[i]->next = NULL;
        g->adjList[i]->lock = 0; 
    }

    operation* ops = (operation*)malloc(num_ops * sizeof(operation));
    FILE* fp = fopen(filename, "r");
    if (!fp) {
        perror("Error opening file");
        return 1;
    }

    for (int i = 0; i < num_ops; i++) {
        if (fscanf(fp, "%d %" SCNd32 " %" SCNd32, &ops[i].opcode, &ops[i].u, &ops[i].v) != 3) {
            fprintf(stderr, "Error reading operation %d\n", i);
            break;
        }
    }
    fclose(fp);

    pthread_t* threads = (pthread_t*)malloc(thread_count * sizeof(pthread_t));
    thread_data* t_data = (thread_data*)malloc(thread_count * sizeof(thread_data));
    
    int ops_per_thread = num_ops / thread_count;
    int remainder = num_ops % thread_count;
    int current_idx = 0;

    struct timeval start, end;
    gettimeofday(&start, NULL);

    for (int i = 0; i < thread_count; i++) {
        t_data[i].thread_id = i;
        t_data[i].g = g;
        t_data[i].ops = ops;
        t_data[i].start_idx = current_idx;
        
        int count = ops_per_thread + (i < remainder ? 1 : 0);
        t_data[i].end_idx = current_idx + count;
        current_idx += count;

        pthread_create(&threads[i], NULL, worker_thread, &t_data[i]);
    }

    for (int i = 0; i < thread_count; i++) {
        pthread_join(threads[i], NULL);
    }

    gettimeofday(&end, NULL);
    double time_taken = (end.tv_sec - start.tv_sec) * 1e6;
    time_taken = (time_taken + (end.tv_usec - start.tv_usec)) * 1e-6;

    printf("Execution Time (P5, %d threads): %f seconds\n", thread_count, time_taken);

    free(ops);
    free(threads);
    free(t_data);
    return 0;
}