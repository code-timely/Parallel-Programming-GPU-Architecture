# Parallel Programming & GPU Architecture

Source code and benchmark notes for parallel programming and GPU coursework at IIT Kanpur.

| Area | Code and results | Report |
| --- | --- | --- |
| Shared-memory solvers | [CPU solvers](cpu-solvers/) contains pthreads implementations of exact graph coloring and an inversion-free structured linear solver. | [CS433 Assignment 1](cpu-solvers/cs433-assignment-1-report.pdf) |
| CUDA binary instrumentation and cache modeling | [CS623 Assignment 1 brief](https://www.cse.iitk.ac.in/users/cs623/2026Autumn/lec623/part1/assignment/assignment1.txt) describes the NVBit divergence and L1 cache study. The implementation is pending upload. | Pending upload |
| Synchronization | [Synchronization](synchronization/) contains producer–consumer semaphore variants and concurrent graph locking benchmarks. | [CS433 Assignment 2](synchronization/cs433-assignment-2-report.pdf) |
| Optimized CUDA kernels | [CUDA matrix–vector computation](cuda-matrix-vector/) contains four GPU implementations of `xᵀAy` and two OpenMP baselines. | [CS433 Assignment 3](cuda-matrix-vector/cs433-assignment-3-report.pdf) |

The CS433 code and reported benchmarks are Group 4 work by Saksham Agarwal, Tejas Singh, and Yatharth Dangi. Each directory includes build and run instructions.
