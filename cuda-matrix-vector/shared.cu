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
    for (size_t k = id; k < count; k += threads) sum += (x[k / n] * A[k]) * y[k % n];
    extern __shared__ float sums[];
    sums[threadIdx.x] = sum;
    __syncthreads();
    for (int stride = blockDim.x / 2; stride; stride /= 2) {
        if (threadIdx.x < stride) sums[threadIdx.x] += sums[threadIdx.x + stride];
        __syncthreads();
    }
    if (threadIdx.x == 0) partial[blockIdx.x] = sums[0];
}

__global__ void shared_sum(float *input, float *output, size_t count) {
    extern __shared__ float sums[];
    size_t id = (size_t)blockIdx.x * blockDim.x * 2 + threadIdx.x;
    sums[threadIdx.x] = (id < count ? input[id] : 0) + (id + blockDim.x < count ? input[id + blockDim.x] : 0);
    __syncthreads();
    for (int stride = blockDim.x / 2; stride; stride /= 2) {
        if (threadIdx.x < stride) sums[threadIdx.x] += sums[threadIdx.x + stride];
        __syncthreads();
    }
    if (threadIdx.x == 0) output[blockIdx.x] = sums[0];
}

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cout << "Usage: shared m n threads\n";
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
    bilinear<<<blocks, block, block * sizeof(float)>>>(A, x, y, partial, n, count, threads);
    size_t active = blocks;
    while (active > 1) {
        size_t next = (active + 511) / 512;
        shared_sum<<<(unsigned)next, 256, 256 * sizeof(float)>>>(partial, scratch, active);
        float *temp = partial; partial = scratch; scratch = temp;
        active = next;
    }
    float *answer = partial;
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
