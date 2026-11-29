#ifndef LIMIT_HPP
#define LIMIT_HPP

class Order;

class Limit {
private:
    int limitPrice;
    int size;
    int totalVolume;
    bool buyOrSell;
    bool stopLevel = false;  // true for levels of the stop book (stopMap)
    Limit *parent;
    Limit *leftChild;
    Limit *rightChild;
    Order *headOrder;
    Order *tailOrder;

    friend class Order;
public:
    Limit(int _limitPrice, bool _buyOrSell, int _size=0, int _totalVolume=0);
    ~Limit();

    Order* getHeadOrder() const;
    int getLimitPrice() const;
    int getSize() const;
    int getTotalVolume() const;
    bool getBuyOrSell() const;
    bool isStopLevel() const;
    void markAsStopLevel();
    Limit* getParent() const;
    Limit* getLeftChild() const;
    Limit* getRightChild() const;
    void setParent(Limit* newParent);
    void setLeftChild(Limit* newLeftChild);
    void setRightChild(Limit* newRightChild);
    void partiallyFillTotalVolume(int orderedShares);

    void append(Order *_order);

    void printForward() const;
    void printBackward() const;
    void print() const;
};

#endif