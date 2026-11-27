# Synchronization

These CS433 Assignment 2 benchmarks target x86-64 Linux. They use POSIX threads, x86 atomic instructions in the custom variants, and GNU command-line utilities in the benchmark scripts.

Start each command block from the `synchronization` directory.

## Producer–consumer semaphores

The [producer–consumer programs](producer-consumer/) share a bounded-buffer workload with multiple producers and one consumer.

| Program | Synchronization |
| --- | --- |
| `p1` | FIFO busy-wait semaphore using atomic compare-and-exchange |
| `p2` | Mutex-based busy-wait semaphore |
| `p3` | POSIX semaphore |
| `p4` | Mutex and condition variable |

```sh
cd producer-consumer
make
bash ./check.sh
make vanilla
./bench.sh 5 results.csv
PROGS='p1 p2 p3 p4' ./bench.sh 5 padded-results.csv
```

The default build pads buffer slots to separate cache lines. The `vanilla` target builds the corresponding unpadded `p1v`–`p4v` executables. With 8 producers, 100 padded slots, and 10 million total items, the report records five-run medians of 1.574 s, 16.274 s, 13.716 s, and 13.817 s for `p1` through `p4` respectively.

## Concurrent directed graph

The [graph programs](concurrent-graph/) run a mixed insert, delete, and search workload over adjacency lists.

| Program | Locking strategy |
| --- | --- |
| `p1` | One mutex for the graph |
| `p2` | One mutex per adjacency list |
| `p3` | Per-node mutex and lock coupling |
| `p4` | Per-node read/write lock and lock coupling |
| `p5` | Per-node test-and-test-and-set spinlock |
| `p6` | Optimistic traversal with a per-node spinlock |

```sh
cd concurrent-graph
make
python3 gen_tests.py
./bench.sh 5 rerun-results.csv
```

[Recorded graph benchmarks](concurrent-graph/graph_results.csv) include the median, minimum, and maximum runtime for each combination of strategy, workload, and thread count. The structured linear solver uses a separate [sense-reversing barrier](../cpu-solvers/q2.cpp).
