#include "../Limit_Order_Book/Limit.hpp"
#include "../Limit_Order_Book/Order.hpp"
#include "../Limit_Order_Book/Book.hpp"
#include "../Process_Orders/OrderPipeline.hpp"
#include "../Generate_Orders/GenerateOrders.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

std::size_t countLines(const fs::path& path) {
    std::ifstream in(path);
    std::string line;
    std::size_t n = 0;
    while (std::getline(in, line)) ++n;
    return n;
}

std::string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Primes a fresh book from a generated initial-orders file and writes `count`
// follow-up requests with the given seed. Returns the path of the orders file.
fs::path generateStream(const fs::path& dir, const std::string& tag, unsigned seed, int count) {
    Book book;
    OrderPipeline pipeline(&book);
    GenerateOrders generator(&book, seed);

    const fs::path initial = dir / ("initial_" + tag + ".txt");
    generator.createInitialOrders(1000, 300, initial.string());
    pipeline.processOrdersFromFile(initial.string());
    for (int id = 1; id <= 1100; ++id) generator.trackOrder(id);
    generator.setNextOrderId(1101);

    const fs::path orders = dir / ("orders_" + tag + ".txt");
    generator.createOrders(count, orders.string());
    return orders;
}

}  // namespace

struct ExampleOrdersTests : public ::testing::Test {
    Book* book;
    OrderPipeline* orderPipeline;
    GenerateOrders* generateOrders;
    fs::path dir;

    void SetUp() override {
        book = new Book();
        orderPipeline = new OrderPipeline(book);
        generateOrders = new GenerateOrders(book, /*seed=*/7);
        dir = fs::temp_directory_path() / "lob_example_orders_tests";
        fs::create_directories(dir);
    }

    void TearDown() override {
        delete generateOrders;
        delete orderPipeline;
        delete book;
        fs::remove_all(dir);
    }
};

TEST_F(ExampleOrdersTests, CreateInitialOrdersWritesLimitAndStopOrders) {
    const fs::path out = dir / "initialOrders.txt";
    generateOrders->createInitialOrders(1000, 300, out.string());
    // 1000 limit orders followed by 10% stop and stop-limit orders.
    EXPECT_EQ(countLines(out), 1100u);
}

TEST_F(ExampleOrdersTests, ProcessInitialOrdersPopulatesBothSidesOfTheBook) {
    const fs::path out = dir / "initialOrders.txt";
    generateOrders->createInitialOrders(1000, 300, out.string());
    orderPipeline->processOrdersFromFile(out.string());

    ASSERT_NE(book->getHighestBuy(), nullptr);
    ASSERT_NE(book->getLowestSell(), nullptr);
    EXPECT_LT(book->getHighestBuy()->getLimitPrice(), book->getLowestSell()->getLimitPrice());
    EXPECT_NE(book->getStopBuyTree(), nullptr);
    EXPECT_NE(book->getStopSellTree(), nullptr);
}

TEST_F(ExampleOrdersTests, CreateOrdersWritesTheRequestedNumberOfLines) {
    const fs::path orders = generateStream(dir, "count", 7, 20000);
    EXPECT_EQ(countLines(orders), 20000u);
}

TEST_F(ExampleOrdersTests, CreateOrdersIsReproducibleForAFixedSeed) {
    const fs::path a = generateStream(dir, "a", 12345, 20000);
    const fs::path b = generateStream(dir, "b", 12345, 20000);
    const fs::path c = generateStream(dir, "c", 54321, 20000);
    EXPECT_EQ(readAll(a), readAll(b));
    EXPECT_NE(readAll(a), readAll(c));
}
