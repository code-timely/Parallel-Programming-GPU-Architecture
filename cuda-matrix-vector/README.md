# CUDA matrix–vector computation

Computes the scalar bilinear form `xᵀAy` for a row-major single-precision matrix `A`. Each executable checks its result against a double-precision CPU reference.

| Source | Implementation |
| --- | --- |
| `basic.cu` | Contiguous work per thread with a serial final sum |
| `coalesced.cu` | Warp-coalesced matrix loads with a serial final sum |
| `tree.cu` | Coalesced loads and a parallel tree reduction in global memory |
| `shared.cu` | Coalesced loads and a block-level tree reduction in shared memory |
| `cpu_fused.cpp` | OpenMP baseline accumulating all terms directly |
| `cpu_matvec.cpp` | OpenMP baseline accumulating each row's matrix–vector product first |

Build with a CUDA toolkit and GPU for the CUDA programs, and an OpenMP-enabled compiler for the CPU baselines. Use the architecture flag for your GPU in place of the report's `sm_86` if needed.

```sh
for version in basic coalesced tree shared; do
  nvcc -O3 -std=c++17 -arch=sm_86 "$version.cu" -o "$version"
done
g++ -O3 -std=c++17 -fopenmp cpu_fused.cpp -o cpu_fused
g++ -O3 -std=c++17 -fopenmp cpu_matvec.cpp -o cpu_matvec
./shared 1024 1024 4096
./cpu_matvec 1024 1024 4
```

Arguments are the row count, column count, and thread count. Both dimensions and the CUDA thread count are powers of two. The OpenMP programs take 1–16 threads.

## Reported benchmarks

The CS433 Assignment 3 group report gives these best screening times on an NVIDIA RTX 3050 Laptop GPU for an `8192 × 8192` matrix. The best launch size was chosen separately for each CUDA version. Times exclude initialization and CPU reference computation.

| Version | Threads | Time (ms) |
| --- | ---: | ---: |
| Basic CUDA | 4,096 | 4.883 |
| Coalesced CUDA | 16,384 | 2.529 |
| CUDA tree reduction | 32,768 | 2.187 |
| CUDA shared-memory reduction | 32,768 | 2.042 |
| OpenMP matrix–vector baseline | 10 | 9.432 |

The shared-memory version achieved a 2.39× speedup over the best basic CUDA run and a 4.62× speedup over the best OpenMP run reported for this matrix.
