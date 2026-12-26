#ifndef MAXHEAP_H
#define MAXHEAP_H

#include "Common.h"

// MaxHeap.h - array-based binary max heap of waiting patients (Member 1)
// The patient with the highest priority is always at index 0.
// Ties: higher priority first, then earlier arrival, then smaller id.

class MaxHeap {
private:
    Patient** a;   // array of pointers into the patient table
    int n;         // number of patients stored
    int cap;       // allocated size

    // true if x must be served before y
    static bool higher(const Patient* x, const Patient* y) {
        g_ops++;
        if (x->priority != y->priority) return x->priority > y->priority;
        if (x->arrivalTime != y->arrivalTime) return x->arrivalTime < y->arrivalTime;
        return x->id < y->id;
    }

    void swapAt(int i, int j) { Patient* t = a[i]; a[i] = a[j]; a[j] = t; }

    void siftUp(int i) {
        while (i > 0) {
            int parent = (i - 1) / 2;
            if (higher(a[i], a[parent])) { swapAt(i, parent); i = parent; }
            else break;
        }
    }

    void siftDown(int i) {
        while (true) {
            int l = 2 * i + 1, r = l + 1, best = i;
            if (l < n && higher(a[l], a[best])) best = l;
            if (r < n && higher(a[r], a[best])) best = r;
            if (best == i) break;
            swapAt(i, best);
            i = best;
        }
    }

    void grow() {
        int nc = cap * 2;
        Patient** b = new Patient*[nc];
        for (int i = 0; i < n; i++) b[i] = a[i];
        delete[] a;
        a = b;
        cap = nc;
    }

public:
    MaxHeap() : a(new Patient*[16]), n(0), cap(16) {}
    ~MaxHeap() { delete[] a; }
    MaxHeap(const MaxHeap&) = delete;
    MaxHeap& operator=(const MaxHeap&) = delete;

    bool empty() const { return n == 0; }
    int size() const { return n; }
    Patient* at(int i) const { return a[i]; }          // read access (used for reports)
    Patient* top() const { return n ? a[0] : nullptr; }

    void push(Patient* p) {                            // O(log n)
        if (n == cap) grow();
        a[n] = p;
        n++;
        siftUp(n - 1);
    }

    Patient* pop() {                                   // O(log n)
        if (n == 0) return nullptr;
        Patient* result = a[0];
        n--;
        if (n > 0) { a[0] = a[n]; siftDown(0); }
        return result;
    }

    // Recompute every priority for time 'now', then restore the heap property
    // with bottom-up heapify. O(n) - cheaper than n separate re-insertions.
    void rebuild(int now, bool aging) {
        for (int i = 0; i < n; i++) a[i]->priority = computePriority(*a[i], now, aging);
        for (int i = n / 2 - 1; i >= 0; i--) siftDown(i);
    }
};

#endif // MAXHEAP_H
