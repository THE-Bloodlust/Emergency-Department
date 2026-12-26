// CSC211 Data Structures - Project 4: Hospital Emergency Department Patient Flow System
// Single-file version. Structures implemented from scratch: max heap, singly linked list, queue.
// Build:  g++ -std=c++11 -O2 -Wall -o ed_sim ed_sim.cpp
// Run:    ./ed_sim demo | test | compare | export | all
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// ============================================================================
// PART: Common.h
// ============================================================================
// Common.h - shared types, constants and the priority rule
// CSC211 Data Structures - Project 4: Hospital Emergency Department Patient Flow


// Global counter of elementary operations (comparisons, node visits, queue operations).
// Used for the efficiency comparison because wall-clock time is tiny for small inputs.
static long long g_ops = 0;

enum Status { NOT_ARRIVED = 0, WAITING = 1, IN_TREATMENT = 2, TREATED = 3 };
enum Requirement { GENERAL = 0, CARDIAC = 1, TRAUMA = 2 };
enum EventType { EV_ARRIVE, EV_DETERIORATE, EV_DOC_DOWN, EV_DOC_UP, EV_ROOM_DOWN, EV_ROOM_UP };

// ---- Priority parameters (all in simulated minutes / points) ----
const int AGING_RATE = 2;        // priority points gained per minute of waiting
const int MAX_AGING = 250;       // cap of the waiting bonus for severity 1-2 (125 minutes)
const int WAIT_THRESHOLD = 60;   // a wait longer than this is reported as "excessive"

inline const char* reqName(int r) {
    static const char* n[] = {"GENERAL", "CARDIAC", "TRAUMA"};
    return n[r];
}

struct Patient {
    int id;
    int arrivalTime;
    int severity;       // 1 = most critical ... 5 = least critical
    int requirement;    // GENERAL / CARDIAC / TRAUMA
    int duration;       // simulated treatment time in minutes
    int startTime;      // -1 until treatment starts
    int endTime;        // -1 until treatment starts (planned end)
    int criticalSince;  // time the patient became severity 1, or -1
    int doctorId;
    int roomId;
    int priority;       // last computed priority
    Status status;
};

inline Patient makePatient(int id, int arrival, int severity, int requirement, int duration) {
    Patient p;
    p.id = id; p.arrivalTime = arrival; p.severity = severity;
    p.requirement = requirement; p.duration = duration;
    p.startTime = -1; p.endTime = -1; p.criticalSince = -1;
    p.doctorId = -1; p.roomId = -1; p.priority = 0; p.status = NOT_ARRIVED;
    return p;
}

// A doctor or a treatment room. 'type' is the capability (GENERAL/CARDIAC/TRAUMA).
struct Resource {
    int id;
    int type;
    bool isDoctor;
    bool available;    // false = off duty / out of service
    int busyUntil;     // -1 when free, otherwise the time the current treatment ends
    int patientId;     // patient being treated, or -1
    int busyMinutes;   // accumulated treatment minutes (for utilization)
};

struct Event {
    int time;
    EventType type;
    int a;   // patient id (arrival, deterioration) or doctor/room id
    int b;   // new severity for EV_DETERIORATE
};

// Compatibility rule: any resource can serve a GENERAL patient; a CARDIAC or TRAUMA
// patient needs a resource of exactly that specialty.
inline bool compatible(int resType, int req) {
    return resType == req || req == GENERAL;
}

inline int severityBase(int s) {
    static const int base[6] = {0, 1000, 600, 300, 200, 100};
    return base[s];
}

// priority = severity weight + waiting bonus (bonus is disabled for the severity-only baseline)
inline int computePriority(const Patient& p, int now, bool aging) {
    int base = severityBase(p.severity);
    if (!aging) return base;
    int bonus = AGING_RATE * (now - p.arrivalTime);
    if (bonus < 0) bonus = 0;
    // Severity 1-2: bounded bonus. Severity 3-5: may age up to (but never reach) the weight of
    // severity 2, so a long-waiting patient can overtake any fresher low-severity patient
    // but can never overtake a fresh severity 1 or 2 patient.
    int cap = (p.severity <= 2) ? MAX_AGING : (severityBase(2) - 1 - base);
    if (bonus > cap) bonus = cap;
    return base + bonus;
}

// ============================================================================
// PART: LinkedList.h
// ============================================================================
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

// ============================================================================
// PART: MaxHeap.h
// ============================================================================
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

// ============================================================================
// PART: Queue.h
// ============================================================================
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

// ============================================================================
// PART: Simulator.h
// ============================================================================
// Simulator.h - discrete-time emergency department simulation
// Member 1: priority engine / heap dispatch      (dispatchHeap, rebuild use)
// Member 2: resource search and joint allocation (findBest, tryStart, skipped list)
// Member 3: event queue, main loop, verification and metrics (run, handleEvent, verify, getMetrics)


enum Strategy { PROPOSED = 0, SEVERITY_ONLY = 1, FIFO = 2 };

inline const char* strategyName(int s) {
    static const char* n[] = {"Proposed (severity + aging, max heap)",
                              "Severity-only (max heap, no aging)",
                              "FIFO (arrival-order queue)"};
    return n[s];
}

struct Metrics {
    int total, treated, untreated;
    double avgWait; int maxWait;
    int critCount; double avgCritResp; int maxCritResp;
    double doctorUtil, roomUtil;       // percent
    int overThreshold;                 // waits longer than WAIT_THRESHOLD
    int makespan;                      // time the last treatment finished
    long long ops;                     // elementary operations
    double decisionMicros;             // total wall-clock time spent in dispatch
    int decisions;                     // number of dispatch calls that did work
    int violations;                    // hard-constraint violations (must be 0)
    int ignoredEvents;
};

class Simulator {
private:
    Strategy strategy;
    bool verbose;
    int now;
    std::vector<Patient> pts;          // patient table, index = id - 1
    SList<Resource> doctors, rooms;    // singly linked lists
    MaxHeap heap;                      // waiting patients (PROPOSED, SEVERITY_ONLY)
    Queue<Patient*> fifo;              // waiting patients (FIFO baseline)
    Queue<Event> events;               // time-ordered event sequence
    std::vector<Event> pending;
    int inTreatment, startedCount, treatedCount;
    int violations, ignoredEvents, decisions;
    double decisionMicros;
    long long opsStart;
    int lastFinish;

    // ---------------------------------------------------------------- helpers
    Patient* getP(int id) { return (id < 1 || id > (int)pts.size()) ? nullptr : &pts[id - 1]; }

    Resource* findResource(SList<Resource>& list, int id) {
        for (Node<Resource>* c = list.head; c != nullptr; c = c->next)
            if (c->data.id == id) return &c->data;
        return nullptr;
    }

    bool aging() const { return strategy == PROPOSED; }
    int waitingCount() const { return strategy == FIFO ? fifo.size() : heap.size(); }

    void ignoreEvent(const char* why) {
        ignoredEvents++;
        if (verbose) printf("[t=%3d] EVENT IGNORED: %s\n", now, why);
    }

    // true if at least one in-service, idle resource exists in the list
    bool anyFree(SList<Resource>& list) {
        for (Node<Resource>* c = list.head; c != nullptr; c = c->next) {
            g_ops++;
            if (c->data.available && c->data.busyUntil < 0) return true;
        }
        return false;
    }

    // Best-fit search: an idle, in-service, compatible resource; an exact specialty
    // match is preferred so specialists are kept free for patients who need them.
    Resource* findBest(SList<Resource>& list, int req) {
        Resource* best = nullptr;
        int bestCost = 99;
        for (Node<Resource>* c = list.head; c != nullptr; c = c->next) {
            g_ops++;
            Resource& r = c->data;
            if (!r.available || r.busyUntil >= 0) continue;
            if (!compatible(r.type, req)) continue;
            int cost = (r.type == req) ? 0 : 1;
            if (cost < bestCost) { best = &r; bestCost = cost; }
        }
        return best;
    }

    std::string blockedReason(const Patient* p) {
        bool dIn = false, dFree = false, rIn = false, rFree = false;
        for (Node<Resource>* c = doctors.head; c != nullptr; c = c->next)
            if (compatible(c->data.type, p->requirement) && c->data.available) {
                dIn = true; if (c->data.busyUntil < 0) dFree = true;
            }
        for (Node<Resource>* c = rooms.head; c != nullptr; c = c->next)
            if (compatible(c->data.type, p->requirement) && c->data.available) {
                rIn = true; if (c->data.busyUntil < 0) rFree = true;
            }
        std::string s = "doctor: ";
        s += !dIn ? "none in service" : (!dFree ? "all busy" : "free");
        s += ", room: ";
        s += !rIn ? "none in service" : (!rFree ? "all busy" : "free");
        return s;
    }

    // ------------------------------------------------------ resource release
    void releaseFinished() {
        for (Node<Resource>* c = doctors.head; c != nullptr; c = c->next) {
            Resource& r = c->data;
            if (r.busyUntil >= 0 && r.busyUntil <= now) {
                Patient* p = getP(r.patientId);
                p->status = TREATED;
                inTreatment--; treatedCount++;
                if (p->endTime > lastFinish) lastFinish = p->endTime;
                if (verbose) printf("[t=%3d] COMPLETE   P%d finished (doctor D%d, room R%d)\n",
                                    now, p->id, p->doctorId, p->roomId);
                r.busyUntil = -1; r.patientId = -1;
            }
        }
        for (Node<Resource>* c = rooms.head; c != nullptr; c = c->next) {
            Resource& r = c->data;
            if (r.busyUntil >= 0 && r.busyUntil <= now) { r.busyUntil = -1; r.patientId = -1; }
        }
    }

    // ---------------------------------------------------------- event handling
    void handleEvent(const Event& e) {
        Patient* p; Resource* r;
        switch (e.type) {
        case EV_ARRIVE:
            p = getP(e.a);
            if (p == nullptr || p->status != NOT_ARRIVED) {
                ignoreEvent("unknown or duplicate arrival"); break;
            }
            p->status = WAITING;
            p->priority = computePriority(*p, now, aging());
            if (p->severity == 1) p->criticalSince = now;
            if (strategy == FIFO) fifo.enqueue(p); else heap.push(p);
            if (verbose) printf("[t=%3d] ARRIVAL    P%d (severity %d, %s, %d min)\n",
                                now, p->id, p->severity, reqName(p->requirement), p->duration);
            break;
        case EV_DETERIORATE:
            p = getP(e.a);
            if (p == nullptr) { ignoreEvent("deterioration of unknown patient"); break; }
            if (p->status != WAITING) {
                ignoreEvent("deterioration of a patient who is not waiting"); break;
            }
            if (e.b < 1 || e.b >= p->severity) {
                ignoreEvent("new severity is invalid or not worse"); break;
            }
            if (verbose) printf("[t=%3d] DETERIORATE P%d severity %d -> %d\n",
                                now, p->id, p->severity, e.b);
            p->severity = e.b;
            if (e.b == 1 && p->criticalSince < 0) p->criticalSince = now;
            break;
        case EV_DOC_DOWN: case EV_DOC_UP:
            r = findResource(doctors, e.a);
            if (r == nullptr) { ignoreEvent("unknown doctor"); break; }
            r->available = (e.type == EV_DOC_UP);
            if (verbose)
                printf("[t=%3d] DOCTOR     D%d (%s) is now %s\n", now, r->id,
                       reqName(r->type), r->available ? "AVAILABLE" : "UNAVAILABLE");
            break;
        case EV_ROOM_DOWN: case EV_ROOM_UP:
            r = findResource(rooms, e.a);
            if (r == nullptr) { ignoreEvent("unknown room"); break; }
            r->available = (e.type == EV_ROOM_UP);
            if (verbose)
                printf("[t=%3d] ROOM       R%d (%s) is now %s\n", now, r->id,
                       reqName(r->type), r->available ? "AVAILABLE" : "UNAVAILABLE");
            break;
        }
    }

    // ------------------------------------------------- hard-constraint checker
    // Returns the number of violations found (0 = every hard constraint holds).
    int verify() {
        int v = 0, busyD = 0, busyR = 0;
        for (Node<Resource>* c = doctors.head; c != nullptr; c = c->next) {
            const Resource& r = c->data;
            if (r.busyUntil < 0) continue;
            busyD++;
            Patient* p = getP(r.patientId);
            if (p == nullptr || p->status != IN_TREATMENT || p->doctorId != r.id ||
                !compatible(r.type, p->requirement)) v++;
        }
        for (Node<Resource>* c = rooms.head; c != nullptr; c = c->next) {
            const Resource& r = c->data;
            if (r.busyUntil < 0) continue;
            busyR++;
            Patient* p = getP(r.patientId);
            if (p == nullptr || p->status != IN_TREATMENT || p->roomId != r.id ||
                !compatible(r.type, p->requirement)) v++;
        }
        if (busyD != busyR || busyD != inTreatment) v++;   // no double booking / lost patient
        return v;
    }

    // ---------------------------------------------------------- allocation
    // Joint allocation: a patient starts only if a compatible doctor AND room are both free.
    bool tryStart(Patient* p) {
        Resource* d = findBest(doctors, p->requirement);
        Resource* r = findBest(rooms, p->requirement);
        if (d == nullptr || r == nullptr) {
            if (verbose) {
                const char* why = (d == nullptr && r == nullptr)
                    ? "no free compatible doctor and no free compatible room"
                    : (d == nullptr ? "no free compatible doctor" : "no free compatible room");
                printf("[t=%3d] SKIPPED    P%d (severity %d, %s, priority %d): %s\n",
                       now, p->id, p->severity, reqName(p->requirement), p->priority, why);
            }
            return false;
        }
        p->status = IN_TREATMENT;
        p->startTime = now;
        p->endTime = now + p->duration;
        p->doctorId = d->id;
        p->roomId = r->id;
        d->busyUntil = p->endTime; d->patientId = p->id; d->busyMinutes += p->duration;
        r->busyUntil = p->endTime; r->patientId = p->id; r->busyMinutes += p->duration;
        inTreatment++; startedCount++;
        if (verbose)
            printf("[t=%3d] START      P%d (severity %d, %s, priority %d, waited %d)"
                   " -> D%d (%s) + R%d (%s), ends t=%d\n",
                   now, p->id, p->severity, reqName(p->requirement), p->priority,
                   now - p->arrivalTime, d->id, reqName(d->type), r->id, reqName(r->type),
                   p->endTime);
        return true;
    }

    void dispatchHeap() {
        heap.rebuild(now, aging());          // refresh priorities once per decision point
        SList<Patient*> skipped;             // patients that could not be served right now
        while (!heap.empty() && anyFree(doctors) && anyFree(rooms)) {
            Patient* p = heap.pop();
            if (!tryStart(p)) skipped.push_back(p);
        }
        for (Node<Patient*>* c = skipped.head; c != nullptr; c = c->next) heap.push(c->data);
    }

    void dispatchFifo() {
        int k = fifo.size();                 // rotate the queue once so order is preserved
        for (int i = 0; i < k; i++) {
            Patient* p = fifo.dequeue();
            if (anyFree(doctors) && anyFree(rooms) && tryStart(p)) continue;
            fifo.enqueue(p);
        }
    }

    // returns true if at least one patient was started
    bool dispatch() {
        if (waitingCount() == 0) return false;
        if (!anyFree(doctors) || !anyFree(rooms)) return false;   // nothing can start: skip the work
        std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
        int before = startedCount;
        decisions++;
        if (strategy == FIFO) dispatchFifo(); else dispatchHeap();
        std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
        decisionMicros += std::chrono::duration<double, std::micro>(t1 - t0).count();
        return startedCount > before;
    }

    void sortEvents() {                      // stable insertion sort by time
        for (size_t i = 1; i < pending.size(); i++) {
            Event key = pending[i];
            int j = (int)i - 1;
            while (j >= 0 && pending[j].time > key.time) { pending[j + 1] = pending[j]; j--; }
            pending[j + 1] = key;
        }
    }

    // Display only: waiting list in priority order with the reason each one is blocked.
    void printSnapshot() {
        if (strategy == FIFO || heap.empty()) return;
        int m = heap.size();
        std::vector<Patient*> list;
        std::vector<int> prio;
        for (int i = 0; i < m; i++) {
            Patient* p = heap.at(i);
            list.push_back(p);
            prio.push_back(computePriority(*p, now, aging()));
        }
        for (int i = 1; i < m; i++) {        // insertion sort, highest priority first
            Patient* kp = list[i]; int kv = prio[i]; int j = i - 1;
            while (j >= 0 && (prio[j] < kv || (prio[j] == kv && list[j]->arrivalTime > kp->arrivalTime))) {
                list[j + 1] = list[j]; prio[j + 1] = prio[j]; j--;
            }
            list[j + 1] = kp; prio[j + 1] = kv;
        }
        printf("         waiting list at t=%d (priority order):\n", now);
        for (int i = 0; i < m; i++)
            printf("           P%-2d sev %d %-8s waited %3d  priority %4d  | %s\n", list[i]->id, list[i]->severity,
                   reqName(list[i]->requirement), now - list[i]->arrivalTime, prio[i], blockedReason(list[i]).c_str());
    }

public:
    Simulator(Strategy s, bool verboseOutput = false)
        : strategy(s), verbose(verboseOutput), now(0), inTreatment(0), startedCount(0), treatedCount(0),
          violations(0), ignoredEvents(0), decisions(0), decisionMicros(0.0), opsStart(g_ops), lastFinish(0) {
        pts.reserve(4096);
    }

    bool addPatient(int arrival, int severity, int requirement, int duration) {
        if (arrival < 0 || severity < 1 || severity > 5 || requirement < 0 || requirement > 2 || duration <= 0) {
            if (verbose) printf("INVALID PATIENT REJECTED (arrival %d, severity %d, requirement %d, duration %d)\n",
                                arrival, severity, requirement, duration);
            return false;
        }
        Patient p = makePatient((int)pts.size() + 1, arrival, severity, requirement, duration);
        pts.push_back(p);
        Event e = {arrival, EV_ARRIVE, p.id, 0};
        pending.push_back(e);
        return true;
    }

    void addDoctor(int type, bool available = true) {
        Resource r = {doctors.count + 1, type, true, available, -1, -1, 0};
        doctors.push_back(r);
    }

    void addRoom(int type, bool available = true) {
        Resource r = {rooms.count + 1, type, false, available, -1, -1, 0};
        rooms.push_back(r);
    }

    void addEvent(int time, EventType type, int a, int b = 0) {
        Event e = {time, type, a, b};
        pending.push_back(e);
    }

    // Main loop: one iteration = one simulated minute.
    void run(int maxTime = 20000) {
        sortEvents();
        for (size_t i = 0; i < pending.size(); i++) events.enqueue(pending[i]);
        pending.clear();
        for (now = 0; now <= maxTime; now++) {
            releaseFinished();                                   // 1. treatments that end now
            bool changed = false;
            while (!events.empty() && events.front().time <= now) {   // 2. events due now
                Event e = events.dequeue();
                handleEvent(e);
                changed = true;
            }
            violations += verify();                              // check after every event
            bool started = dispatch();                           // 3. allocate resources
            violations += verify();                              // check after every decision
            if (verbose && (changed || started)) printSnapshot();
            if (events.empty() && inTreatment == 0) break;       // finished or nothing can change
        }
    }

    const Patient* patient(int id) { return getP(id); }
    int patientCount() const { return (int)pts.size(); }
    int finalTime() const { return now; }

    Metrics getMetrics() {
        Metrics m;
        m.total = (int)pts.size();
        m.treated = 0; m.untreated = 0; m.overThreshold = 0;
        m.maxWait = 0; m.critCount = 0; m.maxCritResp = 0;
        double sumWait = 0, sumCrit = 0;
        for (size_t i = 0; i < pts.size(); i++) {
            const Patient& p = pts[i];
            if (p.status == TREATED || p.status == IN_TREATMENT) {
                m.treated++;
                int w = p.startTime - p.arrivalTime;
                sumWait += w;
                if (w > m.maxWait) m.maxWait = w;
                if (w > WAIT_THRESHOLD) m.overThreshold++;
                if (p.criticalSince >= 0) {
                    int resp = p.startTime - p.criticalSince;
                    sumCrit += resp; m.critCount++;
                    if (resp > m.maxCritResp) m.maxCritResp = resp;
                }
            } else {
                m.untreated++;
                if (p.status == WAITING && now - p.arrivalTime > WAIT_THRESHOLD) m.overThreshold++;
            }
        }
        m.avgWait = m.treated ? sumWait / m.treated : 0.0;
        m.avgCritResp = m.critCount ? sumCrit / m.critCount : 0.0;
        m.makespan = lastFinish;
        double dBusy = 0, rBusy = 0;
        for (Node<Resource>* c = doctors.head; c != nullptr; c = c->next) dBusy += c->data.busyMinutes;
        for (Node<Resource>* c = rooms.head; c != nullptr; c = c->next) rBusy += c->data.busyMinutes;
        m.doctorUtil = (doctors.count && lastFinish) ? 100.0 * dBusy / ((double)doctors.count * lastFinish) : 0.0;
        m.roomUtil = (rooms.count && lastFinish) ? 100.0 * rBusy / ((double)rooms.count * lastFinish) : 0.0;
        m.ops = g_ops - opsStart;
        m.decisionMicros = decisionMicros;
        m.decisions = decisions;
        m.violations = violations;
        m.ignoredEvents = ignoredEvents;
        return m;
    }

    void printPatientTable(const char* title) {
        printf("%s\n", title);
        printf("  ID  Arrive  Sev  Need      Dur  Start  Wait  Doctor  Room\n");
        for (size_t i = 0; i < pts.size(); i++) {
            const Patient& p = pts[i];
            if (p.startTime >= 0)
                printf("  P%-3d %5d  %3d  %-8s %4d  %5d  %4d  D%-5d  R%d\n", p.id, p.arrivalTime, p.severity,
                       reqName(p.requirement), p.duration, p.startTime, p.startTime - p.arrivalTime, p.doctorId, p.roomId);
            else
                printf("  P%-3d %5d  %3d  %-8s %4d  NOT TREATED (%s)\n", p.id, p.arrivalTime, p.severity,
                       reqName(p.requirement), p.duration, blockedReason(&p).c_str());
        }
    }
};

// ============================================================================
// PART: Dataset.h
// ============================================================================
// Dataset.h - reproducible synthetic data (fixed seed) shared by all strategies


struct ResSpec { int type; bool available; };

struct Dataset {
    int n;
    std::vector<Patient> patients;
    std::vector<Event> events;       // dynamic events only (arrivals are created from patients)
    std::vector<ResSpec> doctors, rooms;
};

// Small linear congruential generator: same numbers on every machine.
class Rng {
    unsigned long long s;
public:
    Rng(unsigned long long seed) : s(seed) {}
    int next(int mod) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return (int)((s >> 33) % (unsigned long long)mod);
    }
};

inline Dataset makeDataset(int n, unsigned long long seed) {
    Dataset d;
    d.n = n;
    Rng rng(seed);

    // ---- resources: 4 (small) or 10 (medium / large) doctors and the same number of rooms
    if (n <= 10) {
        ResSpec spec[4] = {{GENERAL, true}, {GENERAL, true}, {CARDIAC, true}, {TRAUMA, true}};
        for (int i = 0; i < 4; i++) { d.doctors.push_back(spec[i]); d.rooms.push_back(spec[i]); }
    } else {
        for (int i = 0; i < 10; i++) {
            ResSpec s;
            s.type = (i < 4) ? GENERAL : (i < 7 ? CARDIAC : TRAUMA);
            s.available = true;
            d.doctors.push_back(s); d.rooms.push_back(s);
        }
    }

    // ---- patients
    int t = 0;
    for (int i = 0; i < n; i++) {
        if (i > 0) t += 1 + rng.next(4);                 // inter-arrival gap 1..4 minutes
        int r = rng.next(100);
        int sev = r < 10 ? 1 : (r < 30 ? 2 : (r < 60 ? 3 : (r < 85 ? 4 : 5)));
        int q = rng.next(100);
        int req = q < 60 ? GENERAL : (q < 80 ? CARDIAC : TRAUMA);
        int dur = (req == GENERAL) ? 10 + rng.next(11) : (req == CARDIAC ? 20 + rng.next(16) : 25 + rng.next(16));
        d.patients.push_back(makePatient(i + 1, t, sev, req, dur));
    }
    int lastArrival = t;

    // ---- dynamic events: deteriorations
    int step = (n <= 10) ? 5 : 25;
    for (int i = step; i <= n; i += step) {
        int pid = 1 + rng.next(i);
        const Patient& p = d.patients[pid - 1];
        if (p.severity > 1) {
            Event e = {p.arrivalTime + 1 + rng.next(15), EV_DETERIORATE, pid, 1 + rng.next(p.severity - 1)};
            d.events.push_back(e);
        }
    }
    // ---- dynamic events: doctor and room outages (30 minutes each)
    int outages = (n <= 10) ? 1 : n / 100;
    int nDoc = (int)d.doctors.size();
    for (int k = 0; k < outages; k++) {
        int base = lastArrival * (k + 1) / (outages + 1);
        int doc = 1 + rng.next(nDoc), room = 1 + rng.next(nDoc);
        Event e1 = {base, EV_DOC_DOWN, doc, 0};       d.events.push_back(e1);
        Event e2 = {base + 30, EV_DOC_UP, doc, 0};    d.events.push_back(e2);
        Event e3 = {base + 10, EV_ROOM_DOWN, room, 0}; d.events.push_back(e3);
        Event e4 = {base + 40, EV_ROOM_UP, room, 0};   d.events.push_back(e4);
    }
    return d;
}

inline void loadInto(Simulator& s, const Dataset& d) {
    for (size_t i = 0; i < d.doctors.size(); i++) s.addDoctor(d.doctors[i].type, d.doctors[i].available);
    for (size_t i = 0; i < d.rooms.size(); i++) s.addRoom(d.rooms[i].type, d.rooms[i].available);
    for (size_t i = 0; i < d.patients.size(); i++) {
        const Patient& p = d.patients[i];
        s.addPatient(p.arrivalTime, p.severity, p.requirement, p.duration);
    }
    for (size_t i = 0; i < d.events.size(); i++) s.addEvent(d.events[i].time, d.events[i].type, d.events[i].a, d.events[i].b);
}

inline const char* eventName(int t) {
    static const char* n[] = {"ARRIVE", "DETERIORATE", "DOCTOR_DOWN", "DOCTOR_UP", "ROOM_DOWN", "ROOM_UP"};
    return n[t];
}

inline void dumpDataset(const Dataset& d, const char* file) {
    FILE* f = fopen(file, "w");
    if (!f) return;
    fprintf(f, "# Dataset with %d patients (generator seed fixed, see main.cpp)\n", d.n);
    fprintf(f, "# Doctors: id type available\n");
    for (size_t i = 0; i < d.doctors.size(); i++) fprintf(f, "D%d %s %d\n", (int)i + 1, reqName(d.doctors[i].type), d.doctors[i].available);
    fprintf(f, "# Rooms: id type available\n");
    for (size_t i = 0; i < d.rooms.size(); i++) fprintf(f, "R%d %s %d\n", (int)i + 1, reqName(d.rooms[i].type), d.rooms[i].available);
    fprintf(f, "# Patients: id arrival severity requirement duration\n");
    for (size_t i = 0; i < d.patients.size(); i++) {
        const Patient& p = d.patients[i];
        fprintf(f, "P%d %d %d %s %d\n", p.id, p.arrivalTime, p.severity, reqName(p.requirement), p.duration);
    }
    fprintf(f, "# Dynamic events: time type target newSeverity\n");
    for (size_t i = 0; i < d.events.size(); i++)
        fprintf(f, "%d %s %d %d\n", d.events[i].time, eventName(d.events[i].type), d.events[i].a, d.events[i].b);
    fclose(f);
}

// ============================================================================
// PART: main.cpp
// ============================================================================
// main.cpp - scenarios, tests and comparison driver
// Build:  g++ -std=c++11 -O2 -Wall -o ed_sim main.cpp
// Run:    ./ed_sim demo | test | compare | export | all

// ------------------------------------------------------------------ utilities
static std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return std::string(buf);
}

static void oneDoctorOneRoom(Simulator& s) { s.addDoctor(GENERAL); s.addRoom(GENERAL); }

// "P2@0,P3@5,P1@10": patients in order of treatment start
static std::string startOrder(Simulator& s) {
    std::vector<int> ids;
    for (int i = 1; i <= s.patientCount(); i++)
        if (s.patient(i)->startTime >= 0) ids.push_back(i);
    for (size_t i = 1; i < ids.size(); i++) {            // insertion sort by (start, id)
        int k = ids[i]; size_t j = i;
        while (j > 0 && (s.patient(ids[j - 1])->startTime > s.patient(k)->startTime ||
               (s.patient(ids[j - 1])->startTime == s.patient(k)->startTime && ids[j - 1] > k))) { ids[j] = ids[j - 1]; j--; }
        ids[j] = k;
    }
    std::string out;
    for (size_t i = 0; i < ids.size(); i++) {
        if (i) out += ",";
        out += fmt("P%d@%d", ids[i], s.patient(ids[i])->startTime);
    }
    return out;
}

// ================================================ mandatory combined scenario
// Resources: D1 General, D2 General, D3 Cardiac (starts OFF DUTY), D4 Trauma
//            R1 General, R2 General, R3 Cardiac, R4 Trauma
static void buildDemo(Simulator& s) {
    s.addDoctor(GENERAL); s.addDoctor(GENERAL); s.addDoctor(CARDIAC, false); s.addDoctor(TRAUMA);
    s.addRoom(GENERAL);   s.addRoom(GENERAL);   s.addRoom(CARDIAC);          s.addRoom(TRAUMA);
    //            arrive sev  need     duration
    s.addPatient(0,  4, GENERAL, 45);   // P1  occupies D1 + R1
    s.addPatient(0,  4, GENERAL, 12);   // P2  occupies D2 + R2 (finishes early -> a general doctor becomes free)
    s.addPatient(0,  2, TRAUMA,  56);   // P3  occupies the trauma doctor and room
    s.addPatient(1,  5, GENERAL, 20);   // P4  low severity, waits a long time
    s.addPatient(2,  3, GENERAL, 20);   // P5
    s.addPatient(3,  4, GENERAL, 15);   // P6  later deteriorates to severity 1
    s.addPatient(5,  5, GENERAL, 15);   // P7  low severity, waits a long time
    s.addPatient(10, 1, CARDIAC, 30);   // P8  CRITICAL, needs the unavailable cardiac specialist
    s.addPatient(56, 4, GENERAL, 10);   // P9  fresh sev-4 patient arriving late (competes with the aged sev-5 patient P7)
    s.addEvent(15, EV_DETERIORATE, 6, 1);   // P6 gets worse: severity 4 -> 1
    s.addEvent(20, EV_ROOM_DOWN, 1);        // general room R1 becomes unavailable
    s.addEvent(40, EV_DOC_UP, 3);           // the cardiac specialist D3 becomes available
}

static void runDemo() {
    printf("==== MANDATORY COMBINED SCENARIO (proposed strategy, event log) ====\n");
    Simulator s(PROPOSED, true);
    buildDemo(s);
    s.run();
    Metrics m = s.getMetrics();
    printf("\nSummary: treated %d/%d, avg wait %.2f, max wait %d, critical response avg %.2f / max %d, violations %d\n\n",
           m.treated, m.total, m.avgWait, m.maxWait, m.avgCritResp, m.maxCritResp, m.violations);
    s.printPatientTable("---- Treatment table: PROPOSED ----");

    Simulator s2(SEVERITY_ONLY, false); buildDemo(s2); s2.run();
    printf("\n"); s2.printPatientTable("---- Treatment table: SEVERITY-ONLY ----");
    Simulator s3(FIFO, false); buildDemo(s3); s3.run();
    printf("\n"); s3.printPatientTable("---- Treatment table: FIFO ----");
    Metrics m2 = s2.getMetrics(), m3 = s3.getMetrics();
    printf("\n%-22s %8s %8s %12s %12s\n", "Strategy", "avgWait", "maxWait", "critRespAvg", "critRespMax");
    printf("%-22s %8.2f %8d %12.2f %12d\n", "Proposed", m.avgWait, m.maxWait, m.avgCritResp, m.maxCritResp);
    printf("%-22s %8.2f %8d %12.2f %12d\n", "Severity-only", m2.avgWait, m2.maxWait, m2.avgCritResp, m2.maxCritResp);
    printf("%-22s %8.2f %8d %12.2f %12d\n", "FIFO", m3.avgWait, m3.maxWait, m3.avgCritResp, m3.maxCritResp);
}

// ======================================================================= tests
static int g_pass = 0, g_fail = 0;

static void check(const char* id, const char* scenario, const std::string& expected, const std::string& actual) {
    bool ok = (expected == actual);
    printf("%s | %s | %s | %s | %s\n", id, scenario, expected.c_str(), actual.c_str(), ok ? "PASS" : "FAIL");
    if (ok) g_pass++; else g_fail++;
}

static void runTests() {
    printf("ID | Scenario | Expected | Actual | Status\n");

    { // T01 empty input
        Simulator s(PROPOSED); oneDoctorOneRoom(s); s.run();
        Metrics m = s.getMetrics();
        check("T01", "Empty input (no patients, no events)", "treated=0 violations=0",
              fmt("treated=%d violations=%d", m.treated, m.violations));
    }
    { // T02 single patient
        Simulator s(PROPOSED); oneDoctorOneRoom(s); s.addPatient(0, 3, GENERAL, 10); s.run();
        const Patient* p = s.patient(1);
        check("T02", "Single normal patient, one doctor/room", "start=0 end=10 status=TREATED",
              fmt("start=%d end=%d status=%s", p->startTime, p->endTime, p->status == TREATED ? "TREATED" : "OTHER"));
    }
    { // T03 severity order
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addPatient(0, 3, GENERAL, 5); s.addPatient(0, 1, GENERAL, 5); s.addPatient(0, 2, GENERAL, 5); s.run();
        check("T03", "Severities 3,1,2 arrive together", "P2@0,P3@5,P1@10", startOrder(s));
    }
    { // T04 tie on severity and arrival
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addPatient(0, 3, GENERAL, 5); s.addPatient(0, 3, GENERAL, 5); s.addPatient(0, 3, GENERAL, 5); s.run();
        check("T04", "Equal severity and arrival (tie -> smaller id)", "P1@0,P2@5,P3@10", startOrder(s));
    }
    { // T05 invalid patient data
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        std::string r = fmt("%d%d%d%d%d", s.addPatient(-1, 3, GENERAL, 5), s.addPatient(0, 0, GENERAL, 5),
                            s.addPatient(0, 6, GENERAL, 5), s.addPatient(0, 3, 5, 5), s.addPatient(0, 3, GENERAL, 0));
        check("T05", "Invalid data: arrival<0, severity 0 and 6, need 5, duration 0", "00000 count=0",
              r + fmt(" count=%d", s.patientCount()));
    }
    { // T06 invalid events
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addEvent(1, EV_DETERIORATE, 99, 1); s.addEvent(2, EV_DOC_DOWN, 9); s.addEvent(3, EV_ROOM_UP, 0);
        s.run(); Metrics m = s.getMetrics();
        check("T06", "Events for unknown patient 99, doctor 9, room 0", "ignored=3 violations=0",
              fmt("ignored=%d violations=%d", m.ignoredEvents, m.violations));
    }
    { // T07 patient with no compatible resource at all
        Simulator s(PROPOSED); oneDoctorOneRoom(s); s.addPatient(0, 1, CARDIAC, 10); s.run();
        Metrics m = s.getMetrics();
        check("T07", "Cardiac patient, only general resources exist", "treated=0 untreated=1 stopped_early=yes",
              fmt("treated=%d untreated=%d stopped_early=%s", m.treated, m.untreated, s.finalTime() < 100 ? "yes" : "no"));
    }
    { // T08 doctor goes down during treatment (non-preemptive)
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addPatient(0, 3, GENERAL, 10); s.addPatient(2, 3, GENERAL, 5);
        s.addEvent(5, EV_DOC_DOWN, 1); s.addEvent(30, EV_DOC_UP, 1); s.run();
        check("T08", "Doctor unavailable at t=5 (mid-treatment), back at t=30", "P1end=10 P2start=30",
              fmt("P1end=%d P2start=%d", s.patient(1)->endTime, s.patient(2)->startTime));
    }
    { // T09 deterioration changes the order
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addPatient(0, 3, GENERAL, 10); s.addPatient(1, 3, GENERAL, 5); s.addPatient(2, 4, GENERAL, 5);
        s.addEvent(3, EV_DETERIORATE, 3, 1); s.run();
        check("T09", "Waiting P3 deteriorates 4->1 at t=3", "P1@0,P3@10,P2@15", startOrder(s));
    }
    { // T10 aging mitigates starvation (proposed) vs severity-only
        Simulator a(PROPOSED); oneDoctorOneRoom(a);
        a.addPatient(0, 3, GENERAL, 70); a.addPatient(1, 5, GENERAL, 10); a.addPatient(60, 4, GENERAL, 10); a.run();
        Simulator b(SEVERITY_ONLY); oneDoctorOneRoom(b);
        b.addPatient(0, 3, GENERAL, 70); b.addPatient(1, 5, GENERAL, 10); b.addPatient(60, 4, GENERAL, 10); b.run();
        check("T10a", "Aged sev-5 (waited 69) vs fresh sev-4 - PROPOSED", "P1@0,P2@70,P3@80", startOrder(a));
        check("T10b", "Same input - SEVERITY-ONLY (starves the sev-5)", "P1@0,P3@70,P2@80", startOrder(b));
    }
    { // T11 aging never overrides a critical patient
        Simulator s(PROPOSED); oneDoctorOneRoom(s);
        s.addPatient(0, 3, GENERAL, 400); s.addPatient(1, 5, GENERAL, 10); s.addPatient(399, 2, GENERAL, 10); s.run();
        check("T11", "Sev-5 with maximum aging vs fresh sev-2", "P1@0,P3@400,P2@410", startOrder(s));
    }
    { // T12 critical patient needs an unavailable specialist; general patient is treated meanwhile
        Simulator s(PROPOSED);
        s.addDoctor(GENERAL); s.addDoctor(CARDIAC, false); s.addRoom(GENERAL); s.addRoom(CARDIAC);
        s.addPatient(0, 1, CARDIAC, 10); s.addPatient(0, 4, GENERAL, 10);
        s.addEvent(20, EV_DOC_UP, 2); s.run();
        check("T12", "Critical cardiac patient, cardiac doctor off duty until t=20", "P2@0,P1@20", startOrder(s));
    }
    { // T13 joint allocation: doctor free but required room unavailable
        Simulator s(PROPOSED);
        s.addDoctor(CARDIAC); s.addRoom(GENERAL); s.addRoom(CARDIAC, false);
        s.addPatient(0, 1, CARDIAC, 10);
        s.addEvent(15, EV_ROOM_UP, 2); s.run();
        check("T13", "Cardiac doctor free, cardiac room out of service until t=15", "P1 starts at 15",
              fmt("P1 starts at %d", s.patient(1)->startTime));
    }
    { // T14 no double booking: capacity limit
        Simulator s(PROPOSED);
        s.addDoctor(GENERAL); s.addDoctor(GENERAL); s.addRoom(GENERAL); s.addRoom(GENERAL);
        for (int i = 0; i < 5; i++) s.addPatient(0, 3, GENERAL, 10);
        s.run();
        int at0 = 0; for (int i = 1; i <= 5; i++) if (s.patient(i)->startTime == 0) at0++;
        check("T14", "5 patients at t=0, 2 doctors and 2 rooms", "started@0=2 violations=0",
              fmt("started@0=%d violations=%d", at0, s.getMetrics().violations));
    }
    { // T15 best fit keeps the specialist free
        Simulator s(PROPOSED);
        s.addDoctor(CARDIAC); s.addDoctor(GENERAL); s.addRoom(CARDIAC); s.addRoom(GENERAL);
        s.addPatient(0, 4, GENERAL, 10);
        s.run();
        check("T15", "General patient with idle cardiac + general doctor", "doctor=D2 room=R2",
              fmt("doctor=D%d room=R%d", s.patient(1)->doctorId, s.patient(1)->roomId));
    }
    // T16-T18: integration on the medium dataset; T19-T21: large dataset
    const char* tag[3] = {"PROPOSED", "SEVERITY-ONLY", "FIFO"};
    int sizes[2] = {100, 1000};
    for (int k = 0; k < 2; k++) {
        Dataset d = makeDataset(sizes[k], 2026);
        for (int st = 0; st < 3; st++) {
            Simulator s((Strategy)st); loadInto(s, d); s.run();
            Metrics m = s.getMetrics();
            check(fmt("T%d", 16 + 3 * k + st).c_str(), fmt("%d patients with all dynamic events - %s", sizes[k], tag[st]).c_str(),
                  fmt("treated=%d violations=0", sizes[k]), fmt("treated=%d violations=%d", m.treated, m.violations));
        }
    }
    printf("\nTotal: %d passed, %d failed\n", g_pass, g_fail);
}

// ============================================================= comparison mode
static void runCompare() {
    int sizes[3] = {10, 100, 1000};
    FILE* csv = fopen("comparison_results.csv", "w");
    if (csv) fprintf(csv, "n,strategy,treated,avgWait,maxWait,critCount,critAvg,critMax,doctorUtil,roomUtil,overThreshold,makespan,ops,decisionMicros,decisions,violations,ignored\n");
    printf("%-5s %-14s %7s %8s %8s %9s %8s %6s %6s %6s %10s %8s %6s\n", "n", "strategy", "treated", "avgWait", "maxWait",
           "critAvg", "critMax", ">60min", "docU%", "roomU%", "ops", "dec(us)", "viol");
    const char* tag[3] = {"Proposed", "Severity-only", "FIFO"};
    for (int k = 0; k < 3; k++) {
        Dataset d = makeDataset(sizes[k], 2026);
        dumpDataset(d, k == 0 ? "dataset_small_10.txt" : (k == 1 ? "dataset_medium_100.txt" : "dataset_large_1000.txt"));
        for (int st = 0; st < 3; st++) {
            Simulator s((Strategy)st); loadInto(s, d); s.run();
            Metrics m = s.getMetrics();
            printf("%-5d %-14s %7d %8.2f %8d %9.2f %8d %6d %6.1f %6.1f %10lld %8.1f %6d\n", sizes[k], tag[st], m.treated, m.avgWait,
                   m.maxWait, m.avgCritResp, m.maxCritResp, m.overThreshold, m.doctorUtil, m.roomUtil, m.ops, m.decisionMicros, m.violations);
            if (csv) fprintf(csv, "%d,%s,%d,%.2f,%d,%d,%.2f,%d,%.1f,%.1f,%d,%d,%lld,%.1f,%d,%d,%d\n", sizes[k], tag[st], m.treated, m.avgWait,
                             m.maxWait, m.critCount, m.avgCritResp, m.maxCritResp, m.doctorUtil, m.roomUtil, m.overThreshold,
                             m.makespan, m.ops, m.decisionMicros, m.decisions, m.violations, m.ignoredEvents);
        }
    }
    if (csv) fclose(csv);
    // manual-trace table for the small dataset
    Dataset small = makeDataset(10, 2026);
    printf("\n");
    for (int st = 0; st < 3; st++) {
        Simulator s((Strategy)st); loadInto(s, small); s.run();
        char title[100]; snprintf(title, sizeof(title), "---- 10-patient trace: %s ----", strategyName(st));
        s.printPatientTable(title);
        printf("\n");
    }
}

int main(int argc, char** argv) {
    const char* mode = argc > 1 ? argv[1] : "all";
    bool all = strcmp(mode, "all") == 0;
    if (all || strcmp(mode, "demo") == 0) { runDemo(); printf("\n"); }
    if (all || strcmp(mode, "test") == 0) { runTests(); printf("\n"); }
    if (all || strcmp(mode, "compare") == 0) runCompare();
    if (strcmp(mode, "export") == 0) {
        Dataset d1 = makeDataset(10, 2026), d2 = makeDataset(100, 2026), d3 = makeDataset(1000, 2026);
        dumpDataset(d1, "dataset_small_10.txt"); dumpDataset(d2, "dataset_medium_100.txt"); dumpDataset(d3, "dataset_large_1000.txt");
    }
    return 0;
}
