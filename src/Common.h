#ifndef COMMON_H
#define COMMON_H
// Common.h - shared types, constants and the priority rule

// Global counter of elementary operations (comparisons, node visits, queue operations).
// Used for the efficiency comparison because wall-clock time is tiny for small inputs.
static long long g_ops = 0;

enum Status { 
    NOT_ARRIVED = 0,
    WAITING = 1,
    IN_TREATMENT = 2, 
    TREATED = 3 
};
enum Requirement { 
    GENERAL = 0, 
    CARDIAC = 1, 
    TRAUMA = 2 
};
enum EventType { 
    EV_ARRIVE, 
    EV_DETERIORATE, 
    EV_DOC_DOWN, 
    EV_DOC_UP, 
    EV_ROOM_DOWN, 
    EV_ROOM_UP 
};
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
    p.id = id; 
    p.arrivalTime = arrival; 
    p.severity = severity;
    p.requirement = requirement; 
    p.duration = duration;
    p.startTime = -1; 
    p.endTime = -1; 
    p.criticalSince = -1;
    p.doctorId = -1; 
    p.roomId = -1; 
    p.priority = 0; 
    p.status = NOT_ARRIVED;
    return p;
}
struct Event {
    int time;
    EventType type;
    int a;   // patient id (arrival, deterioration) or doctor/room id
    int b;   // new severity for EV_DETERIORATE
};

inline int severityBase(int s) {
    static const int base[6] = {0, 1000, 600, 300, 200, 100};
    return base[s];
}

// priority = severity weight + waiting bonus (bonus is disabled for the severity-only baseline)
inline int computePriority(const Patient& p, int now, bool aging) {
    int base = severityBase(p.severity);
    if (!aging) 
    return base;
    int bonus = AGING_RATE * (now - p.arrivalTime);
    if (bonus < 0) 
    bonus = 0;
    // Severity 1-2: bounded bonus. Severity 3-5: may age up to (but never reach) the weight of
    // severity 2, so a long-waiting patient can overtake any fresher low-severity patient
    // but can never overtake a fresh severity 1 or 2 patient.
    int cap = (p.severity <= 2) ? MAX_AGING : (severityBase(2) - 1 - base);
    if (bonus > cap) bonus = cap;
    return base + bonus;
}

#endif // COMMON_H
