// Benchmark/bench.cpp
//
// Latency and throughput harness for the limit order book.
//
// How it differs from the timing loop in Process_Orders/OrderPipeline.cpp:
//   * The request file is parsed up front into a flat array, so the timed
//     region contains only Book operations: no istringstream parsing and no
//     CSV writes inside the loop.
//   * Per-request latency is read from the CPU timestamp counter (serialised
//     rdtsc / rdtscp) and calibrated against steady_clock. On Windows
//     steady_clock ticks every 100 ns, which is too coarse for operations that
//     take a few hundred ns. The median cost of an empty pair of timer reads is
//     measured at start-up and subtracted from every sample.
//   * Throughput comes from a separate pass over the same stream with no
//     per-request timing, because the fenced timer reads slow the loop down.
//   * Results are reported as mean / p50 / p90 / p95 / p99 / p99.9 / max over
//     several runs, plus a per-request-type breakdown. The "median run" line is
//     the run with the median wall time.
//   * --pin <core> pins the thread to one core and raises process priority so
//     scheduler noise stays out of the numbers as far as possible.
//   * The book is reserve()d before priming (--reserve-orders/--reserve-levels)
//     and its storage sizes are compared before and after the timed loop. If a
//     map rehashed or a pool grew inside the loop, the run is flagged, because
//     that one-off pause would otherwise be reported as an ordinary latency.
//
// The harness also builds against upstream's Book, which has neither
// reserve() nor capacity(); both steps are then skipped.
//
// Usage (from the repository root):
//   lob_bench [--initial Generate_Orders/initialOrders.txt]
//             [--orders  Generate_Orders/orders.txt]
//             [--runs 5] [--pin 3] [--label name] [--csv out.csv]
//             [--reserve-orders 32768] [--reserve-levels 512]

#include "Limit_Order_Book/Book.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace {

enum class Op : uint8_t {
    Market,
    AddLimit,
    CancelLimit,
    ModifyLimit,
    AddStop,
    CancelStop,
    ModifyStop,
    AddStopLimit,
    CancelStopLimit,
    ModifyStopLimit,
    Count
};

const char* const kOpNames[] = {
    "Market", "AddLimit", "CancelLimit", "ModifyLimit", "AddStop",
    "CancelStop", "ModifyStop", "AddStopLimit", "CancelStopLimit", "ModifyStopLimit",
};

// Integer fields each request type carries, in the order OrderPipeline reads them.
const int kFieldCount[] = {3, 4, 1, 3, 4, 1, 3, 5, 1, 4};

struct Req {
    Op op;
    bool buy;
    int id;
    int shares;
    int limit;
    int stop;
};

bool parseOp(std::string_view s, Op& op) {
    if (s == "Market") op = Op::Market;
    else if (s == "AddLimit" || s == "AddMarketLimit") op = Op::AddLimit;
    else if (s == "CancelLimit") op = Op::CancelLimit;
    else if (s == "ModifyLimit") op = Op::ModifyLimit;
    else if (s == "AddStop") op = Op::AddStop;
    else if (s == "CancelStop") op = Op::CancelStop;
    else if (s == "ModifyStop") op = Op::ModifyStop;
    else if (s == "AddStopLimit") op = Op::AddStopLimit;
    else if (s == "CancelStopLimit") op = Op::CancelStopLimit;
    else if (s == "ModifyStopLimit") op = Op::ModifyStopLimit;
    else return false;
    return true;
}

// Parses "<Type> <int> <int> ..." lines. Field order matches OrderPipeline.
std::vector<Req> parseFile(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        std::cerr << "cannot open " << path << "\n";
        std::exit(1);
    }
    std::vector<Req> out;
    out.reserve(1u << 20);
    std::string line;
    size_t lineNo = 0;
    size_t malformed = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        int f[5] = {};
        const char* p = line.c_str();
        while (*p == ' ') ++p;
        const char* q = p;
        while (*q && *q != ' ') ++q;
        Op op;
        if (!parseOp(std::string_view(p, static_cast<size_t>(q - p)), op)) continue;
        int n = 0;
        while (n < 5) {
            char* end = nullptr;
            long v = std::strtol(q, &end, 10);
            if (end == q) break;
            f[n++] = static_cast<int>(v);
            q = end;
        }
        if (n < kFieldCount[static_cast<size_t>(op)]) {
            if (++malformed <= 5) std::fprintf(stderr, "%s:%zu: too few fields, skipped\n", path.c_str(), lineNo);
            continue;
        }
        Req r{op, false, 0, 0, 0, 0};
        switch (op) {
            case Op::Market:          r.id = f[0]; r.buy = f[1] != 0; r.shares = f[2]; break;
            case Op::AddLimit:        r.id = f[0]; r.buy = f[1] != 0; r.shares = f[2]; r.limit = f[3]; break;
            case Op::CancelLimit:
            case Op::CancelStop:
            case Op::CancelStopLimit: r.id = f[0]; break;
            case Op::ModifyLimit:     r.id = f[0]; r.shares = f[1]; r.limit = f[2]; break;
            case Op::AddStop:         r.id = f[0]; r.buy = f[1] != 0; r.shares = f[2]; r.stop = f[3]; break;
            case Op::ModifyStop:      r.id = f[0]; r.shares = f[1]; r.stop = f[2]; break;
            case Op::AddStopLimit:    r.id = f[0]; r.buy = f[1] != 0; r.shares = f[2]; r.limit = f[3]; r.stop = f[4]; break;
            case Op::ModifyStopLimit: r.id = f[0]; r.shares = f[1]; r.limit = f[2]; r.stop = f[3]; break;
            default: break;
        }
        out.push_back(r);
    }
    if (malformed > 0) std::fprintf(stderr, "%s: %zu malformed lines skipped\n", path.c_str(), malformed);
    return out;
}

inline void apply(Book& b, const Req& r) {
    switch (r.op) {
        case Op::Market:          b.marketOrder(r.id, r.buy, r.shares); break;
        case Op::AddLimit:        b.addLimitOrder(r.id, r.buy, r.shares, r.limit); break;
        case Op::CancelLimit:     b.cancelLimitOrder(r.id); break;
        case Op::ModifyLimit:     b.modifyLimitOrder(r.id, r.shares, r.limit); break;
        case Op::AddStop:         b.addStopOrder(r.id, r.buy, r.shares, r.stop); break;
        case Op::CancelStop:      b.cancelStopOrder(r.id); break;
        case Op::ModifyStop:      b.modifyStopOrder(r.id, r.shares, r.stop); break;
        case Op::AddStopLimit:    b.addStopLimitOrder(r.id, r.buy, r.shares, r.limit, r.stop); break;
        case Op::CancelStopLimit: b.cancelStopLimitOrder(r.id); break;
        case Op::ModifyStopLimit: b.modifyStopLimitOrder(r.id, r.shares, r.limit, r.stop); break;
        default: break;
    }
}

// Book::reserve() and Book::capacity() exist in this fork only. Templates keep
// the harness compiling against upstream's Book for the baseline numbers.
template <typename B>
concept HasReserve = requires(B& b, size_t n) { b.reserve(n, n); };

template <typename B>
concept HasCapacity = requires(const B& b) { b.capacity(); };

template <typename B>
void reserveIfSupported(B& book, size_t orders, size_t levels) {
    if constexpr (HasReserve<B>) book.reserve(orders, levels);
}

template <typename B>
auto capacityIfSupported(const B& book) {
    if constexpr (HasCapacity<B>) {
        return book.capacity();
    } else {
        return 0;
    }
}

// Serialised timestamp reads. Without the fences the CPU may start the timed
// call before the first read retires, or retire the second read before the
// call has finished, so samples of a few tens of ns would be partly fiction.
// lfence + rdtsc + lfence opens the window; rdtscp waits for every earlier
// instruction, and the trailing lfence stops later ones from starting early.
inline uint64_t tscBegin() {
    _mm_lfence();
    const uint64_t t = __rdtsc();
    _mm_lfence();
    return t;
}

inline uint64_t tscEnd() {
    unsigned int aux;
    const uint64_t t = __rdtscp(&aux);
    _mm_lfence();
    return t;
}

// Median ticks of an empty tscBegin()/tscEnd() pair: the floor under every sample.
uint64_t measureTimerOverheadTicks(size_t samples = 1000000) {
    std::vector<uint64_t> d(samples);
    for (uint64_t& x : d) {
        const uint64_t a = tscBegin();
        const uint64_t b = tscEnd();
        x = b - a;
    }
    std::nth_element(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(d.size() / 2), d.end());
    return d[d.size() / 2];
}

// TSC ticks per nanosecond, measured against steady_clock over `ms` milliseconds.
double calibrateTscPerNs(int ms = 300) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    const uint64_t c0 = tscBegin();
    while (std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count() < ms) {
    }
    const uint64_t c1 = tscEnd();
    const auto t1 = clock::now();
    const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return static_cast<double>(c1 - c0) / ns;
}

// Pins the calling thread to one core and raises process priority so the OS
// scheduler interferes as little as possible. Best effort: failures are
// reported and otherwise ignored.
void pinToCore(int core) {
#if defined(_WIN32)
    if (!SetThreadAffinityMask(GetCurrentThread(), static_cast<DWORD_PTR>(1) << core)) {
        std::fprintf(stderr, "warning: SetThreadAffinityMask(core %d) failed\n", core);
    }
    if (!SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS)) {
        std::fprintf(stderr, "warning: SetPriorityClass failed\n");
    }
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) {
        std::fprintf(stderr, "warning: sched_setaffinity(core %d) failed\n", core);
    }
#else
    (void)core;
    std::fprintf(stderr, "warning: --pin is not supported on this platform\n");
#endif
}

struct Summary {
    size_t count = 0;
    double wallMs = 0.0;
    double meanNs = 0.0;
    uint32_t p50 = 0, p90 = 0, p95 = 0, p99 = 0, p999 = 0, max = 0;
    double ordersPerSec() const { return wallMs > 0.0 ? count / (wallMs / 1000.0) : 0.0; }
};

uint32_t pct(const std::vector<uint32_t>& sorted, double p) {
    if (sorted.empty()) return 0;
    const size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1) + 0.5);
    return sorted[std::min(idx, sorted.size() - 1)];
}

// Sorts `lat` in place.
Summary summarize(std::vector<uint32_t>& lat, double wallMs) {
    Summary s;
    s.count = lat.size();
    s.wallMs = wallMs;
    if (lat.empty()) return s;
    s.meanNs = std::accumulate(lat.begin(), lat.end(), 0.0) / static_cast<double>(lat.size());
    std::sort(lat.begin(), lat.end());
    s.p50 = pct(lat, 0.50);
    s.p90 = pct(lat, 0.90);
    s.p95 = pct(lat, 0.95);
    s.p99 = pct(lat, 0.99);
    s.p999 = pct(lat, 0.999);
    s.max = lat.back();
    return s;
}

void printRunHeader() {
    std::printf("| %-12s | %9s | %9s | %11s | %8s | %6s | %6s | %6s | %6s | %7s | %9s |\n",
                "run", "orders", "wall ms", "orders/s", "mean ns", "p50", "p90", "p95", "p99", "p99.9", "max");
    std::printf("|--------------|-----------|-----------|-------------|----------|--------|--------|--------|--------|---------|-----------|\n");
}

void printRunRow(const char* label, const Summary& s) {
    std::printf("| %-12s | %9zu | %9.1f | %11.0f | %8.1f | %6u | %6u | %6u | %6u | %7u | %9u |\n",
                label, s.count, s.wallMs, s.ordersPerSec(), s.meanNs, s.p50, s.p90, s.p95, s.p99, s.p999, s.max);
}

void printOpHeader() {
    std::printf("| %-16s | %9s | %8s | %6s | %6s | %6s | %7s | %9s |\n",
                "request type", "count", "mean ns", "p50", "p90", "p99", "p99.9", "max");
    std::printf("|------------------|-----------|----------|--------|--------|--------|---------|-----------|\n");
}

void printOpRow(const char* label, const Summary& s) {
    std::printf("| %-16s | %9zu | %8.1f | %6u | %6u | %6u | %7u | %9u |\n",
                label, s.count, s.meanNs, s.p50, s.p90, s.p99, s.p999, s.max);
}

}  // namespace

int main(int argc, char** argv) {
    std::string initialPath = "Generate_Orders/initialOrders.txt";
    std::string ordersPath = "Generate_Orders/orders.txt";
    std::string csvPath;
    std::string label;
    int runs = 5;
    int pinCore = -1;
    // Peak live orders in the seed-42 stream is 21,144; peak levels per map
    // are 186 buy, 186 sell and 264 stop. 32,768 orders is the size the order
    // map used to reach anyway, by rehashing once inside the timed loop.
    size_t reserveOrders = 32768;
    size_t reserveLevels = 512;

    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--initial" && i + 1 < argc) initialPath = argv[++i];
        else if (a == "--orders" && i + 1 < argc) ordersPath = argv[++i];
        else if (a == "--csv" && i + 1 < argc) csvPath = argv[++i];
        else if (a == "--label" && i + 1 < argc) label = argv[++i];
        else if (a == "--runs" && i + 1 < argc) runs = std::atoi(argv[++i]);
        else if (a == "--pin" && i + 1 < argc) pinCore = std::atoi(argv[++i]);
        else if (a == "--reserve-orders" && i + 1 < argc) reserveOrders = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--reserve-levels" && i + 1 < argc) reserveLevels = std::strtoull(argv[++i], nullptr, 10);
        else {
            std::fprintf(stderr,
                         "usage: %s [--initial file] [--orders file] [--runs n] [--pin core] [--label name] [--csv file]\n"
                         "          [--reserve-orders n] [--reserve-levels n]\n",
                         argv[0]);
            return 2;
        }
    }
    if (runs < 1) runs = 1;
    if (pinCore >= 0) pinToCore(pinCore);

    const std::vector<Req> initial = parseFile(initialPath);
    const std::vector<Req> reqs = parseFile(ordersPath);
    if (!label.empty()) std::printf("label: %s\n", label.c_str());
    std::printf("initial orders: %zu | benchmark requests: %zu | runs: %d | pinned core: %d\n",
                initial.size(), reqs.size(), runs, pinCore);
    if constexpr (HasReserve<Book>) {
        std::printf("reserved before priming: %zu orders, %zu levels per map\n", reserveOrders, reserveLevels);
    } else {
        std::printf("reserved before priming: no (this Book has no reserve())\n");
    }

    const double tscPerNs = calibrateTscPerNs();
    const uint64_t overheadTicks = measureTimerOverheadTicks();
    const double overheadNs = static_cast<double>(overheadTicks) / tscPerNs;
    std::printf("tsc calibration: %.4f ticks/ns | timer overhead: %.1f ns (median, subtracted from every sample)\n",
                tscPerNs, overheadNs);
    std::printf("orders/s is from an untimed pass; latencies are from a separate timed pass over the same stream\n\n");

    std::vector<uint32_t> lat(reqs.size());
    std::vector<Summary> perRun;
    std::vector<std::vector<uint32_t>> perOp(static_cast<size_t>(Op::Count));
    int runsWithGrowth = 0;

    printRunHeader();
    for (int run = 0; run < runs; ++run) {
        // Throughput pass: no per-request timing.
        double wallMs = 0.0;
        {
            Book book;
            reserveIfSupported(book, reserveOrders, reserveLevels);
            for (const Req& r : initial) apply(book, r);
            const auto w0 = std::chrono::steady_clock::now();
            for (const Req& r : reqs) apply(book, r);
            const auto w1 = std::chrono::steady_clock::now();
            wallMs = std::chrono::duration<double, std::milli>(w1 - w0).count();
        }

        // Latency pass.
        Book book;
        reserveIfSupported(book, reserveOrders, reserveLevels);
        for (const Req& r : initial) apply(book, r);

        const auto capacityBefore = capacityIfSupported(book);
        for (size_t i = 0; i < reqs.size(); ++i) {
            const uint64_t c0 = tscBegin();
            apply(book, reqs[i]);
            const uint64_t c1 = tscEnd();
            const uint64_t ticks = c1 - c0;
            lat[i] = ticks > overheadTicks
                         ? static_cast<uint32_t>(static_cast<double>(ticks - overheadTicks) / tscPerNs)
                         : 0u;
        }
        if (!(capacityIfSupported(book) == capacityBefore)) {
            ++runsWithGrowth;
            std::fprintf(stderr,
                         "warning: run %d: the book's storage grew inside the timed loop; its rehash or chunk\n"
                         "         allocation is included in the latencies. Raise --reserve-orders/--reserve-levels.\n",
                         run + 1);
        }

        // Per-type breakdown is kept from the final run.
        if (run == runs - 1) {
            for (auto& v : perOp) v.clear();
            for (size_t i = 0; i < reqs.size(); ++i) perOp[static_cast<size_t>(reqs[i].op)].push_back(lat[i]);
        }

        const Summary s = summarize(lat, wallMs);
        perRun.push_back(s);
        char rowLabel[32];
        std::snprintf(rowLabel, sizeof rowLabel, "run %d", run + 1);
        printRunRow(rowLabel, s);
        std::fflush(stdout);
    }

    std::vector<Summary> byWall = perRun;
    std::sort(byWall.begin(), byWall.end(), [](const Summary& a, const Summary& b) { return a.wallMs < b.wallMs; });
    const Summary& median = byWall[byWall.size() / 2];
    printRunRow("median run", median);
    if (runsWithGrowth > 0) {
        std::printf("\nWARNING: storage grew inside the timed loop in %d of %d runs (see stderr).\n", runsWithGrowth,
                    runs);
    }

    std::printf("\nPer request type (final run):\n");
    printOpHeader();
    for (size_t k = 0; k < perOp.size(); ++k) {
        if (perOp[k].empty()) continue;
        const Summary s = summarize(perOp[k], 0.0);
        printOpRow(kOpNames[k], s);
    }

    if (!csvPath.empty()) {
        std::ofstream csv(csvPath);
        csv << "label,run,orders,wall_ms,orders_per_sec,mean_ns,p50,p90,p95,p99,p999,max,timer_overhead_ns\n";
        for (size_t i = 0; i < perRun.size(); ++i) {
            const Summary& s = perRun[i];
            csv << label << ',' << (i + 1) << ',' << s.count << ',' << s.wallMs << ',' << s.ordersPerSec() << ','
                << s.meanNs << ',' << s.p50 << ',' << s.p90 << ',' << s.p95 << ',' << s.p99 << ',' << s.p999 << ','
                << s.max << ',' << overheadNs << '\n';
        }
        std::printf("\nwrote %s\n", csvPath.c_str());
    }
    return 0;
}
