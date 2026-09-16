// Original driver: primes the book from an initial-orders file, then replays a
// request file through OrderPipeline, which records per-request timings to
// order_processing_times.csv in the working directory for
// Process_Orders/data_visualisation.py.
//
// For percentile latency numbers use lob_bench instead (Benchmark/bench.cpp).
//
//   LimitOrderBook [initialOrders.txt] [orders.txt]

#include "Generate_Orders/GenerateOrders.hpp"
#include "Limit_Order_Book/Book.hpp"
#include "Limit_Order_Book/Limit.hpp"
#include "Limit_Order_Book/Order.hpp"
#include "Process_Orders/OrderPipeline.hpp"

#include <chrono>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    const std::string initialPath = argc > 1 ? argv[1] : "Generate_Orders/initialOrders.txt";
    const std::string ordersPath = argc > 2 ? argv[2] : "Generate_Orders/orders.txt";

    Book book;
    OrderPipeline orderPipeline(&book);

    orderPipeline.processOrdersFromFile(initialPath);

    const auto start = std::chrono::high_resolution_clock::now();
    orderPipeline.processOrdersFromFile(ordersPath);
    const auto stop = std::chrono::high_resolution_clock::now();

    const auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(stop - start);
    std::cout << "Time taken to process orders: " << duration.count() << " milliseconds" << std::endl;
    return 0;
}
