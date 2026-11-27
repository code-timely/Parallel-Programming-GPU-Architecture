#include <omp.h>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <vector>

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cout << "Usage: cpu_matvec m n threads\n";
        return 1;
    }
    size_t m = strtoull(argv[1], nullptr, 10), n = strtoull(argv[2], nullptr, 10);
    int threads = atoi(argv[3]);
    if (!m || !n || (m & (m - 1)) || (n & (n - 1)) || threads < 1 || threads > 16) {
        std::cerr << "Use power-of-two dimensions and 1..16 CPU threads\n";
        return 1;
    }
    std::vector<float> A(m * n), x(m), y(n);
    for (size_t k = 0; k < m * n; k++) A[k] = 1.0f;
    for (size_t i = 0; i < m; i++) x[i] = 2.0f;
    for (size_t j = 0; j < n; j++) y[j] = 3.0f;
    double reference = 0;
    for (size_t i = 0; i < m; i++)
        for (size_t j = 0; j < n; j++) reference += double(x[i]) * A[i * n + j] * y[j];
    double result = 0;
    omp_set_dynamic(0);
    auto start = std::chrono::steady_clock::now();
    #pragma omp parallel for num_threads(threads) schedule(static) reduction(+:result)
    for (long long i = 0; i < (long long)m; i++) {
        float row = 0;
        for (size_t j = 0; j < n; j++) row += A[i * n + j] * y[j];
        row *= x[i];
        result += row;
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::cout << std::setprecision(12) << "Result: " << result << "\nCPU reference: " << reference
              << "\nAbsolute difference: " << std::abs(result - reference) << "\nTime (ms): " << ms << '\n';
    return 0;
}
