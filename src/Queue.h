#ifndef QUEUE_H
#define QUEUE_H
#include "Common.h"   // g_ops
#include "LinkedList.h" // Node<T>
// Queue.h - FIFO queue built on a singly linked list (Member 3)
// Used for: (1) the time-ordered event sequence of the simulation and
//           (2) the waiting line of the FIFO baseline strategy.
template <class T>
class Queue {
private:
    Node<T>* frontN;
    Node<T>* rearN;
    int count;
public:
    Queue() : frontN(nullptr), rearN(nullptr), count(0) {}
    ~Queue() { while (!empty()) dequeue(); }
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;
    bool empty() const { return count == 0; }
    int size() const { return count; }
    void enqueue(const T& value) {         // O(1)
        g_ops++;
        Node<T>* nd = new Node<T>(value);
        if (rearN != nullptr) rearN->next = nd;
        else frontN = nd;
        rearN = nd;
        count++;
    }
    // Precondition: queue is not empty (callers check empty() first).
    T dequeue() {                          // O(1)
        g_ops++;
        Node<T>* t = frontN;
        T value = t->data;
        frontN = t->next;
        if (frontN == nullptr) rearN = nullptr;
        delete t;
        count--;
        return value;
    }
    T& front() { return frontN->data; }
};
#endif // QUEUE_H