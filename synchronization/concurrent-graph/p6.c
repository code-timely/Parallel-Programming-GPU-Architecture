#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <sys/time.h>

// --- Custom Lock Operations ---

static inline void custom_lock(volatile int* lock_var) {
    while (!__sync_bool_compare_and_swap(lock_var, 0, 1)) {
        while (*lock_var == 1) {
            __asm__ volatile("pause" ::: "memory");
        }
    }
}

static inline void custom_unlock(volatile int* lock_var) {
    __sync_lock_release(lock_var);
}

// --- Data Structures ---

typedef struct list_node list_node; 

struct list_node {
    int32_t val;
    list_node* next;
    volatile int lock; 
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

// --- Optimistic Validation ---

// Validates that 'prev' is still reachable from the head, and still points to 'curr'
bool validate(graph* g, int32_t u, list_node* prev, list_node* curr) {
    list_node* node = g->adjList[u];
    while (node != NULL && node->val <= prev->val) {
        if (node == prev) {
            return prev->next == curr;
        }
        node = node->next;
    }
    return false;
}

// --- Graph Operations (P6: Optimistic Synchronization) ---

bool insert_edge(graph* g, int32_t u, int32_t v) {
    while (true) {
        // 1. Lock-free traversal
        list_node* prev = g->adjList[u];
        list_node* curr = prev->next;
        
        while (curr != NULL && curr->val < v) {
            prev = curr;
            curr = curr->next;
        }
        
        // 2. Lock the targets
        custom_lock(&prev->lock);
        if (curr != NULL) custom_lock(&curr->lock);
        
        // 3. Validate
        if (validate(g, u, prev, curr)) {
            // Validation passed, perform operation
            if (curr != NULL && curr->val == v) {
                custom_unlock(&prev->lock);
                custom_unlock(&curr->lock);
                return false; // Duplicate
            }
            
            list_node* new_node = (list_node*)malloc(sizeof(list_node));
            new_node->val = v;
            new_node->next = curr;
            new_node->lock = 0;
            
            prev->next = new_node;
            
            custom_unlock(&prev->lock);
            if (curr != NULL) custom_unlock(&curr->lock);
            return true;
        }
        
        // Validation failed! Drop locks and retry the while(true) loop
        custom_unlock(&prev->lock);
        if (curr != NULL) custom_unlock(&curr->lock);
    }
}

bool delete_edge(graph* g, int32_t u, int32_t v) {
    while (true) {
        // 1. Lock-free traversal
        list_node* prev = g->adjList[u];
        list_node* curr = prev->next;
        
        while (curr != NULL && curr->val < v) {
            prev = curr;
            curr = curr->next;
        }
        
        // 2. Lock the targets
        custom_lock(&prev->lock);
        if (curr != NULL) custom_lock(&curr->lock);
        
        // 3. Validate
        if (validate(g, u, prev, curr)) {
            if (curr != NULL && curr->val == v) {
                prev->next = curr->next;
                
                custom_unlock(&curr->lock);
                custom_unlock(&prev->lock);
                
                // We DO NOT call free(curr) here to avoid segfaults for other 
                // threads traversing lock-free. In a real system, you'd use Hazard Pointers.
                return true; 
            }
            
            custom_unlock(&prev->lock);
            if (curr != NULL) custom_unlock(&curr->lock);
            return false;
        }
        
        // Validation failed, retry
        custom_unlock(&prev->lock);
        if (curr != NULL) custom_unlock(&curr->lock);
    }
}

bool search_edge(graph* g, int32_t u, int32_t v) {
    while (true) {
        // 1. Lock-free traversal
        list_node* prev = g->adjList[u];
        list_node* curr = prev->next;
        
        while (curr != NULL && curr->val < v) {
            prev = curr;
            curr = curr->next;
        }
        
        // 2. Lock the targets
        custom_lock(&prev->lock);
        if (curr != NULL) custom_lock(&curr->lock);
        
        // 3. Validate
        if (validate(g, u, prev, curr)) {
            bool found = (curr != NULL && curr->val == v);
            
            custom_unlock(&prev->lock);
            if (curr != NULL) custom_unlock(&curr->lock);
            return found;
        }
        
        // Validation failed, retry
        custom_unlock(&prev->lock);
        if (curr != NULL) custom_unlock(&curr->lock);
    }
}

// --- Worker Thread ---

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

// --- Main Execution ---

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

    printf("Execution Time (P6, %d threads): %f seconds\n", thread_count, time_taken);

    free(ops);
    free(threads);
    free(t_data);
    return 0;
}