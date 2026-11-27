#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdbool.h>
#include <string.h>
#include <sys/time.h>

// --- Data Structures ---

typedef struct list_node list_node; 

struct list_node {
    int32_t val;
    list_node* next;
}; 

typedef struct {
    int32_t num_vertices;
    list_node** adjList;
    pthread_mutex_t* listLocks; // P2: Array of locks, one per list
} graph;

// Operation and thread structs remain unchanged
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
    pthread_mutex_lock(&g->listLocks[u]);
    
    list_node* curr = g->adjList[u];
    while (curr != NULL) {
        if (curr->val == v) {
            pthread_mutex_unlock(&g->listLocks[u]);
            return false; 
        }
        curr = curr->next;
    }
    
    list_node* new_node = (list_node*)malloc(sizeof(list_node));
    new_node->val = v;
    new_node->next = g->adjList[u];
    g->adjList[u] = new_node;
    
    pthread_mutex_unlock(&g->listLocks[u]);
    return true;
}

bool delete_edge(graph* g, int32_t u, int32_t v) {
    pthread_mutex_lock(&g->listLocks[u]);
    
    list_node* curr = g->adjList[u];
    list_node* prev = NULL;
    
    while (curr != NULL) {
        if (curr->val == v) {
            if (prev == NULL) g->adjList[u] = curr->next;
            else prev->next = curr->next;
            free(curr);
            pthread_mutex_unlock(&g->listLocks[u]);
            return true;
        }
        prev = curr;
        curr = curr->next;
    }
    
    pthread_mutex_unlock(&g->listLocks[u]);
    return false;
}

bool search_edge(graph* g, int32_t u, int32_t v) {
    pthread_mutex_lock(&g->listLocks[u]);
    
    list_node* curr = g->adjList[u];
    while (curr != NULL) {
        if (curr->val == v) {
            pthread_mutex_unlock(&g->listLocks[u]);
            return true;
        }
        curr = curr->next;
    }
    
    pthread_mutex_unlock(&g->listLocks[u]);
    return false;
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
    g->adjList = (list_node**)calloc(max_vertices, sizeof(list_node*));
    
    g->listLocks = (pthread_mutex_t*)malloc(max_vertices * sizeof(pthread_mutex_t));
    for (int i = 0; i < max_vertices; i++) {
        pthread_mutex_init(&g->listLocks[i], NULL);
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

    printf("Execution Time (P2, %d threads): %f seconds\n", thread_count, time_taken);

    free(ops);
    free(threads);
    free(t_data);
    for (int i = 0; i < max_vertices; i++) {
        pthread_mutex_destroy(&g->listLocks[i]);
    }
    free(g->listLocks);
    free(g->adjList);
    free(g);

    return 0;
}