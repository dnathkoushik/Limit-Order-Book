// Benchmark/Requests.hpp
//
// The request-file format shared by lob_bench and the differential replay
// test: one "<Type> <int> <int> ..." line per request, with fields in the
// order Process_Orders/OrderPipeline.cpp reads them. The file is parsed into
// a flat array up front, so replaying it involves no text handling.
//
// Only Book's public API is used, so this header compiles against upstream's
// Book as well as this fork's (the include path decides which).

#ifndef LOB_REQUESTS_HPP
#define LOB_REQUESTS_HPP

#include "Limit_Order_Book/Book.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace lob_requests {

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

inline bool parseOp(std::string_view s, Op& op) {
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
inline std::vector<Req> parseFile(const std::string& path) {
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

}  // namespace lob_requests

#endif
