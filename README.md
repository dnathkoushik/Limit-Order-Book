[![CI](https://github.com/dnathkoushik/Limit-Order-Book/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/dnathkoushik/Limit-Order-Book/actions/workflows/ci.yml)

> **Fork notice.** This repository is a fork of [brprojects/Limit-Order-Book](https://github.com/brprojects/Limit-Order-Book) (MIT). The matching engine, the AVL price trees and the write-up under "Limit Order Book" below are the upstream author's work. The changes in this fork, by Koushik Debnath, are described in this section.

## What this fork adds

**Performance work on the matching engine** (measured below)

- `ObjectPool<T>` ([Limit_Order_Book/ObjectPool.hpp](Limit_Order_Book/ObjectPool.hpp)): orders and price levels are carved out of pooled chunks with an intrusive free list instead of a `new`/`delete` pair per request.
- `FlatHashMap<V>` ([Limit_Order_Book/FlatHashMap.hpp](Limit_Order_Book/FlatHashMap.hpp)): the four id/price maps are open-addressing tables (linear probing, Fibonacci hashing, backward-shift deletion, no per-entry allocation) instead of `std::unordered_map`, which allocated a node for every insert and freed it on every erase.

**Measurement infrastructure**

- `lob_bench` ([Benchmark/README.md](Benchmark/README.md)): pre-parses the request stream so only book operations are timed, reads latency from the CPU timestamp counter (10 ns resolution on the test machine versus 100 ns for `steady_clock` on Windows), pins to one core, and reports mean/p50/p90/p95/p99/p99.9/max overall and per request type.
- `lob_generate`: reproducible test data. A fixed seed regenerates the 5,000,000-request stream byte for byte, and every cancel or modify is validated against the live book while generating.
- GoogleTest is fetched by CMake at configure time. 146 tests: upstream's 120 plus tests for the pool, the hash map (including a 300k-operation differential test against `std::unordered_map`), the generator and the fixes below.

**Correctness checks**

- A differential replay test ([test/differential](test/differential)) builds the same replay tool against this book and against upstream's sources at the commit this fork branched from, replays two generated streams through both, and compares digests of the full book state: every request, every 10,000 requests, and at the end. The state is the book edges, all four AVL trees with their shape, and every level and order. The two books agree on both streams, and on the full 5,000,000-request benchmark stream. Four deliberately broken builds (LIFO queues, a volume off-by-one, an emptied level left in place, a stop-trigger boundary) are all caught.
- `-DLOB_SANITIZE=ON` builds everything with AddressSanitizer and UndefinedBehaviorSanitizer, and the object pool then poisons its free slots, so a read through a dangling `Order*` or `Limit*` is reported as it would be with `new`/`delete`.
- [CI](.github/workflows/ci.yml) runs the unit tests, the differential tests and a benchmark smoke test with GCC, with Clang, and with GCC under both sanitizers.

**Bugs found and fixed after the first version of this fork.** Three were introduced by the fork itself:

- `FlatHashMap` used `INT_MIN` as its empty-slot marker, so an order at price `INT_MIN` crashed the book. That key is now stored out of band.
- `FlatHashMap::insert` overwrote an existing key, where upstream's `std::unordered_map::emplace` kept the first value, so a duplicate order id behaved differently. It keeps the first value again.
- The order map rehashed once inside the timed loop (a pause of about 650 µs), and the order pool allocated chunks there too, so the fork's max latency was worse than upstream's; the benchmark notes had attributed that max to OS preemption. `Book::reserve()` now sizes both up front, and `lob_bench` flags any run in which the book's storage grew during timing.

And upstream bugs that the poisoned pool exposed:

- Order ids are shared by the limit book and the stop book. `cancelLimitOrder` given a stop order's id (and the other cancel and modify calls given an id from the other book) unlinked the order and tore its level down in the wrong tree, leaving a map pointing at freed memory. Such requests are now ignored.
- Three upstream tests read a price level through a pointer after cancelling the level's last order, which frees it. They now check that the level is gone instead.

### Results

Same machine as below (AMD Ryzen 5 5600H), now on Linux Mint 22 (kernel 6.8) with g++ 13.3 at `-O3`. 5,000,000 requests after priming with 11,000 resting orders. Request mix: 19.1% limit adds, 18.1% stop and stop-limit adds, 31.4% modifies, 26.5% cancels, 5.0% market and marketable limit orders. Seven interleaved runs per variant, thread pinned to one core, median of each metric. The baseline is the upstream book built with the same harness. Latencies are net of the 20 ns cost of the fenced timer reads, and requests/s comes from a separate pass with no per-request timing ([Benchmark/README.md](Benchmark/README.md)).

| metric        | upstream  | + object pools | + flat hash maps, reserve | change  |
|---------------|----------:|---------------:|--------------------------:|--------:|
| requests / s  | 4,782,150 |      4,966,920 |                 5,581,200 | +16.7%  |
| mean latency  |    227 ns |         218 ns |                    190 ns | -16.2%  |
| p50           |     80 ns |          70 ns |                     50 ns | -37.5%  |
| p90           |    160 ns |         140 ns |                     80 ns | -50.0%  |
| p99           |   2.47 µs |        2.44 µs |                   2.37 µs |  -4.0%  |
| p99.9         |   10.5 µs |        10.2 µs |                   9.73 µs |  -7.3%  |
| max           |   88.1 µs |        68.9 µs |                   56.7 µs | -35.7%  |

Across the seven runs the slowest run of this fork (5.55 M requests/s) is faster than the fastest upstream run (4.87 M). Raw per-run CSVs and reports are in [Benchmark/results/linux](Benchmark/results/linux).

The first results, measured on Windows 11 with g++ 16.1 (MSYS2) and the original harness. That harness read the timestamp counter without fences, included about 10 ns of timer cost in every sample and took requests/s from the timed loop, so these figures are not comparable with the table above:

| metric        | upstream  | + object pools | + flat hash maps | change  |
|---------------|----------:|---------------:|-----------------:|--------:|
| requests / s  | 3,848,450 |      4,281,850 |        5,250,100 | +36.4%  |
| mean latency  |    250 ns |         224 ns |           181 ns | -27.8%  |
| p50           |     90 ns |          70 ns |            40 ns | -55.6%  |
| p90           |    230 ns |         170 ns |           100 ns | -56.5%  |
| p99           |   2.60 µs |        2.50 µs |          2.35 µs |  -9.6%  |
| p99.9         |   10.9 µs |        10.4 µs |           9.6 µs | -11.6%  |

Per-request-type breakdowns and the raw per-run CSVs are in [Benchmark/results](Benchmark/results). The remaining tail is algorithmic rather than allocation: market orders that sweep several price levels and cascades of triggered stop orders, each of which can rebalance the AVL trees several times.

### Build and run

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure        # unit tests, differential tests vs upstream, bench smoke test
./build/lob_generate --orders 5000000 --seed 42    # writes Generate_Orders/orders.txt (~135 MB, ignored by git)
./build/lob_bench --runs 5 --pin 4                 # latency / throughput report

cmake -S . -B build-san -G Ninja -DLOB_SANITIZE=ON  # ASan + UBSan build
cmake --build build-san && ctest --test-dir build-san
```

The differential test reads upstream's sources from this repository's git history, so it needs a full clone. Configure with `-DLOB_DIFFERENTIAL_TEST=OFF` to build from a source archive.

Other changes: `lob_generate` replaces the hard-coded output paths in the generator; `Book` lookups no longer print to stdout on a miss; the example tests write to a temporary directory instead of an absolute path.

---

# Limit Order Book

This Limit Order Book is developed in `C++` from scratch and able to handle over 1,400,000 TPS (transactions per second), including Market, Limit, Stop and Stop Limit orders. 

Performance testing of the order book was also quite a challenging task as it required getting order data for testing, performing the testing to collect latency statistics, and finally analysing and visualising the collected data. All functionality testing was completed thorough a set of unit tests and integration tests using `GoogleTest`.

## Background

### Matching Engine

<img src="./figures/exchange.png" alt="Exchange Diagram" width="500"/>


The matching engine is the core component of trading systems such as stock exchanges. It serves as the intersection where buyers' and sellers' interests meet, enabling trades through order matching. The matching engine maintains a limit order book, which consists of all orders that have not yet been matched. The matching process for trading instruments is inherently sequential. While requests from traders or brokers can be processed concurrently before entering a single queue in the requests pipeline, the sequential nature of the matching process makes the matching engine the throughput bottleneck of the exchange. Consequently, the number of requests an exchange can handle per second is constrained by the throughput of the matching engine and order book, thus explaining the desire for a low latency system. Additionally, the exchange is responsible for disseminating market data, including trade executions and order book updates, to the traders.

The matching engine uses a `FIFO` (First In, First Out) and `Price Priority` algorithm to determine the execution order of entries in the limit order book.

### Order Types

This limit order book supports all common order types usually available in trading systems. This includes:
- Market Order - Orders to buy or sell at the best market price.
- Limit Order (Add, Modify & Cancel) - Orders to buy or sell at the defined limit price and that does not produce trades instantly.
- Market Limit Order - Limit orders that cross the limit order book and produces trades.
- Stop Order (Add, Modify & Cancel) - Orders that are converted into a Market order when the current market price crosses their stop price. 
- Stop Limit Order (Add, Modify & Cancel) - Orders that are converted into a Limit order when the current market price crosses their stop price. 

## Project Tree

```
Limit_Order_Book/
├── Limit_Order_Book/   *files that make up Limit Order Book
│ ├── Book.cpp
│ ├── Book.hpp
│ ├── Limit.cpp
│ ├── Limit.hpp
│ ├── Order.cpp
│ └── Order.hpp
├── Generate_Orders/    *files to generate sample order data
│ ├── GenerateOrders.cpp
│ ├── GenerateOrders.hpp
│ ├── initialOrders.txt
│ └── orders.txt (removed because file size too large)
├── Process_Orders/     *files to process sample order data
│ ├── OrderPipeline.cpp
│ ├── OrderPipeline.hpp
│ ├── data_visualisation.py
│ └── order_processing_times.csv
├── test/               *unit tests
│ ├── CMakeLists.txt
│ ├── ExampleOrdersTests.cpp
│ └── LimitOrderBookTests.cpp
├── figures/
├── googletest/
├── main.cpp
├── .gitignore
├── CMakeLists.txt
└── README.md
```

## Architecture

<img src="./figures/architecture.png" alt="Architecture" width="800"/>

```cpp
Order
    int idNumber;
    bool buyOrSell;
    int shares;
    int limit;
    Order *nextOrder;
    Order *prevOrder;
    Limit *parentLimit;

Limit  // representing a single limit price
    int limitPrice;
    int size;
    int totalVolume;
    Limit *parent;
    Limit *leftChild;
    Limit *rightChild;
    Order *headOrder;
    Order *tailOrder;

Book
    Limit *buyTree;
    Limit *sellTree;
    Limit *lowestSell;
    Limit *highestBuy;
    Limit *stopBuyTree;
    Limit *stopSellTree;
    Limit *lowestStopBuy;
    Limit *highestStopSell;
```

The idea is to implement a binary tree of `Limit` objects sorted by `limitPrice`, each containing a doubly linked list of `Order` objects. Each side of the book, the buy limits and the sell limits, should be in separate trees. This structure ensures that the inside of the book corresponds to the end of the buy limit tree and the beginning of the sell limit tree. Pointers to the `highestBuy` and `lowestSell` allow for quick retrieval of relevant orders during order matching.

Each order is also stored in a map keyed by `idNumber`, and each limit is stored in a map keyed by `limitPrice`. Buy and sell limits can share the same hash map, as they will be at opposite ends of the table (apart from orders that cross). Additionally, two more binary trees and a map keyed by `stopPrice` are required to store the buy and sell stop and stop-limit orders, with corresponding pointers to the `lowestStopBuy` and `highestStopSell`. All stop and stop-limit orders at a given node in these binary trees are executed if an order is executed at or beyond the node's stop price.

With this structure, you can efficiently implement the following key operations:

- Add Order – O(log M) for the first order at a limit, O(1) for all others, where M is the number of price Limits (generally << N the number of orders).
- Cancel Order – O(1)
- Modify Order – O(1)
- Execute – O(1)
- GetVolumeAtLimit – O(1)
- GetBestBid/Offer – O(1)

The binary trees are AVL trees, ensuring they remain balanced. This is crucial because market conditions frequently involve removing orders from one side of the tree while adding them to the other. To maintain O(1) performance for `GetBestBid/Offer`, it is important to update `lowestSell`/`highestBuy` in O(1) time when a limit is added or deleted, which necessitates that each Limit object has a pointer to its parent (`Limit *parent`).

Assumptions:
- Order shares are greater than 0.
- Limit and stop prices are greater than 0.
- Order ID numbers are unique.

## Testing & Performance


### Testing Data

To conduct testing, we need appropriate data. I developed a data generator that produces requests for the matching engine based on statistical models, using a slightly modified version of the limit order book itself. The test data sample consists of 5,000,000 requests, starting with an initial 11,000 orders to populate the limit order book. Order prices follow a normal distribution centered at 300 with a standard deviation of 50. Initially, all buy orders are below 300, and all sell orders are above 300, but the center of the book shifts according to the generated data.

The average number of active limit orders for the test data is 10,000, and the average number of active stop or stop-limit orders is 1,000. The proportions of the different types of orders are illustrated in the pie chart below.

<img src="./figures/OrderTypes.png" alt="OrderTypes" width="500"/>

### Latency Results

To measure throughput, I recorded the timestamps for each request as it entered the matching engine and once the matching engine had finished all resulting operations. The latency for processing a single request was calculated as the difference between the two timestamps. I conducted the test on an Intel i5-12450H (2.00 GHz) processor.

<img src="./figures/LatencyHistogram.png" alt="Order Latency Histogram" width="600"/>

Above is a histogram illustrating the latencies for all 5 million orders. The average latency is 713ns per order, resulting in around 1.4 million orders per second.

<img src="./figures/OrderTypeLatencies.png" alt="Latency by Order Type" width="600"/>

The next figure shows the mean latency for different order types that did not result in trades (i.e., not market or market limit orders). The error bars represent the 15th to 85th percentiles of orders. Canceling orders was the quickest, averaging 400ns, while modifying and adding orders took slightly longer, around 700ns. Interestingly, actions involving stop limit orders took slightly longer, and modifying stop and stop limit orders exhibited larger variance.

<img src="./figures/ExecutedOrders.png" alt="Executed Orders" width="600"/>

The figure above shows how latency was affected by the number of trades resulting from a market or market limit order. A total of 845,242 trades were executed during the test. For each data point, the mean latency for that number of executed trades was calculated. The data stops following a consistent trend at higher numbers of executed trades due to fewer data points. There is a clear positive correlation between latency and the number of trades executed, showing that for each additional trade, latency increases by approximately 440ns. Only values with over 5 data points were used to limit the influence of random variation (this is also true for the remaining two other graphs).

<img src="./figures/AVLTreeBalances.png" alt="Latency by AVL Tree Balances" width="600"/>

Another key factor affecting latency was the number of AVL tree rebalances required after each order. This occurred when a limit/stop/stop limit order was added at a new price level, an order was canceled leaving the price level empty, or, most commonly, when a market or market limit order triggered multiple stop orders. Over the test, there were 252,504 AVL tree rebalances. The figure above shows that each tree rebalance significantly increased latency, averaging 2500ns per additional tree rebalance.

<img src="./figures/3D.png" alt="3D Plot" width="600"/>

Since the number of executed orders and AVL tree rebalances are linked, as more trades being executed trigger more tree rebalances, it is important to plot both factors in one graph to determine which factor most contributes to increasing latency. The figure above, shows that more trades being executed does correlate to move AVL tree rebalances, due to no data in the bottom left and top right quadrants, and that both factors isolated do in fact increase latency. However, AVL tree rebalances have a more significant impact on latency, with each extra rebalance clearly increasing latency.

### Conclusion

This limit order book can handle over 1.4 million orders per second by utilizing an architecture focused on efficient data structures to support high-frequency trading (`HFT`). The results suggest that the number of orders per second could be further increased by reducing the number of required AVL tree rebalances. Additionally, using a faster CPU should also significantly improve performance.

## References

[How to Build a Fast Limit Order Book - wkselph](https://web.archive.org/web/20110219163448/http://howtohft.wordpress.com/2011/02/15/how-to-build-a-fast-limit-order-book/)

[Millions of Orders per Second Matching Engine Testing - Alex Zus](https://habr.com/en/articles/581170/)
