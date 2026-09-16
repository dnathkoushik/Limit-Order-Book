#include "GenerateOrders.hpp"
#include "../Limit_Order_Book/Book.hpp"
#include "../Limit_Order_Book/Limit.hpp"
#include "../Limit_Order_Book/Order.hpp"

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <random>
#include <algorithm>
#include <functional>
#include <numeric>

GenerateOrders::GenerateOrders(Book* _book, unsigned seed) : book(_book), gen(seed) {}

void GenerateOrders::setNextOrderId(int id)
{
    orderId = id;
}

namespace {
// Keep at least this many live orders of each kind resting in the book. Below
// the threshold the generator adds instead of cancelling or modifying, which
// is what keeps the book populated at roughly 10,000 limit and 1,000 stop /
// stop-limit orders over a long run.
constexpr std::size_t kMinLive[3] = {10000, 500, 500};
}  // namespace

// 0: resting limit order, 1: stop order, 2: stop-limit order, -1: not resting.
int GenerateOrders::classify(const Order* order) const
{
    Limit* level = order->getParentLimit();
    if (level == nullptr) return -1;
    const bool inStopBook = book->searchStopMap(level->getLimitPrice()) == level;
    if (!inStopBook) return 0;
    return order->getLimit() == 0 ? 1 : 2;
}

void GenerateOrders::trackOrder(int id)
{
    Order* order = book->searchOrderMap(id);
    if (order == nullptr) return;
    const int kind = classify(order);
    if (kind >= 0) candidates[kind].push_back(id);
}

// Drops ids whose orders were executed by the book and re-homes orders that
// changed kind (a triggered stop-limit order becomes a resting limit order).
void GenerateOrders::compact(int kind)
{
    std::vector<int>& ids = candidates[kind];
    std::vector<int> kept;
    kept.reserve(ids.size());
    for (int id : ids) {
        Order* order = book->searchOrderMap(id);
        if (order == nullptr) continue;
        const int k = classify(order);
        if (k == kind) kept.push_back(id);
        else if (k >= 0) candidates[k].push_back(id);
    }
    ids.swap(kept);
}

Order* GenerateOrders::pickLiveOrder(int kind)
{
    if (++picksSinceCompact[kind] >= 1024) {
        compact(kind);
        picksSinceCompact[kind] = 0;
    }
    std::vector<int>& ids = candidates[kind];
    while (ids.size() > kMinLive[kind]) {
        std::uniform_int_distribution<std::size_t> dist(0, ids.size() - 1);
        const std::size_t i = dist(gen);
        const int id = ids[i];
        Order* order = book->searchOrderMap(id);
        const int k = order ? classify(order) : -1;
        if (k == kind) return order;
        ids[i] = ids.back();
        ids.pop_back();
        if (k >= 0) candidates[k].push_back(id);
    }
    return nullptr;
}

void GenerateOrders::market()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::uniform_int_distribution<> buyOrSellDist(0, 1);

    int shares = sharesDist(gen);
    bool buyOrSell = buyOrSellDist(gen);

    file << "Market " << orderId << " " << buyOrSell << " " << shares << '\n';
    book->marketOrder(orderId, buyOrSell, shares);
    orderId ++;
}

void GenerateOrders::addLimit()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> limitPriceDist(300, 50);
    std::uniform_int_distribution<> buyOrSellDist(0, 1);


    int shares = sharesDist(gen);
    bool buyOrSell = buyOrSellDist(gen);
    int limitPrice;

    if (buyOrSell)
    {
        do {
            limitPrice = limitPriceDist(gen);
        } while (limitPrice >= book->getLowestSell()->getLimitPrice());  
    } else {
        do {
            limitPrice = limitPriceDist(gen);
        } while (limitPrice <= book->getHighestBuy()->getLimitPrice());  
    }

    file << "AddLimit " << orderId << " " << buyOrSell << " " << shares << " " << limitPrice << '\n';
    book->addLimitOrder(orderId, buyOrSell, shares, limitPrice);
    trackOrder(orderId);
    orderId ++;
}

void GenerateOrders::cancelLimit()
{
    Order* order = pickLiveOrder(0);

    if (order == nullptr)
    {
        addLimit();
        return;
    }
    int orderId = order->getOrderId();
    file << "CancelLimit " << orderId << '\n';
    book->cancelLimitOrder(orderId);
}

void GenerateOrders::modifyLimit()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> limitPriceDist(book->getHighestBuy()->getLimitPrice(), 50);

    int shares = sharesDist(gen);

    Order* order = pickLiveOrder(0);

    if (order == nullptr)
    {
        addLimit();
        return;
    }
    int orderId = order->getOrderId();
    bool buyOrSell = order->getBuyOrSell();
    int limitPrice;
    if (buyOrSell)
    {
        do {
            limitPrice = limitPriceDist(gen);
        } while (limitPrice >= book->getLowestSell()->getLimitPrice());  
    } else {
        do {
            limitPrice = limitPriceDist(gen);
        } while (limitPrice <= book->getHighestBuy()->getLimitPrice());  
    }
    file << "ModifyLimit " << orderId << " " << shares << " " << limitPrice << '\n';
    book->modifyLimitOrder(orderId, shares, limitPrice);
}

void GenerateOrders::addLimitMarket()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::uniform_int_distribution<> buyOrSellDist(0, 1);
    std::normal_distribution<> limitPriceDist(book->getHighestBuy()->getLimitPrice(), 50);

    int shares = sharesDist(gen);
    int limitPrice;
    bool buyOrSell = buyOrSellDist(gen);

    if (buyOrSell)
    {
        limitPrice = book->getLowestSell()->getLimitPrice() + 1;
    } else {
        limitPrice = book->getHighestBuy()->getLimitPrice() - 1;
    }
    
    file << "AddMarketLimit " << orderId << " " << buyOrSell << " " << shares << " " << limitPrice << '\n';
    book->addLimitOrder(orderId, buyOrSell, shares, limitPrice);
    trackOrder(orderId);
    orderId ++;
}

void GenerateOrders::addStop()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> stopPriceDist(book->getHighestBuy()->getLimitPrice(), 50);
    std::uniform_int_distribution<> buyOrSellDist(0, 1);


    int shares = sharesDist(gen);
    bool buyOrSell = buyOrSellDist(gen);

    int stopPrice;
    if (buyOrSell)
    {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice <= book->getLowestSell()->getLimitPrice());  
    } else {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice >= book->getHighestBuy()->getLimitPrice());  
    }

    file << "AddStop " << orderId << " " << buyOrSell << " " << shares << " " << stopPrice << '\n';
    book->addStopOrder(orderId, buyOrSell, shares, stopPrice);
    trackOrder(orderId);
    orderId ++;
}

void GenerateOrders::cancelStop()
{
    Order* order = pickLiveOrder(1);

    if (order == nullptr)
    {
        addStop();
        return;
    }
    int orderId = order->getOrderId();
    file << "CancelStop " << orderId << '\n';
    book->cancelStopOrder(orderId);
}

void GenerateOrders::modifyStop()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> stopPriceDist(book->getHighestBuy()->getLimitPrice(), 50);

    int shares = sharesDist(gen);

    Order* order = pickLiveOrder(1);

    if (order == nullptr)
    {
        addStop();
        return;
    }
    int orderId = order->getOrderId();
    bool buyOrSell = order->getBuyOrSell();
    int stopPrice;
    if (buyOrSell)
    {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice <= book->getLowestSell()->getLimitPrice());  
    } else {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice >= book->getHighestBuy()->getLimitPrice());  
    }
    file << "ModifyStop " << orderId << " " << shares << " " << stopPrice << '\n';
    book->modifyStopOrder(orderId, shares, stopPrice);
}

void GenerateOrders::addStopLimit()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> stopPriceDist(book->getHighestBuy()->getLimitPrice(), 50);
    std::uniform_int_distribution<> limitPriceDist(1, 5);
    std::uniform_int_distribution<> buyOrSellDist(0, 1);


    int shares = sharesDist(gen);
    bool buyOrSell = buyOrSellDist(gen);

    int stopPrice;
    int limitPrice;
    if (buyOrSell)
    {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice <= book->getLowestSell()->getLimitPrice());  
        limitPrice = stopPrice + limitPriceDist(gen);
    } else {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice >= book->getHighestBuy()->getLimitPrice());
        limitPrice = stopPrice - limitPriceDist(gen);
    }

    file << "AddStopLimit " << orderId << " " << buyOrSell << " " << shares << " " << limitPrice << " " << stopPrice << '\n';
    book->addStopLimitOrder(orderId, buyOrSell, shares, limitPrice, stopPrice);
    trackOrder(orderId);
    orderId ++;
}

void GenerateOrders::cancelStopLimit()
{
    Order* order = pickLiveOrder(2);

    if (order == nullptr)
    {
        addStopLimit();
        return;
    }
    int orderId = order->getOrderId();
    file << "CancelStopLimit " << orderId << '\n';
    book->cancelStopLimitOrder(orderId);
}

void GenerateOrders::modifyStopLimit()
{
    std::uniform_int_distribution<> sharesDist(1, 1000);
    std::normal_distribution<> stopPriceDist(book->getHighestBuy()->getLimitPrice(), 50);
    std::uniform_int_distribution<> limitPriceDist(1, 5);

    int shares = sharesDist(gen);

    Order* order = pickLiveOrder(2);

    if (order == nullptr)
    {
        addStopLimit();
        return;
    }
    int orderId = order->getOrderId();
    bool buyOrSell = order->getBuyOrSell();
    int stopPrice;
    int limitPrice;
    if (buyOrSell)
    {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice <= book->getLowestSell()->getLimitPrice());  
        limitPrice = stopPrice + limitPriceDist(gen);
    } else {
        do {
            stopPrice = stopPriceDist(gen);
        } while (stopPrice >= book->getHighestBuy()->getLimitPrice());  
        limitPrice = stopPrice - limitPriceDist(gen);
    }
    file << "ModifyStopLimit " << orderId << " " << shares << " " << limitPrice << " " << stopPrice << '\n';
    book->modifyStopLimitOrder(orderId, shares, limitPrice, stopPrice);
}

void GenerateOrders::createOrders(int numberOfOrders, const std::string& path)
{
    file.open(path, std::ios::trunc);

    if (!file.is_open()) {
        std::cerr << "Error opening file for writing!" << std::endl;
        return;
    }

    std::uniform_real_distribution<> dis(0.0, 1.0);

    // Define the probabilities and actions
    std::vector<double> probabilities = {0.025, 0, 0.195, 0.295, 0.025, 0, 0.12, 0.12, 0, 0.12, 0.12};
    // std::vector<double> probabilities = {0.05, 0, 0.2, 0.3, 0, 0, 0.15, 0.15, 0, 0, 0.15};
    std::vector<std::function<void()>> actions = {
        std::bind(&GenerateOrders::market, this),
        std::bind(&GenerateOrders::addLimit, this),
        std::bind(&GenerateOrders::cancelLimit, this),
        std::bind(&GenerateOrders::modifyLimit, this),
        std::bind(&GenerateOrders::addLimitMarket, this),
        std::bind(&GenerateOrders::addStop, this),
        std::bind(&GenerateOrders::cancelStop, this),
        std::bind(&GenerateOrders::modifyStop, this),
        std::bind(&GenerateOrders::addStopLimit, this),
        std::bind(&GenerateOrders::cancelStopLimit, this),
        std::bind(&GenerateOrders::modifyStopLimit, this),
    };

    // Calculate the cumulative probabilities
    std::partial_sum(probabilities.begin(), probabilities.end(), probabilities.begin());

    for (size_t i = 1; i < numberOfOrders + 1; i++)
    {
        // Generate a random number between 0 and 1 
        double randNum = dis(gen);

        // Use std::lower_bound to find the first element greater than randNum
        auto it = std::lower_bound(probabilities.begin(), probabilities.end(), randNum);

        // Calculate the index of the selected action
        int selectedAction = std::distance(probabilities.begin(), it);

        // Perform the selected action
        if (selectedAction < probabilities.size()) {
            actions[selectedAction]();

            // if (i%100000 == 0)
            // {
            //     std::cout << "-------------------------------------" << std::endl;
            //     std::cout << "Number of orders done: " << i << std::endl;
                
            //     std::cout << "Highest Stop Sell: " << book->getHighestStopSell()->getLimitPrice() << ", Lowest Stop Buy: " << book->getLowestStopBuy()->getLimitPrice() << std::endl;
            //     std::cout << "Lowest Sell: " << book->getLowestSell()->getLimitPrice() << ", Highest Buy: " << book->getHighestBuy()->getLimitPrice() << std::endl;
            //     book->printOrderBook();
            // }
            
        } else {
            std::cerr << "Error: No action selected!" << std::endl;
        }
    }
    file.close();
    std::cout << numberOfOrders << " orders written to " << path << std::endl;
}

void GenerateOrders::createInitialOrders(int numberOfOrders, int centreOfBook, const std::string& path)
{
    std::ofstream file(path, std::ios::trunc);

    if (!file.is_open()) {
        std::cerr << "Error opening file for writing!" << std::endl;
        return;
    }

    // Define the range for shares and limitPrice
    std::uniform_int_distribution<> sharesDist(1, 1000);

    // Define the normal distribution for limitPrice (Mean, SD)
    std::normal_distribution<> limitPriceDist(centreOfBook, 50);

    // Adding initial limit orders
    for (int order = 1; order <= numberOfOrders; ++order) {
        int shares = sharesDist(gen);
        int limitPrice = limitPriceDist(gen);
        bool buyOrSell = limitPrice < centreOfBook;

        // Writing order to the file
        file << "AddLimit " << order << " " << buyOrSell << " " << shares << " " << limitPrice << '\n';
    }

    std::uniform_int_distribution<> stopLimitPriceDist(1, 5);
    std::uniform_int_distribution<> stopOrStopLimitDist(0, 1);

    // Adding initial stop and stop limit orders
    for (int order = numberOfOrders + 1; order <= numberOfOrders * 1.1; ++order) {
        int shares = sharesDist(gen);
        int stopPrice = limitPriceDist(gen);
        bool buyOrSell = stopPrice > centreOfBook;
        bool stopOrStopLimit = stopOrStopLimitDist(gen);

        if (stopOrStopLimit)
        {
            file << "AddStop " << order << " " << buyOrSell << " " << shares << " " << stopPrice << '\n';
        } else {
            int limitPrice;
            if (buyOrSell)
            {
                limitPrice = stopPrice + stopLimitPriceDist(gen);
            } else {
                limitPrice = stopPrice - stopLimitPriceDist(gen);
            }
            file << "AddStopLimit " << order << " " << buyOrSell << " " << shares << " " << limitPrice << " " << stopPrice << '\n';
        }
        
    }


    // Close the file
    file.close();

    std::cout << "initial orders written to " << path << std::endl;
}