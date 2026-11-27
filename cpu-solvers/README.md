# Shared-memory solvers

Both programs use POSIX threads. Build them with a C++17 compiler and run the commands from this directory.

```sh
c++ -std=c++17 -O3 -pthread q1.cpp -o q1
c++ -std=c++17 -O3 -pthread q2.cpp -o q2
```

## Exact graph coloring

`q1.cpp` minimizes the number of colors for vertices and edges under three constraints. Adjacent vertices have different colors, each edge differs from both endpoints, and the three edges of a triangle have distinct colors. The solver builds a conflict graph and runs parallel DSATUR branch-and-bound.

The input starts with the vertex count, followed by one adjacency line per vertex. Each line lists only neighbors with a larger vertex index. The output lists the coloring and ends with the minimum number of colors.

```sh
printf '3\n1 2\n2\n\n' > triangle.in
./q1 triangle.in triangle.out 4
tail -n 1 triangle.out
```

The triangle needs 3 colors.

## Structured linear system

`q2.cpp` solves `Ax = y` without forming an inverse. Grouping rows and columns by distance from the middle index reveals a block lower-triangular system. The solver uses blocked forward substitution, parallel residual updates, and a sense-reversing barrier.

The input begins with `n` for a matrix of order `2n + 1`. List the stored coefficients of each row, then the right-hand-side vector. The output is the solution in the original variable order.

```sh
printf '1\n2 1 1\n4\n1 1 3\n7 8 12\n' > system.in
./q2 system.in system.out 4
cat system.out
```

The expected solution is `1 2 3`.

## Reported benchmarks

Selected single-run timings from the CS433 Assignment 1 group report.

| Workload | Timed phase | 1 thread | 8 threads | Speedup |
| --- | --- | ---: | ---: | ---: |
| Coloring, 75 vertices and 821 edges | Exact search | 302.2801 ms | 34.7767 ms | 8.69× |
| Structured system, `n = 10,000` | Solve | 0.116573 s | 0.046335 s | 2.52× |
| Structured system, `n = 30,000` | Solve | 1.042445 s | 0.412985 s | 2.52× |
