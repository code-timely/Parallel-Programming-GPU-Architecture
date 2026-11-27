// CS433 Assignment 1, Question 1: exact coloring using POSIX pthreads.
// Standalone adaptation of the supplied q1_common.hpp + q1_parallel.cpp.
// Build: g++ -std=c++17 -O3 -Wall -Wextra -pedantic -pthread q1_parallel_pthread.cpp -o q1_pthread
// Run:   ./q1_pthread input.txt output.txt 4
// No extra header, config file, OpenMP runtime, or std::thread is required.
// Same algorithm: conflict graph, greedy DSATUR upper bound, clique lower bound,
// exact branch-and-bound, swap-remove uncolored pool, dynamic subtree donation.
// Only triangle edges conflict with one another; incident edges outside triangles
// are NOT required to have different colors by this assignment.
// Exact-search timing starts AFTER search-state arrays and queue storage are
// allocated/initialized. Reusable state slots avoid allocations during search.
// It includes useful state-copy work, pthread startup/join, and synchronization.
// Other phase timings are diagnostic wall times and include their allocations.

#include <pthread.h>
#include <time.h>
#include <atomic>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <exception>
#include <memory>
#include <stdexcept>

static double wallTime() {
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        throw std::runtime_error("clock_gettime failed");
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

// RAII only manages the lifetime of a POSIX mutex lock.
struct PthreadLock {
    pthread_mutex_t& mutex;
    explicit PthreadLock(pthread_mutex_t& m) : mutex(m) { pthread_mutex_lock(&mutex); }
    ~PthreadLock() { pthread_mutex_unlock(&mutex); }
    PthreadLock(const PthreadLock&) = delete;
    PthreadLock& operator=(const PthreadLock&) = delete;
};

#ifndef CS433_Q1_COMMON_HPP
#define CS433_Q1_COMMON_HPP

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <queue>
#include <sstream>
#include <string>
#include <utility>
#include <vector>



namespace q1 {

struct InputEdge {
    int u = -1;
    int v = -1;
};

struct GraphInput {
    int n = 0;
    std::vector<InputEdge> edges;
    std::vector<std::vector<std::pair<int, int>>> adj; // (neighbor, edge-id)
};

struct ConflictGraph {
    int nOriginal = 0;
    int mOriginal = 0;
    int N = 0;

    std::vector<InputEdge> edges;
    std::vector<std::vector<int>> adj;
    std::vector<int> degree;
    long long triangleCount = 0;
};

inline bool validSimpleGraph(const GraphInput& g, std::string& error) {
    if (g.n < 0) {
        error = "number of vertices is negative";
        return false;
    }
    for (const auto& e : g.edges) {
        if (e.u < 0 || e.v < 0 || e.u >= g.n || e.v >= g.n || e.u >= e.v) {
            error = "edge endpoint is invalid or violates u < v";
            return false;
        }
    }
    for (int v = 0; v < g.n; ++v) {
        for (const auto& [u, eid] : g.adj[v]) {
            if (u < 0 || u >= g.n || eid < 0 || eid >= static_cast<int>(g.edges.size())) {
                error = "invalid adjacency entry";
                return false;
            }
        }
    }
    return true;
}

// -----------------------------------------------------------------------------
// File input: exactly the assignment format.
// First line: n. Then exactly n adjacency-list lines, line k containing i > k.
// -----------------------------------------------------------------------------

inline bool readInputFile(const std::string& fileName, GraphInput& out) {
    std::ifstream in(fileName);
    if (!in) {
        std::cerr << "Error: cannot open input file: " << fileName << '\n';
        return false;
    }

    std::string line;
    if (!std::getline(in, line)) {
        std::cerr << "Error: input file is empty.\n";
        return false;
    }

    std::stringstream first(line);
    int n = -1;
    if (!(first >> n) || n < 0) {
        std::cerr << "Error: invalid vertex count.\n";
        return false;
    }

    out.n = n;
    out.edges.clear();
    out.adj.assign(n, {});

    for (int k = 0; k < n; ++k) {
        if (!std::getline(in, line)) {
            // Missing trailing lines represent empty adjacency lists.
            if (in.eof()) line.clear();
            else { std::cerr << "Error reading adjacency list.\n"; return false; }
        }

        std::stringstream ss(line);
        int i = -1;
        while (ss >> i) {
            if (i <= k || i >= n) {
                std::cerr << "Error: on vertex line " << k
                          << ", endpoint " << i << " is invalid; expected k < i < n.\n";
                return false;
            }
            if (std::any_of(out.adj[k].begin(), out.adj[k].end(),
                            [i](const auto& item) { return item.first == i; })) {
                std::cerr << "Error: duplicate edge.\n";
                return false;
            }
            const int eid = static_cast<int>(out.edges.size());
            out.edges.push_back({k, i});
            out.adj[k].push_back({i, eid});
            out.adj[i].push_back({k, eid});
        }
        if (!ss.eof()) {
            std::cerr << "Error: invalid adjacency-list token.\n";
            return false;
        }
    }

    std::string error;
    if (!validSimpleGraph(out, error)) {
        std::cerr << "Error: invalid graph: " << error << '\n';
        return false;
    }
    return true;
}

// -----------------------------------------------------------------------------
// Exact conflict-graph construction.
// -----------------------------------------------------------------------------

inline void addConflictEdge(ConflictGraph& cg, int a, int b) {
    cg.adj[a].push_back(b);
    cg.adj[b].push_back(a);
}

struct OrientedNeighbor {
    int v;
    int edgeId;
};

inline ConflictGraph buildConflictGraph(const GraphInput& in) {
    ConflictGraph cg;
    cg.nOriginal = in.n;
    cg.mOriginal = static_cast<int>(in.edges.size());
    cg.N = cg.nOriginal + cg.mOriginal;
    cg.edges = in.edges;
    cg.adj.assign(cg.N, {});
    cg.degree.assign(cg.N, 0);

    // Conditions (i) and (ii).
    for (int e = 0; e < cg.mOriginal; ++e) {
        const int u = cg.edges[static_cast<size_t>(e)].u;
        const int v = cg.edges[static_cast<size_t>(e)].v;
        const int enode = cg.nOriginal + e;
        addConflictEdge(cg, u, v);
        addConflictEdge(cg, u, enode);
        addConflictEdge(cg, v, enode);
    }

    // Degeneracy ordering for triangle enumeration.
    std::vector<int> deg(in.n, 0);
    for (int v = 0; v < in.n; ++v) deg[v] = static_cast<int>(in.adj[v].size());

    using HeapEntry = std::pair<int, int>;
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> pq;
    for (int v = 0; v < in.n; ++v) pq.emplace(deg[v], v);

    std::vector<char> removed(in.n, 0);
    std::vector<int> rank(in.n, -1);
    int pos = 0;
    while (!pq.empty()) {
        const auto [d, v] = pq.top();
        pq.pop();
        if (removed[v] || d != deg[v]) continue;
        removed[v] = 1;
        rank[v] = pos++;
        for (const auto& [u, eid] : in.adj[v]) {
            (void)eid;
            if (!removed[u]) {
                --deg[u];
                pq.emplace(deg[u], u);
            }
        }
    }

    std::vector<std::vector<OrientedNeighbor>> forward(in.n);
    for (int e = 0; e < cg.mOriginal; ++e) {
        const int u = cg.edges[static_cast<size_t>(e)].u;
        const int v = cg.edges[static_cast<size_t>(e)].v;
        if (rank[u] < rank[v]) forward[u].push_back({v, e});
        else forward[v].push_back({u, e});
    }

    auto byRank = [&rank](const OrientedNeighbor& a, const OrientedNeighbor& b) {
        return rank[a.v] < rank[b.v];
    };
    for (auto& list : forward) std::sort(list.begin(), list.end(), byRank);

    for (int u = 0; u < in.n; ++u) {
        const auto& A = forward[u];
        for (const OrientedNeighbor& uv : A) {
            const int v = uv.v;
            const int e_uv = uv.edgeId;
            const auto& B = forward[v];

            size_t i = static_cast<size_t>(std::lower_bound(
                A.begin(), A.end(), rank[v],
                [&rank](const OrientedNeighbor& x, int targetRank) {
                    return rank[x.v] < targetRank;
                }) - A.begin());
            size_t j = 0;

            while (i < A.size() && j < B.size()) {
                const int ra = rank[A[i].v];
                const int rb = rank[B[j].v];
                if (ra == rb) {
                    const int e_uw = A[i].edgeId;
                    const int e_vw = B[j].edgeId;
                    const int aNode = in.n + e_uv;
                    const int bNode = in.n + e_uw;
                    const int cNode = in.n + e_vw;

                    addConflictEdge(cg, aNode, bNode);
                    addConflictEdge(cg, aNode, cNode);
                    addConflictEdge(cg, bNode, cNode);
                    ++cg.triangleCount;
                    ++i;
                    ++j;
                } else if (ra < rb) {
                    ++i;
                } else {
                    ++j;
                }
            }
        }
    }

    for (int v = 0; v < cg.N; ++v) cg.degree[v] = static_cast<int>(cg.adj[v].size());
    return cg;
}

// -----------------------------------------------------------------------------
// Search state shared by both exact solvers.
// -----------------------------------------------------------------------------

struct SearchState {
    const ConflictGraph* g = nullptr;
    int K = 0;

    std::vector<int> color;
    std::vector<int> satDegree;
    std::vector<std::uint32_t> satCount;
    std::vector<int> classSize;

    int coloredCount = 0;
    int usedColors = 0;

    SearchState() = default;
    SearchState(const ConflictGraph& graph, int maxColors)
        : g(&graph), K(maxColors), color(graph.N, -1), satDegree(graph.N, 0),
          satCount(static_cast<size_t>(graph.N) * static_cast<size_t>(maxColors), 0),
          classSize(maxColors, 0), coloredCount(0), usedColors(0) {}

    inline void assignColor(int v, int c) {
        color[v] = c;
        ++coloredCount;
        ++classSize[c];
        if (c == usedColors) ++usedColors; // c can only be an existing color or the next new color.

        for (int u : g->adj[v]) {
            if (color[u] != -1) continue;
            std::uint32_t& cnt = satCount[static_cast<size_t>(u) * K + c];
            if (cnt == 0) ++satDegree[u];
            ++cnt;
        }
    }

    inline void undoColor(int v, int c) {
        for (int u : g->adj[v]) {
            if (color[u] != -1) continue;
            std::uint32_t& cnt = satCount[static_cast<size_t>(u) * K + c];
            --cnt;
            if (cnt == 0) --satDegree[u];
        }

        color[v] = -1;
        --coloredCount;
        --classSize[c];
        if (c == usedColors - 1 && classSize[c] == 0) --usedColors;
    }

    inline bool legal(int v, int c) const {
        return satCount[static_cast<size_t>(v) * K + c] == 0;
    }
};

inline int selectDSATURVertex(const ConflictGraph& g, const SearchState& st) {
    int chosen = -1;
    int bestSat = -1;
    int bestDegree = -1;
    for (int v = 0; v < g.N; ++v) {
        if (st.color[v] != -1) continue;
        const int sat = st.satDegree[v];
        const int d = g.degree[v];
        if (sat > bestSat || (sat == bestSat && d > bestDegree)) {
            bestSat = sat;
            bestDegree = d;
            chosen = v;
        }
    }
    return chosen;
}

// Greedy DSATUR upper bound. This routine uses sparse per-vertex lists rather
// than an N x N color-count matrix, because it is only an upper-bound pass.
inline int greedyDSATUR(const ConflictGraph& g, std::vector<int>& outColor) {
    const int N = g.N;
    std::vector<int> color(N, -1);
    std::vector<std::vector<int>> satColors(static_cast<size_t>(N));
    std::vector<int> satDegree(N, 0);
    int usedColors = 0;
    int colored = 0;

    auto choose = [&]() {
        int chosen = -1;
        int bestSat = -1;
        int bestDegree = -1;
        for (int v = 0; v < N; ++v) {
            if (color[v] != -1) continue;
            if (satDegree[v] > bestSat ||
                (satDegree[v] == bestSat && g.degree[v] > bestDegree)) {
                bestSat = satDegree[v];
                bestDegree = g.degree[v];
                chosen = v;
            }
        }
        return chosen;
    };

    while (colored < N) {
        const int v = choose();
        int c = 0;
        for (; c < usedColors; ++c) {
            if (std::find(satColors[v].begin(), satColors[v].end(), c) == satColors[v].end()) break;
        }
        if (c == usedColors) ++usedColors;

        color[v] = c;
        ++colored;
        for (int u : g.adj[v]) {
            if (color[u] != -1) continue;
            auto& list = satColors[u];
            if (std::find(list.begin(), list.end(), c) == list.end()) {
                list.push_back(c);
                ++satDegree[u];
            }
        }
    }

    outColor = std::move(color);
    return usedColors;
}

inline bool validateColoring(const ConflictGraph& g,
                             const std::vector<int>& color,
                             int minColors,
                             std::string& error) {
    if (static_cast<int>(color.size()) != g.N) {
        error = "assignment size does not match conflict graph size";
        return false;
    }
    if (minColors <= 0 && g.N > 0) {
        error = "positive-size graph has non-positive color count";
        return false;
    }

    int maxColor = -1;
    for (int c : color) {
        if (c < 0 || c >= minColors) {
            error = "color id is outside [0, minColors)";
            return false;
        }
        maxColor = std::max(maxColor, c);
    }
    if (g.N > 0 && maxColor + 1 != minColors) {
        error = "assignment does not use exactly the reported number of colors";
        return false;
    }

    for (int v = 0; v < g.N; ++v) {
        for (int u : g.adj[v]) {
            if (u > v && color[u] == color[v]) {
                error = "conflicting conflict-graph vertices have the same color";
                return false;
            }
        }
    }
    return true;
}

inline bool writeOutput(const std::string& fileName,
                        const ConflictGraph& g,
                        const std::vector<int>& assignment,
                        int minColors) {
    std::ofstream out(fileName);
    if (!out) {
        std::cerr << "Error: cannot open output file: " << fileName << '\n';
        return false;
    }

    for (int v = 0; v < g.nOriginal; ++v) {
        out << v << ", " << assignment[v] << '\n';
    }
    for (int e = 0; e < g.mOriginal; ++e) {
        const int u = g.edges[static_cast<size_t>(e)].u;
        const int v = g.edges[static_cast<size_t>(e)].v;
        out << "(" << u << ", " << v << "), " << assignment[g.nOriginal + e] << '\n';
    }
    out << minColors << '\n';
    return true;
}

inline bool parsePositiveInt(const char* s, int& value) {
    try {
        size_t pos = 0;
        const std::string str(s);
        const long long x = std::stoll(str, &pos);
        if (pos != str.size() || x <= 0 || x > std::numeric_limits<int>::max()) return false;
        value = static_cast<int>(x);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace q1

#endif

using namespace q1;

// -----------------------------------------------------------------------------
// Search state = SearchState (unchanged) + a pool of uncolored vertices.
// DSATUR selection then scans only uncolored vertices instead of all N.
// The pool is maintained with swap-remove; undo is O(1) because assignments are
// undone in strict LIFO order (see undo()).
// -----------------------------------------------------------------------------
struct WorkState {
    SearchState st;
    std::vector<int> pool;   // pool[0 .. poolCnt) are the uncolored vertices
    std::vector<int> pos;    // pos[v] = index of v in pool
    int poolCnt = 0;

    WorkState(const ConflictGraph& g, int K)
        : st(g, K), pool(g.N), pos(g.N), poolCnt(g.N) {
        std::iota(pool.begin(), pool.end(), 0);
        std::iota(pos.begin(), pos.end(), 0);
    }

    inline void assign(int v, int c) {
        st.assignColor(v, c);
        const int p = pos[v];
        const int last = pool[poolCnt - 1];
        pool[p] = last;
        pos[last] = p;
        pool[poolCnt - 1] = v;
        pos[v] = poolCnt - 1;
        --poolCnt;
    }

    inline void undo(int v, int c) {
        ++poolCnt;              // v sits at pool[poolCnt-1]; deeper removals are already undone
        st.undoColor(v, c);
    }
};

// Same rule as selectDSATURVertex (max saturation, then max degree, then lowest
// index), so the search tree is identical to the serial one.
static inline int selectVertex(const ConflictGraph& g, const WorkState& w) {
    int chosen = -1, bestSat = -1, bestDeg = -1;
    const int* sd = w.st.satDegree.data();
    const int* dg = g.degree.data();
    for (int i = 0; i < w.poolCnt; ++i) {
        const int v = w.pool[i];
        const int sat = sd[v];
        const int d = dg[v];
        if (sat > bestSat ||
            (sat == bestSat && (d > bestDeg || (d == bestDeg && v < chosen)))) {
            bestSat = sat;
            bestDeg = d;
            chosen = v;
        }
    }
    return chosen;
}

// -----------------------------------------------------------------------------
// Greedy clique = valid lower bound on the chromatic number.
// Robust to duplicate adjacency entries (each member counted once per neighbor).
// -----------------------------------------------------------------------------
static int greedyCliqueLowerBound(const ConflictGraph& g) {
    const int N = g.N;
    if (N == 0) return 0;

    std::vector<int> order(N);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (g.degree[a] != g.degree[b]) return g.degree[a] > g.degree[b];
        return a < b;
    });

    std::vector<int> cnt(N, 0), lastToken(N, -1), touched;
    int token = 0, best = 1;
    const int starts = std::min(N, 64);

    for (int si = 0; si < starts; ++si) {
        const int s = order[si];
        int size = 0;
        touched.clear();

        auto addMember = [&](int x) {
            ++token;
            ++size;
            for (int y : g.adj[x]) {
                if (lastToken[y] == token) continue;
                lastToken[y] = token;
                if (cnt[y] == 0) touched.push_back(y);
                ++cnt[y];
            }
        };

        addMember(s);
        std::vector<int> cand = g.adj[s];
        std::sort(cand.begin(), cand.end(), [&](int a, int b) {
            if (g.degree[a] != g.degree[b]) return g.degree[a] > g.degree[b];
            return a < b;
        });
        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
        for (int w : cand) {
            if (cnt[w] == size) addMember(w);   // adjacent to every current member
        }
        best = std::max(best, size);
        for (int y : touched) cnt[y] = 0;
    }
    return best;
}

class PthreadExactDSATUR {
public:
    PthreadExactDSATUR(const ConflictGraph& graph, int requestedThreads)
        : g(graph), threads(std::max(1, requestedThreads)) {}

    ~PthreadExactDSATUR() {
        pthread_cond_destroy(&workAvailable);
        pthread_mutex_destroy(&queueMutex);
        pthread_mutex_destroy(&bestMutex);
    }

    PthreadExactDSATUR(const PthreadExactDSATUR&) = delete;
    PthreadExactDSATUR& operator=(const PthreadExactDSATUR&) = delete;

    int solve(std::vector<int>& bestAssignment, double& exactSearchSeconds) {
        std::vector<int> greedyAssignment;
        const int upperBound = greedyDSATUR(g, greedyAssignment);

        bestColors.store(upperBound, std::memory_order_relaxed);
        bestAssignmentShared = std::move(greedyAssignment);

        exactSearchSeconds = 0.0;
        if (g.N == 0) {
            bestAssignment = bestAssignmentShared;
            return 0;
        }
        if (upperBound <= 1) {
            bestAssignment = bestAssignmentShared;
            return upperBound;
        }

        lowerBound = greedyCliqueLowerBound(g);
        if (lowerBound >= upperBound) {          // greedy is provably optimal
            bestAssignment = bestAssignmentShared;
            return upperBound;
        }

        WorkState root(g, upperBound);

        // Work donation: a thread hands a subtree to the task pool only when
        // fewer than spawnTarget tasks are waiting (i.e. some thread is starving).
        spawnTarget = 2ULL * static_cast<size_t>(threads);
        donationEnabled = threads > 1;

        // The calling thread is also a worker: at most 'threads' workers total.
        // Preallocate enough slots for queued jobs, running jobs, and donations.
        // Every vector in a slot has its final size/capacity before timing starts.
        const size_t slotCount = spawnTarget + static_cast<size_t>(threads) + 1;
        slots.reserve(slotCount);
        freeSlots.reserve(slotCount);
        jobs.reserve(spawnTarget);
        for (size_t i = 0; i < slotCount; ++i) {
            slots.emplace_back(new WorkState(root));
            freeSlots.push_back(slots.back().get());
        }
        jobs.push_back(freeSlots.back());
        freeSlots.pop_back();
        outstanding = 1;
        pendingTasks.store(1, std::memory_order_relaxed);
        std::vector<pthread_t> workers(static_cast<size_t>(threads - 1));
        size_t created = 0;
        const double t0 = wallTime();
        for (; created < workers.size(); ++created) {
            const int rc = pthread_create(&workers[created], nullptr, workerEntry, this);
            if (rc != 0) {
                std::cerr << "Warning: pthread_create: " << std::strerror(rc)
                          << "; continuing with " << created + 1 << " workers.\n";
                break;
            }
        }
        workerLoop();
        for (size_t i = 0; i < created; ++i) {
            const int rc = pthread_join(workers[i], nullptr);
            if (rc != 0) {
                std::cerr << "pthread_join failed: " << std::strerror(rc) << '\n';
                std::abort(); // Never destroy shared state while a worker might use it.
            }
        }
        exactSearchSeconds = wallTime() - t0;
        if (workerError) std::rethrow_exception(workerError);
        bestAssignment = bestAssignmentShared;
        return bestColors.load(std::memory_order_relaxed);
    }

private:
    const ConflictGraph& g;
    int threads;
    int lowerBound = 1;
    size_t spawnTarget = 2;
    bool donationEnabled = false;
    static constexpr int MIN_REMAINING_TO_DONATE = 8;

    std::atomic<int> bestColors{0};
    std::atomic<size_t> pendingTasks{0};
    pthread_mutex_t queueMutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_t bestMutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t workAvailable = PTHREAD_COND_INITIALIZER;
    std::vector<std::unique_ptr<WorkState>> slots; // Own all reusable states.
    std::vector<WorkState*> freeSlots; // Both pointer stacks use queueMutex.
    std::vector<WorkState*> jobs;
    size_t outstanding = 0; // queued + executing jobs; protected by queueMutex
    bool failed = false;
    std::exception_ptr workerError;

    static void* workerEntry(void* arg) {
        static_cast<PthreadExactDSATUR*>(arg)->workerLoop();
        return nullptr;
    }

    void workerLoop() noexcept {
        try {
            for (;;) {
                WorkState* job = nullptr;
                {
                    PthreadLock lock(queueMutex);
                    // An empty queue is not completion: another worker may donate.
                    while (jobs.empty() && outstanding != 0 && !failed)
                        pthread_cond_wait(&workAvailable, &queueMutex);
                    if (failed || outstanding == 0) return;
                    job = jobs.back();
                    jobs.pop_back();
                    pendingTasks.store(jobs.size(), std::memory_order_relaxed);
                }
                dfs(*job); // Each job owns a private mutable search state.
                {
                    PthreadLock lock(queueMutex);
                    freeSlots.push_back(job);
                    --outstanding;
                    if (outstanding == 0) pthread_cond_broadcast(&workAvailable);
                }
            }
        } catch (...) {
            PthreadLock lock(queueMutex);
            if (!failed) workerError = std::current_exception();
            failed = true;
            // Stop other searches, then wake all sleeping workers.
            bestColors.store(lowerBound, std::memory_order_relaxed);
            pthread_cond_broadcast(&workAvailable);
        }
    }

    bool donate(const WorkState& w) {
        WorkState* child;
        {
            PthreadLock lock(queueMutex);
            if (failed || jobs.size() >= spawnTarget || freeSlots.empty()) return false;
            child = freeSlots.back();
            freeSlots.pop_back();
        }
        // Private slot; equal-sized vectors reuse their existing allocations.
        *child = w;
        PthreadLock lock(queueMutex);
        if (failed || jobs.size() >= spawnTarget) {
            freeSlots.push_back(child);
            return false;
        }
        jobs.push_back(child);
        ++outstanding;
        pendingTasks.store(jobs.size(), std::memory_order_relaxed);
        pthread_cond_signal(&workAvailable);
        return true;
    }

    std::vector<int> bestAssignmentShared;

    inline int currentBest() const { return bestColors.load(std::memory_order_relaxed); }

    void maybeUpdateBest(const SearchState& st) {
        const int current = st.usedColors;
        if (current >= currentBest()) return;

        {
            PthreadLock lock(bestMutex);
            if (current < bestColors.load(std::memory_order_relaxed)) {
                bestAssignmentShared = st.color;
                bestColors.store(current, std::memory_order_relaxed);
            }
        }
    }

    inline bool shouldDonate(const WorkState& w) const {
        return donationEnabled &&
               pendingTasks.load(std::memory_order_relaxed) < spawnTarget &&
               w.poolCnt >= MIN_REMAINING_TO_DONATE;
    }

    // Assign (v,c), then either explore the child inline or donate a copy of the
    // state to the task pool, then undo. Both paths cover the identical subtree.
    inline void descend(WorkState& w, int v, int c) {
        w.assign(v, c);
        if (!shouldDonate(w) || !donate(w)) dfs(w);
        w.undo(v, c);
    }

    void dfs(WorkState& w) {
        const int best = currentBest();
        if (w.st.usedColors >= best || best <= lowerBound) return;

        if (w.st.coloredCount == g.N) {
            maybeUpdateBest(w.st);
            return;
        }

        const int v = selectVertex(g, w);
        const int currentUsed = w.st.usedColors;

        for (int c = 0; c < currentUsed; ++c) {
            if (!w.st.legal(v, c)) continue;
            const int b = currentBest();
            if (currentUsed >= b || b <= lowerBound) break;
            descend(w, v, c);
        }

        const int b = currentBest();
        if (currentUsed + 1 < b && b > lowerBound) {
            descend(w, v, currentUsed);
        }
    }
};

static int run(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: " << argv[0]
                  << " <input-file> <output-file> <num-threads>\n";
        return 1;
    }

    const std::string inputFile = argv[1];
    const std::string outputFile = argv[2];

    int threads = 0;
    if (!parsePositiveInt(argv[3], threads)) {
        std::cerr << "Error: number of threads must be a positive integer.\n";
        return 1;
    }

    GraphInput input;
    const double initStart = wallTime();
    if (!readInputFile(inputFile, input)) return 1;
    const double initSeconds = wallTime() - initStart;

    const double cgStart = wallTime();
    const ConflictGraph conflictGraph = buildConflictGraph(input);
    const double conflictSeconds = wallTime() - cgStart;

    const double solveStart = wallTime();
    PthreadExactDSATUR solver(conflictGraph, threads);
    std::vector<int> assignment;
    double exactSearchSeconds = 0.0;
    const int minColors = solver.solve(assignment, exactSearchSeconds);
    const double solveSeconds = wallTime() - solveStart;

    std::string validationError;
    if (!validateColoring(conflictGraph, assignment, minColors, validationError)) {
        std::cerr << "Internal correctness check failed: " << validationError << '\n';
        return 2;
    }

    if (!writeOutput(outputFile, conflictGraph, assignment, minColors)) return 1;

    std::cerr << "\n=== Timing (seconds) ===\n";
    std::cerr << "initialization             " << initSeconds << '\n';
    std::cerr << "conflict_graph_formation   " << conflictSeconds << '\n';
    std::cerr << "solve_total                " << solveSeconds << '\n';
    std::cerr << "exact_branch_and_bound   " << exactSearchSeconds << '\n';
    std::cerr << "=========================\n";
    std::cerr << "Threads: " << threads << '\n';
    std::cerr << "Original graph: n=" << conflictGraph.nOriginal
              << ", m=" << conflictGraph.mOriginal
              << ", triangles=" << conflictGraph.triangleCount << '\n';
    std::cerr << "Conflict graph: N=" << conflictGraph.N
              << ", answer=" << minColors << '\n';
    return 0;
}

int main(int argc, char** argv) {
    try { return run(argc, argv); }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
