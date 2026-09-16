#ifndef GENERATEORDERS_HPP
#define GENERATEORDERS_HPP

#include <fstream>
#include <random>
#include <string>
#include <vector>

class Book;
class Order;

// Writes synthetic request streams for the matching engine.
//
// Every generated request is also applied to `book`, so cancels and modifies
// always refer to orders that exist at that point in the stream. Prime the
// book with the initial orders (and call trackOrder() for each of them) before
// calling createOrders().
//
// Resting orders are tracked here, on the generator side, rather than inside
// Book, so the matching engine's hot path carries no bookkeeping that exists
// only to produce test data. Orders that the book executes on its own (market
// orders sweeping a level, triggered stops) are discovered lazily and dropped
// when they are sampled.
class GenerateOrders {
private:
    Book* book;
    int orderId = 11001;
    std::ofstream file;
    std::mt19937 gen;

    // Candidate ids by kind: 0 resting limit, 1 stop, 2 stop-limit.
    std::vector<int> candidates[3];
    unsigned picksSinceCompact[3] = {0, 0, 0};

    int classify(const Order* order) const;
    void compact(int kind);
    Order* pickLiveOrder(int kind);

    void market();
    void addLimit();
    void cancelLimit();
    void modifyLimit();
    void addLimitMarket();
    void addStop();
    void cancelStop();
    void modifyStop();
    void addStopLimit();
    void cancelStopLimit();
    void modifyStopLimit();

public:
    // A fixed seed makes the generated files reproducible from run to run.
    explicit GenerateOrders(Book* book, unsigned seed = std::random_device{}());

    // First order id handed out by createOrders(); defaults to 11001, one past
    // the ids in the initialOrders.txt shipped with the repository.
    void setNextOrderId(int id);

    // Registers an order that already rests in the book as a cancel/modify candidate.
    void trackOrder(int id);

    void createInitialOrders(int numberOfOrders, int centreOfBook, const std::string& path);
    void createOrders(int numberOfOrders, const std::string& path);
};

#endif
