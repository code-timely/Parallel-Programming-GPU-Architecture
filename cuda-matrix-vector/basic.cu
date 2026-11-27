#include <cuda_runtime.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <vector>

__global__ void initialize(float *A, float *x, float *y, size_t m, size_t n) {
    size_t id = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    size_t step = (size_t)blockDim.x * gridDim.x;
    for (size_t k = id; k < m * n; k += step) A[k] = 1.0f;
    for (size_t i = id; i < m; i += step) x[i] = 2.0f;
    for (size_t j = id; j < n; j += step) y[j] = 3.0f;
}

__global__ void bilinear(float *A, float *x, float *y, float *partial, size_t n, size_t count, size_t threads) {
    size_t id = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    float sum = 0;
    size_t chunk = (count + threads - 1) / threads;
    size_t end = min(count, (id + 1) * chunk);
    for (size_t k = id * chunk; k < end; k++) sum += (x[k / n] * A[k]) * y[k % n];
    partial[id] = sum;
}

__global__ void serial_sum(float *partial, float *result, size_t count) {
    float sum = 0;
    for (size_t i = 0; i < count; i++) sum += partial[i];
    *result = sum;
}

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cout << "Usage: basic m n threads\n";
        return 1;
    }
    size_t m = strtoull(argv[1], nullptr, 10), n = strtoull(argv[2], nullptr, 10);
    size_t threads = strtoull(argv[3], nullptr, 10), count = m * n;
    int block = (int)std::min<size_t>(64, threads);
    if (!m || !n || !threads || (m & (m - 1)) || (n & (n - 1)) || (threads & (threads - 1))) {
        std::cerr << "Use power-of-two dimensions and threads\n";
        return 1;
    }
    float *A, *x, *y, *partial, *scratch;
    cudaMalloc(&A, count * sizeof(float));
    cudaMalloc(&x, m * sizeof(float));
    cudaMalloc(&y, n * sizeof(float));
    cudaMalloc(&partial, threads * sizeof(float));
    cudaMalloc(&scratch, threads * sizeof(float));
    initialize<<<256, 256>>>(A, x, y, m, n);
    cudaError_t error = cudaGetLastError();
    if (error == cudaSuccess) error = cudaDeviceSynchronize();
    if (error != cudaSuccess) { std::cerr << cudaGetErrorString(error) << '\n'; return 1; }
    std::vector<float> hostA(count), hostX(m), hostY(n);
    cudaMemcpy(hostA.data(), A, count * sizeof(float), cudaMemcpyDeviceToHost);
    cudaMemcpy(hostX.data(), x, m * sizeof(float), cudaMemcpyDeviceToHost);
    cudaMemcpy(hostY.data(), y, n * sizeof(float), cudaMemcpyDeviceToHost);
    double reference = 0;
    for (size_t i = 0; i < m; i++)
        for (size_t j = 0; j < n; j++) reference += double(hostX[i]) * hostA[i * n + j] * hostY[j];
    cudaEvent_t start, stop;
    cudaEventCreate(&start); cudaEventCreate(&stop);
    cudaEventRecord(start);
    unsigned blocks = (unsigned)(threads / block);
    bilinear<<<blocks, block>>>(A, x, y, partial, n, count, threads);
    serial_sum<<<1, 1>>>(partial, scratch, threads);
    float *answer = scratch;
    cudaEventRecord(stop);
    error = cudaGetLastError();
    if (error == cudaSuccess) error = cudaEventSynchronize(stop);
    if (error != cudaSuccess) { std::cerr << cudaGetErrorString(error) << '\n'; return 1; }
    float ms, result;
    cudaEventElapsedTime(&ms, start, stop);
    cudaMemcpy(&result, answer, sizeof(float), cudaMemcpyDeviceToHost);
    std::cout << std::setprecision(12) << "Result: " << result << "\nCPU reference: " << reference
              << "\nAbsolute difference: " << std::abs(result - reference) << "\nBlock size: " << block << "\nBlocks: " << blocks << "\nTime (ms): " << ms << '\n';
    cudaFree(A); cudaFree(x); cudaFree(y); cudaFree(partial); cudaFree(scratch);
    cudaEventDestroy(start); cudaEventDestroy(stop);
    return 0;
}
