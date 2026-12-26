#ifndef DATASET_H
#define DATASET_H
#include <cstdio>
#include <vector>
#include "Common.h"
#include "Simulator.h"
// Dataset.h - reproducible synthetic data (fixed seed) shared by all strategies
struct ResSpec { 
    int type; 
    bool available; 
};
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

#endif // DATASET_H
