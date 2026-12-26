#ifndef LINKEDLIST_H
#define LINKEDLIST_H



// LinkedList.h - singly linked list (Member 2)
// Used for: the doctor list, the treatment-room list and the temporary
// "skipped patients" list built during one dispatch.

template <class T>
struct Node {
    T data;
    Node* next;
    Node(const T& d) : data(d), next(nullptr) {}
};

template <class T>
class SList {
public:
    Node<T>* head;
    Node<T>* tail;
    int count;

    SList() : head(nullptr), tail(nullptr), count(0) {}
    ~SList() { clear(); }
    SList(const SList&) = delete;
    SList& operator=(const SList&) = delete;

    bool empty() const { return count == 0; }

    void push_back(const T& value) {       // O(1) thanks to the tail pointer
        Node<T>* nd = new Node<T>(value);
        if (head == nullptr) head = tail = nd;
        else { tail->next = nd; tail = nd; }
        count++;
    }

    void clear() {
        while (head != nullptr) {
            Node<T>* t = head;
            head = head->next;
            delete t;
        }
        tail = nullptr;
        count = 0;
    }
};

#endif // LINKEDLIST_H
