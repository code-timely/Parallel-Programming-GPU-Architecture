// CS433 Assignment 1, Question 2: structured system Ax = y (POSIX threads).
//
// Row i of the (2n+1)x(2n+1) matrix A is non-zero only between columns
// min(i, 2n-i) and max(i, 2n-i). Group indices into "layers": layer k holds
// the rows/columns n-k and n+k (layer 0 is just n). Rows of layer k only touch
// columns of layers 0..k, so after reordering unknowns by layer, A is block
// lower triangular with 2x2 diagonal blocks (1x1 for layer 0). The solve is a
// block forward substitution: x_n first, then one 2x2 system per layer.
//
// Parallel scheme (right-looking, blocked, lookahead of one block):
//   layers are grouped into blocks of BLK layers. Once block b is solved, every
//   row in a later layer subtracts the contribution of block b's unknowns from
//   its residual (a streaming matrix-vector product over a contiguous "panel").
//   Thread 0 first updates the rows of block b+1 and solves block b+1 while the
//   other threads update the remaining rows; one barrier per block.
//
// Storage: the band is repacked at input time into exactly the order in which
// the solver consumes it (panel b = all rows beyond block b restricted to the
// columns of block b, row-major and contiguous; plus small diagonal blocks), so
// the hot loop is a pure unit-stride stream with no zeros stored.

#include <pthread.h>
#include <sched.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#ifndef Q2_BLOCK
#define Q2_BLOCK 64
#endif

namespace {

constexpr int kCacheLine = 64;

double now_sec() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

[[noreturn]] void die(const char* msg) {
    std::fprintf(stderr, "error: %s\n", msg);
    std::exit(1);
}

void* aligned_malloc(size_t bytes) {
    void* p = nullptr;
    if (bytes == 0) bytes = kCacheLine;
    if (posix_memalign(&p, kCacheLine, bytes) != 0) die("out of memory");
    return p;
}

// Sense-reversing centralized barrier. Spins briefly, then yields so that an
// oversubscribed run (threads > cores) still makes progress.
struct alignas(kCacheLine) SpinBarrier {
    alignas(kCacheLine) std::atomic<int> count{0};
    alignas(kCacheLine) std::atomic<int> sense{0};
    int nthreads = 1;

    void wait(int& local_sense) {
        local_sense ^= 1;
        if (count.fetch_add(1, std::memory_order_acq_rel) == nthreads - 1) {
            count.store(0, std::memory_order_relaxed);
            sense.store(local_sense, std::memory_order_release);
        } else {
            int spins = 0;
            while (sense.load(std::memory_order_acquire) != local_sense) {
                if (++spins > 2000) sched_yield();
            }
        }
    }
};

struct alignas(kCacheLine) PaddedCounter {
    std::atomic<long> v{0};
};

struct Problem {
    int n = 0;          // half size
    long N = 0;         // 2n+1
    int nb = 0;         // number of layer blocks
    std::vector<int> L0, L1;         // block b covers layers [L0[b], L1[b])
    std::vector<size_t> panel_off;   // panel b offset into data
    std::vector<size_t> diag_off;    // diagonal block b offset into data
    double* data = nullptr;          // packed matrix
    double* res = nullptr;           // residual, indexed in layer order q
    double* x = nullptr;             // solution, natural order
    double ann = 0.0;                // A[n][n]
};

// Row-order index q: q=0 is row n; q=2j-1 is row n-j; q=2j is row n+j.
inline long q_begin(int layer) { return layer == 0 ? 0 : 2L * layer - 1; }

inline int block_of_layer(int layer) { return layer == 0 ? 0 : 1 + (layer - 1) / Q2_BLOCK; }

void build_blocks(Problem& P) {
    const int n = P.n;
    P.nb = 1 + (n + Q2_BLOCK - 1) / Q2_BLOCK;
    P.L0.resize(P.nb);
    P.L1.resize(P.nb);
    P.L0[0] = 0;
    P.L1[0] = 1;
    for (int b = 1; b < P.nb; ++b) {
        P.L0[b] = 1 + (b - 1) * Q2_BLOCK;
        P.L1[b] = std::min(n + 1, 1 + b * Q2_BLOCK);
    }
    P.panel_off.resize(P.nb);
    P.diag_off.resize(P.nb);
    size_t off = 0;
    auto align8 = [](size_t v) { return (v + 7) & ~size_t(7); };
    for (int b = 0; b < P.nb; ++b) {
        const long rows = P.N - q_begin(P.L1[b]);
        const long width = (b == 0) ? 1 : 2L * (P.L1[b] - P.L0[b]);
        off = align8(off);
        P.panel_off[b] = off;
        off += size_t(rows > 0 ? rows : 0) * size_t(width);
    }
    for (int b = 1; b < P.nb; ++b) {
        off = align8(off);
        P.diag_off[b] = off;
        const long m = P.L1[b] - P.L0[b];
        // Two rows per layer j, each of length 2*(j-L0+1).
        off += size_t(2 * m * (m + 1));
    }
    P.data = static_cast<double*>(aligned_malloc((off + 8) * sizeof(double)));
}

// Destination of element A[r][c] inside the packed layout (c within band).
inline double* slot(Problem& P, long r, long c) {
    const long n = P.n;
    const int j = int(r < n ? n - r : r - n);
    const long q = (r == n) ? 0 : (r < n ? 2L * j - 1 : 2L * j);
    if (c == n) {
        if (r == n) return &P.ann;
        return P.data + P.panel_off[0] + (q - 1);
    }
    const int l = int(c < n ? n - c : c - n);
    const int bl = block_of_layer(l);
    const int bj = block_of_layer(j);
    const int L0 = P.L0[bl], L1 = P.L1[bl];
    if (bl < bj) {
        const long width = 2L * (L1 - L0);
        const long prow = q - q_begin(L1);
        const long col = (c < n) ? c - (n - L1 + 1) : (L1 - L0) + (c - (n + L0));
        return P.data + P.panel_off[bl] + size_t(prow) * width + col;
    }
    // Diagonal block: rows of layer j have length 2*(j-L0+1).
    const long before = j - L0;  // layers of this block preceding j
    size_t off = P.diag_off[bl] + size_t(2 * before * (before + 1));
    const long len = j - L0 + 1;
    if (r > n) off += 2 * len;
    const long col = (c < n) ? c - (n - j) : len + (c - (n + L0));
    return P.data + off + col;
}

// Fast whole-file tokenizer.
struct Reader {
    char* buf = nullptr;
    size_t len = 0, pos = 0;

    bool load(const char* path) {
        FILE* f = std::fopen(path, "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz < 0) sz = 0;
        buf = static_cast<char*>(std::malloc(size_t(sz) + 1));
        if (!buf) die("out of memory");
        len = std::fread(buf, 1, size_t(sz), f);
        buf[len] = '\0';
        std::fclose(f);
        return true;
    }
    static bool is_sep(char ch) {
        return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == ',' || ch == ';' ||
               ch == '[' || ch == ']' || ch == '(' || ch == ')';
    }
    size_t count_tokens(size_t from) const {
        size_t cnt = 0;
        bool in = false;
        for (size_t i = from; i < len; ++i) {
            const bool sep = is_sep(buf[i]);
            if (!sep && !in) ++cnt;
            in = !sep;
        }
        return cnt;
    }
    bool next(double& v) {
        while (pos < len && is_sep(buf[pos])) ++pos;
        if (pos >= len) return false;
        char* end = nullptr;
        v = std::strtod(buf + pos, &end);
        if (end == buf + pos) die("malformed number in input");
        pos = size_t(end - buf);
        return true;
    }
};

void read_input(const char* path, Problem& P) {
    Reader rd;
    if (!rd.load(path)) die("cannot open input file");
    double v;
    if (!rd.next(v)) die("empty input");
    if (v < 0 || v != std::floor(v) || v > 2e9) die("invalid n");
    P.n = int(v);
    P.N = 2L * P.n + 1;
    const long N = P.N, n = P.n;
    const size_t band = size_t(2) * n * n + 4 * n + 1;
    const size_t tokens = rd.count_tokens(rd.pos);
    bool dense = false;
    if (tokens == band + size_t(N)) {
        dense = false;
    } else if (tokens == size_t(N) * size_t(N) + size_t(N)) {
        dense = true;  // tolerate a full matrix listing with explicit zeros
    } else if (tokens < band + size_t(N)) {
        die("input has too few numbers");
    }

    build_blocks(P);
    P.res = static_cast<double*>(aligned_malloc(size_t(N) * sizeof(double)));
    P.x = static_cast<double*>(aligned_malloc(size_t(N) * sizeof(double)));

    for (long r = 0; r < N; ++r) {
        const long lo = std::min(r, 2 * n - r), hi = std::max(r, 2 * n - r);
        for (long c = (dense ? 0 : lo); c <= (dense ? N - 1 : hi); ++c) {
            if (!rd.next(v)) die("input ended inside the matrix");
            if (c >= lo && c <= hi) *slot(P, r, c) = v;
        }
    }
    for (long r = 0; r < N; ++r) {
        if (!rd.next(v)) die("input ended inside y");
        const long j = r < n ? n - r : r - n;
        const long q = (r == n) ? 0 : (r < n ? 2 * j - 1 : 2 * j);
        P.res[q] = v;
    }
    std::free(rd.buf);
    std::memset(P.x, 0, size_t(N) * sizeof(double));
}

// Dot product with independent accumulators so the loop pipelines and
// vectorizes without relying on -ffast-math reassociation.
inline double dot(const double* __restrict a, const double* __restrict b, long len) {
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0;
    long i = 0;
    for (; i + 8 <= len; i += 8) {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
        s4 += a[i + 4] * b[i + 4];
        s5 += a[i + 5] * b[i + 5];
        s6 += a[i + 6] * b[i + 6];
        s7 += a[i + 7] * b[i + 7];
    }
    for (; i < len; ++i) s0 += a[i] * b[i];
    return ((s0 + s1) + (s2 + s3)) + ((s4 + s5) + (s6 + s7));
}

// Subtract the contribution of block b's unknowns from panel rows [p0, p1).
inline void panel_update(const Problem& P, int b, long p0, long p1) {
    const long qb = q_begin(P.L1[b]);
    const double* panel = P.data + P.panel_off[b];
    double* res = P.res + qb;
    if (b == 0) {
        const double xn = P.x[P.n];
        for (long p = p0; p < p1; ++p) res[p] -= panel[p] * xn;
        return;
    }
    const long m = P.L1[b] - P.L0[b];
    const long w = 2 * m;
    const double* xl = P.x + (P.n - P.L1[b] + 1);
    const double* xr = P.x + (P.n + P.L0[b]);
    const double* row = panel + size_t(p0) * w;
    for (long p = p0; p < p1; ++p, row += w) res[p] -= dot(row, xl, m) + dot(row + m, xr, m);
}

// Solve the 2x2 system [a b; c d][u; v] = [s; t] with partial pivoting.
inline void solve2(double a, double b, double c, double d, double s, double t, double& u,
                   double& v) {
    if (std::fabs(a) >= std::fabs(c)) {
        const double l = c / a;
        v = (t - l * s) / (d - l * b);
        u = (s - b * v) / a;
    } else {
        const double l = a / c;
        v = (s - l * t) / (b - l * d);
        u = (t - d * v) / c;
    }
}

// Solve the layers of diagonal block b (b >= 1) sequentially. All residuals of
// these rows already include the contributions of blocks 0..b-1.
void diag_solve(Problem& P, int b) {
    const long n = P.n;
    const int L0 = P.L0[b], L1 = P.L1[b];
    const double* d = P.data + P.diag_off[b];
    double* x = P.x;
    for (int j = L0; j < L1; ++j) {
        const long len = j - L0 + 1;  // entries per side
        const double* rl = d;
        const double* rr = d + 2 * len;
        d += 4 * len;
        // Known unknowns: left cols n-j+1..n-L0, right cols n+L0..n+j-1.
        double s = P.res[2L * j - 1];
        double t = P.res[2L * j];
        if (len > 1) {
            s -= dot(rl + 1, x + (n - j + 1), len - 1) + dot(rl + len, x + (n + L0), len - 1);
            t -= dot(rr + 1, x + (n - j + 1), len - 1) + dot(rr + len, x + (n + L0), len - 1);
        }
        double u, v;
        solve2(rl[0], rl[2 * len - 1], rr[0], rr[2 * len - 1], s, t, u, v);
        x[n - j] = u;
        x[n + j] = v;
    }
}

struct Shared {
    Problem* P = nullptr;
    int nthreads = 1;
    SpinBarrier barrier;
    PaddedCounter* next_row = nullptr;  // one dynamic-scheduling counter per step
};

struct ThreadArg {
    Shared* S;
    int tid;
};

void* worker(void* argp) {
    ThreadArg* arg = static_cast<ThreadArg*>(argp);
    Shared& S = *arg->S;
    Problem& P = *S.P;
    const int tid = arg->tid;
    int sense = 0;

    if (tid == 0) P.x[P.n] = P.res[0] / P.ann;
    S.barrier.wait(sense);

    for (int b = 0; b + 1 < P.nb; ++b) {
        const long rows = P.N - q_begin(P.L1[b]);
        const long la = 2L * (P.L1[b + 1] - P.L0[b + 1]);  // rows of block b+1
        if (tid == 0) {
            panel_update(P, b, 0, la);
            diag_solve(P, b + 1);
        }
        // Remaining rows are claimed in chunks; boundaries are multiples of 8
        // rows so neighbouring threads never write the same residual line.
        const long width = (b == 0) ? 1 : 2L * (P.L1[b] - P.L0[b]);
        const long rest = rows - la;
        if (rest > 0) {
            long chunk = rest / (4L * S.nthreads);
            const long min_chunk = std::max(8L, 8192L / width);
            if (chunk < min_chunk) chunk = min_chunk;
            chunk = (chunk + 7) & ~7L;
            std::atomic<long>& ctr = S.next_row[b].v;
            for (;;) {
                const long c = ctr.fetch_add(1, std::memory_order_relaxed);
                long p0 = la + c * chunk;
                if (p0 >= rows) break;
                long p1 = std::min(rows, p0 + chunk);
                panel_update(P, b, p0, p1);
            }
        }
        S.barrier.wait(sense);
    }
    return nullptr;
}

void write_output(const char* path, const Problem& P) {
    FILE* f = std::fopen(path, "w");
    if (!f) die("cannot open output file");
    static char iobuf[1 << 20];
    std::setvbuf(f, iobuf, _IOFBF, sizeof(iobuf));
    for (long i = 0; i < P.N; ++i) {
        if (i) std::fputc(' ', f);
        std::fprintf(f, "%.15g", P.x[i]);
    }
    std::fputc('\n', f);
    std::fclose(f);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s input_file output_file number_of_threads\n", argv[0]);
        return 1;
    }
    char* endp = nullptr;
    errno = 0;
    long nt = std::strtol(argv[3], &endp, 10);
    if (errno || *endp != '\0' || nt < 1) die("number_of_threads must be a positive integer");
    if (nt > 1024) nt = 1024;

    Problem P;
    read_input(argv[1], P);

    Shared S;
    S.P = &P;
    S.nthreads = int(nt);
    S.barrier.nthreads = int(nt);
    S.next_row = new PaddedCounter[size_t(P.nb)];
    const size_t nthreads = size_t(nt);
    std::vector<pthread_t> th(nthreads);
    std::vector<ThreadArg> args(nthreads);
    for (int t = 0; t < nt; ++t) args[size_t(t)] = {&S, t};

    const double t0 = now_sec();
    for (int t = 1; t < nt; ++t)
        if (pthread_create(&th[size_t(t)], nullptr, worker, &args[size_t(t)]) != 0)
            die("pthread_create failed");
    worker(&args[0]);
    for (int t = 1; t < nt; ++t) pthread_join(th[size_t(t)], nullptr);
    const double t1 = now_sec();

    std::fprintf(stderr, "time: %.6f s (n=%d, threads=%ld)\n", t1 - t0, P.n, nt);
    write_output(argv[2], P);
    delete[] S.next_row;
    std::free(P.data);
    std::free(P.res);
    std::free(P.x);
    return 0;
}
