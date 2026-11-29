#ifndef BOOK_HPP
#define BOOK_HPP

#include <cstddef>
#include <vector>
#include <random>
#include <unordered_set>

#include "FlatHashMap.hpp"
#include "Limit.hpp"
#include "ObjectPool.hpp"
#include "Order.hpp"

class Book {
private:
    Limit *buyTree;
    Limit *sellTree;
    Limit *lowestSell;
    Limit *highestBuy;

    Limit *stopBuyTree;
    Limit *stopSellTree;
    Limit *highestStopSell;
    Limit *lowestStopBuy;

    // Open-addressing maps: no per-entry heap allocation (see FlatHashMap.hpp).
    FlatHashMap<Order*> orderMap{1u << 15};
    FlatHashMap<Limit*> limitBuyMap{1u << 10};
    FlatHashMap<Limit*> limitSellMap{1u << 10};
    FlatHashMap<Limit*> stopMap{1u << 10};

    // Orders and price levels churn constantly while the book is alive, so
    // they are carved out of pooled chunks instead of individual new/delete.
    ObjectPool<Order> orderPool;
    ObjectPool<Limit> limitPool;

    void addLimit(int limitPrice, bool buyOrSell);
    void addStop(int stopPrice, bool buyOrSell);
    Limit* insert(Limit* root, Limit* limit, Limit* parent=nullptr);
    Limit* insertStop(Limit* root, Limit* limit, Limit* parent=nullptr);
    void updateBookEdgeInsert(Limit* newLimit);
    void updateStopBookEdgeInsert(Limit* newStop);
    void updateBookEdgeRemove(Limit* limit);
    void updateStopBookEdgeRemove(Limit* stopLevel);
    void changeBookRoots(Limit* limit);
    void changeStopBookRoots(Limit* stopLevel);
    void deleteLimit(Limit* limit);
    void deleteStopLevel(Limit* limit);
    void deleteFromOrderMap(int orderId);
    void deleteFromLimitMaps(int LimitPrice, bool buyOrSell);
    void deleteFromStopMap(int StopPrice);
    int limitOrderAsMarketOrder(int orderId, bool buyOrSell, int shares, int limitPrice);
    int stopOrderAsMarketOrder(int orderId, bool buyOrSell, int shares, int stopPrice);
    int existingOrderAsMarketOrder(Order* headOrder, bool buyOrSell);
    int stopLimitOrderAsLimitOrder(int orderId, bool buyOrSell, int shares, int limitPrice, int stopPrice);
    void executeStopOrders(bool buyOrSell);
    void stopLimitOrderToLimitOrder(Order* headOrder, bool buyOrSell);
    void marketOrderHelper(int orderId, bool buyOrSell, int shares);
    Order* findRestingOrder(int orderId, bool inStopBook) const;

    // Functions to balance AVL tree
    int limitHeightDifference(Limit* limit);
    Limit* rr_rotate(Limit* limit);
    Limit* ll_rotate(Limit* limit);
    Limit* lr_rotate(Limit* limit);
    Limit* rl_rotate(Limit* limit);
    Limit* balance(Limit* limit);
    Limit* rr_rotateStop(Limit* limit);
    Limit* ll_rotateStop(Limit* limit);
    Limit* lr_rotateStop(Limit* limit);
    Limit* rl_rotateStop(Limit* limit);
    Limit* balanceStop(Limit* limit);

public:
    Book();
    ~Book();

    // Pre-sizes the order map and the order pool for `orders` live orders, and
    // each price-level map (buy, sell, stop) for `priceLevels` levels. Growing
    // any of them later is a full rehash or a chunk allocation inside whichever
    // request crosses the limit (674 us in one measured case), so
    // latency-sensitive callers reserve their working size before the first
    // request.
    void reserve(std::size_t orders, std::size_t priceLevels);

    // Current storage sizes. A caller can compare two snapshots to check that
    // nothing grew during a latency-sensitive section.
    struct Capacity {
        std::size_t orderSlots, buyLevelSlots, sellLevelSlots, stopLevelSlots;
        std::size_t pooledOrders, pooledLevels;
        bool operator==(const Capacity&) const = default;
    };
    Capacity capacity() const;

    // Counts used in order book perforamce visualisations
    int executedOrdersCount=0;
    int AVLTreeBalanceCount=0;

    // Getter and setter functions
    Limit* getBuyTree() const;
    Limit* getSellTree() const;
    Limit* getLowestSell() const;
    Limit* getHighestBuy() const;
    Limit* getStopBuyTree() const;
    Limit* getStopSellTree() const;
    Limit* getHighestStopSell() const;
    Limit* getLowestStopBuy() const;

    // Functions for different types of orders
    void marketOrder(int orderId, bool buyOrSell, int shares);
    void addLimitOrder(int orderId, bool buyOrSell, int shares, int limitPrice);
    void cancelLimitOrder(int orderId);
    void modifyLimitOrder(int orderId, int newShares, int newLimit);
    void addStopOrder(int orderId, bool buyOrSell, int shares, int stopPrice);
    void cancelStopOrder(int orderId);
    void modifyStopOrder(int orderId, int newShares, int newStopPrice);
    void addStopLimitOrder(int orderId, bool buyOrSell, int shares, int limitPrice, int stopPrice);
    void cancelStopLimitOrder(int orderId);
    void modifyStopLimitOrder(int orderId, int newShares, int newLimitPrice, int newStopPrice);

    // Functions that needed to be public for testing purposes
    int getLimitHeight(Limit* limit) const;
    Order* searchOrderMap(int orderId) const;
    Limit* searchLimitMaps(int limitPrice, bool buyOrSell) const;
    Limit* searchStopMap(int stopPrice) const;

    // Functions for visualising the order book
    void printLimit(int limitPrice, bool buyOrSell) const;
    void printOrder(int orderId) const;
    void printBookEdges() const;
    void printOrderBook() const;
    std::vector<int> inOrderTreeTraversal(Limit* root) const;
    std::vector<int> preOrderTreeTraversal(Limit* root) const;
    std::vector<int> postOrderTreeTraversal(Limit* root) const;

    // Functions and data structures needed for generating sample data
    Order* getRandomOrder(int key, std::mt19937 gen) const;
    std::unordered_set<Order*> limitOrders;
    std::unordered_set<Order*> stopOrders;
    std::unordered_set<Order*> stopLimitOrders;
};

#endif