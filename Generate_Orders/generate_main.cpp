// Generate_Orders/generate_main.cpp
//
// Reproducible test-data generator.
//
//   lob_generate [--orders 5000000] [--seed 42] [--out-dir Generate_Orders]
//                [--initial N --centre 300]
//
// By default the book is primed from <out-dir>/initialOrders.txt (the file
// shipped with the repository) and <out-dir>/orders.txt is (re)written. Pass
// --initial N to regenerate initialOrders.txt as well. The same seed always
// produces the same files, so benchmark results stay comparable across runs.

#include "Generate_Orders/GenerateOrders.hpp"
#include "Limit_Order_Book/Book.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

namespace {

// Replays the Add* lines of an initial-orders file into the book and returns
// the largest order id seen, so generation can continue from the next id.
int primeBookFromFile(Book& book, const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        std::cerr << "cannot open " << path << "\n";
        std::exit(1);
    }
    std::string line, type;
    int maxId = 0;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        iss >> type;
        int id = 0, buy = 0, shares = 0, limit = 0, stop = 0;
        if (type == "AddLimit") {
            iss >> id >> buy >> shares >> limit;
            book.addLimitOrder(id, buy != 0, shares, limit);
        } else if (type == "AddStop") {
            iss >> id >> buy >> shares >> stop;
            book.addStopOrder(id, buy != 0, shares, stop);
        } else if (type == "AddStopLimit") {
            iss >> id >> buy >> shares >> limit >> stop;
            book.addStopLimitOrder(id, buy != 0, shares, limit, stop);
        } else {
            continue;
        }
        maxId = std::max(maxId, id);
    }
    return maxId;
}

}  // namespace

int main(int argc, char** argv) {
    int orders = 5000000;
    int initial = 0;
    int centre = 300;
    unsigned seed = 42;
    std::string outDir = "Generate_Orders";

    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--orders" && i + 1 < argc) orders = std::atoi(argv[++i]);
        else if (a == "--initial" && i + 1 < argc) initial = std::atoi(argv[++i]);
        else if (a == "--centre" && i + 1 < argc) centre = std::atoi(argv[++i]);
        else if (a == "--seed" && i + 1 < argc) seed = static_cast<unsigned>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--out-dir" && i + 1 < argc) outDir = argv[++i];
        else {
            std::cerr << "usage: " << argv[0]
                      << " [--orders n] [--seed s] [--out-dir dir] [--initial n --centre price]\n";
            return 2;
        }
    }

    const std::string initialPath = outDir + "/initialOrders.txt";
    const std::string ordersPath = outDir + "/orders.txt";

    Book book;
    GenerateOrders generator(&book, seed);

    if (initial > 0) {
        generator.createInitialOrders(initial, centre, initialPath);
    }
    const int maxId = primeBookFromFile(book, initialPath);
    generator.setNextOrderId(maxId + 1);
    std::cout << "primed book from " << initialPath << " (max order id " << maxId << ")\n";

    generator.createOrders(orders, ordersPath);
    return 0;
}
