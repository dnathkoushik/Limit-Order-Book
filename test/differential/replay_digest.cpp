// test/differential/replay_digest.cpp
//
// Replays a request stream through Book and writes a digest of the book's
// observable state. CMake builds this file twice: once against this fork's
// Book and once against upstream's sources at a pinned commit (the include
// path decides which Book.hpp is found). compare.cmake runs both on the same
// stream and fails at the first checkpoint where the digests differ.
//
// What is compared:
//   * after every request: a rolling hash of the request index, the four book
//     edges (best bid, best ask, best stop on each side: price, volume, order
//     count), the counters the book exposes, and the order the request names
//     (shares, limit, parent level), or its absence;
//   * every --every requests, and at the end: each of the four AVL trees in
//     order and pre-order (so tree shape, not just contents, must match), and
//     for every level its size, total volume and head order;
//   * at the end: every order id that appeared in the stream, looked up in the
//     order map.
//
// Only Book's public API is used, and upstream's Book prints to std::cout when
// a lookup misses, so std::cout is switched off.
//
// Usage: replay_digest --initial file --orders file --out file [--every n]

#include "Benchmark/Requests.hpp"
#include "Limit_Order_Book/Book.hpp"
#include "Limit_Order_Book/Limit.hpp"
#include "Limit_Order_Book/Order.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace lob_requests;

// FNV-1a over 64-bit words.
struct Digest {
    uint64_t h = 1469598103934665603ull;
    void add(int64_t v) {
        uint64_t x = static_cast<uint64_t>(v);
        for (int i = 0; i < 8; ++i) {
            h ^= x & 0xff;
            h *= 1099511628211ull;
            x >>= 8;
        }
    }
};

void addLevel(Digest& d, const Limit* level) {
    if (level == nullptr) {
        d.add(-1);
        return;
    }
    d.add(level->getLimitPrice());
    d.add(level->getTotalVolume());
    d.add(level->getSize());
}

void addOrder(Digest& d, const Order* order) {
    if (order == nullptr) {
        d.add(-2);
        return;
    }
    d.add(order->getShares());
    d.add(order->getLimit());
    d.add(order->getBuyOrSell());
    const Limit* parent = order->getParentLimit();
    d.add(parent ? parent->getLimitPrice() : -3);
}

void addEdges(Digest& d, const Book& b) {
    addLevel(d, b.getHighestBuy());
    addLevel(d, b.getLowestSell());
    addLevel(d, b.getLowestStopBuy());
    addLevel(d, b.getHighestStopSell());
    d.add(b.executedOrdersCount);
    d.add(b.AVLTreeBalanceCount);
}

// Both traversals of one tree, then size / volume / head order of each level.
void addTree(Digest& d, const Book& b, Limit* root, bool stopBook, bool side) {
    const std::vector<int> in = b.inOrderTreeTraversal(root);
    const std::vector<int> pre = b.preOrderTreeTraversal(root);
    d.add(static_cast<int64_t>(in.size()));
    for (int p : in) d.add(p);
    for (int p : pre) d.add(p);
    for (int p : in) {
        const Limit* level = stopBook ? b.searchStopMap(p) : b.searchLimitMaps(p, side);
        addLevel(d, level);
        const Order* head = level ? level->getHeadOrder() : nullptr;
        d.add(head ? head->getOrderId() : -4);
        addOrder(d, head);
    }
}

uint64_t snapshot(const Book& b) {
    Digest d;
    addTree(d, b, b.getBuyTree(), false, true);
    addTree(d, b, b.getSellTree(), false, false);
    addTree(d, b, b.getStopBuyTree(), true, true);
    addTree(d, b, b.getStopSellTree(), true, false);
    return d.h;
}

}  // namespace

int main(int argc, char** argv) {
    std::string initialPath, ordersPath, outPath;
    size_t every = 10000;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--initial" && i + 1 < argc) initialPath = argv[++i];
        else if (a == "--orders" && i + 1 < argc) ordersPath = argv[++i];
        else if (a == "--out" && i + 1 < argc) outPath = argv[++i];
        else if (a == "--every" && i + 1 < argc) every = std::strtoull(argv[++i], nullptr, 10);
        else {
            std::fprintf(stderr, "usage: %s --initial file --orders file --out file [--every n]\n", argv[0]);
            return 2;
        }
    }
    if (initialPath.empty() || ordersPath.empty() || outPath.empty() || every == 0) {
        std::fprintf(stderr, "--initial, --orders and --out are required, and --every must be positive\n");
        return 2;
    }

    const std::vector<Req> initial = parseFile(initialPath);
    const std::vector<Req> reqs = parseFile(ordersPath);
    std::ofstream out(outPath);
    if (!out) {
        std::fprintf(stderr, "cannot write %s\n", outPath.c_str());
        return 1;
    }

    std::cout.setstate(std::ios_base::badbit);

    Book book;
    std::vector<int> ids;
    ids.reserve(initial.size() + reqs.size());
    for (const Req& r : initial) {
        apply(book, r);
        ids.push_back(r.id);
    }
    out << "primed " << initial.size() << " snapshot " << snapshot(book) << '\n';

    Digest rolling;
    for (size_t i = 0; i < reqs.size(); ++i) {
        const Req& r = reqs[i];
        apply(book, r);
        ids.push_back(r.id);
        rolling.add(static_cast<int64_t>(i));
        addEdges(rolling, book);
        addOrder(rolling, book.searchOrderMap(r.id));
        if ((i + 1) % every == 0 || i + 1 == reqs.size()) {
            out << "request " << (i + 1) << " rolling " << rolling.h << " snapshot " << snapshot(book) << '\n';
        }
    }

    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    Digest orders;
    size_t resting = 0;
    for (int id : ids) {
        const Order* o = book.searchOrderMap(id);
        resting += o != nullptr;
        orders.add(id);
        addOrder(orders, o);
    }
    out << "final ids " << ids.size() << " resting " << resting << " orders " << orders.h << '\n';
    return out.good() ? 0 : 1;
}
