#ifndef SIMULATOR_H
#define SIMULATOR_H
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include "Common.h"
#include "Resource.h"
#include "LinkedList.h"
#include "MaxHeap.h"
#include "Queue.h"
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
    int critCount; int criticalPending; double avgCritResp; int maxCritResp;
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
    Patient* getP(int id) { 
        return (id < 1 || id > (int)pts.size()) ? nullptr : &pts[id - 1]; 
    }

    Resource* findResource(SList<Resource>& list, int id) {
        for (Node<Resource>* c = list.head; c != nullptr; c = c->next)
            if (c->data.id == id) 
            return &c->data;
        return nullptr;
    }

    bool aging() const { 
        return strategy == PROPOSED; 
    }
    int waitingCount() const { 
        return strategy == FIFO ? fifo.size() : heap.size(); 
    }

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

    // Best-fit search: an idle, in-service, compatible resource; an exact specialty match is preferred so specialists are kept free for patients who need them.
    Resource* findBest(SList<Resource>& list, int req) {
        Resource* best = nullptr;
        int bestCost = 99;
        for (Node<Resource>* c = list.head; c != nullptr; c = c->next) {
            g_ops++;
            Resource& r = c->data;
            if (!r.available || r.busyUntil >= 0) 
            continue;
            if (!compatible(r.type, req)) //compatible is defined in Resource.h
            continue;
            int cost = (r.type == req) ? 0 : 1;
            if (cost < bestCost) { 
                best = &r; 
                bestCost = cost; }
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
        m.maxWait = 0; m.critCount = 0; m.criticalPending = 0; m.maxCritResp = 0;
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
                if (p.status == WAITING && p.severity == 1) m.criticalPending++;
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

#endif // SIMULATOR_H
