// main.cpp - scenarios, tests and comparison driver
// Build:  g++ -std=c++11 -O2 -Wall -o ed_sim main.cpp
// Run:    ./ed_sim demo | manual | menu | test | compare | export | all

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "Common.h"
#include "Simulator.h"
#include "Dataset.h"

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


// ======================================================================= manual input
// Interactive mode lets the instructor/user enter a fresh scenario without editing code.
// Type choices: 1=GENERAL, 2=CARDIAC, 3=TRAUMA.
static bool readInt(const char* prompt, int& value) {
    std::cout << prompt;
    if (!(std::cin >> value)) {
        std::cout << "Invalid input. Manual scenario cancelled.\n";
        return false;
    }
    return true;
}

static int readResourceType(const char* prompt, bool& ok) {
    int type = 0;
    if (!readInt(prompt, type)) { ok = false; return GENERAL; }
    if (type < 1 || type > 3) {
        std::cout << "Resource type must be 1, 2, or 3.\n";
        ok = false;
        return GENERAL;
    }
    return type - 1;
}

static void printManualMetrics(const Metrics& m) {
    std::cout << "\n========== SCENARIO RESULTS ==========\n";
    std::cout << "Patients: " << m.total << " | Treated: " << m.treated
              << " | Still waiting/not treated: " << m.untreated << "\n";
    std::cout << "Average waiting time (treated patients): " << m.avgWait << " minutes\n";
    std::cout << "Maximum waiting time (treated patients): " << m.maxWait << " minutes\n";
    std::cout << "Critical response average (critical patients who started treatment): "
              << m.avgCritResp << " minutes\n";
    std::cout << "Critical patients still waiting: " << m.criticalPending << "\n";
    std::cout << "Maximum critical response time: " << m.maxCritResp << " minutes\n";
    std::cout << "Waits over " << WAIT_THRESHOLD << " minutes: " << m.overThreshold << "\n";
    std::cout << "Doctor utilization: " << m.doctorUtil << "%\n";
    std::cout << "Room utilization: " << m.roomUtil << "%\n";
    std::cout << "Hard-constraint violations: " << m.violations << "\n";
    std::cout << "Ignored invalid events: " << m.ignoredEvents << "\n";
}

static void runManual() {
    std::cout << "HOSPITAL EMERGENCY DEPARTMENT - MANUAL SCENARIO\n";
    std::cout << "Resource types: 1=GENERAL, 2=CARDIAC, 3=TRAUMA\n";
    std::cout << "Strategies: 1=Proposed (severity + aging), 2=Severity-only, 3=FIFO\n";

    int strategyChoice, doctorCount, roomCount, patientCount, eventCount;
    if (!readInt("Select strategy (1-3): ", strategyChoice)) return;
    if (strategyChoice < 1 || strategyChoice > 3) {
        std::cout << "Invalid strategy.\n"; return;
    }
    if (!readInt("Number of doctors: ", doctorCount) || doctorCount < 0 || doctorCount > 100) {
        std::cout << "Doctor count must be between 0 and 100.\n"; return;
    }
    if (!readInt("Number of rooms: ", roomCount) || roomCount < 0 || roomCount > 100) {
        std::cout << "Room count must be between 0 and 100.\n"; return;
    }

    Simulator sim((Strategy)(strategyChoice - 1), true);
    bool ok = true;
    for (int i = 0; i < doctorCount; ++i) {
        int a;
        if (!readInt(("Doctor D" + std::to_string(i + 1) + " available? (1=yes, 0=no): ").c_str(), a)) return;
        if (a != 0 && a != 1) { std::cout << "Availability must be 0 or 1.\n"; return; }
        int type = readResourceType(("Doctor D" + std::to_string(i + 1) + " type (1-3): ").c_str(), ok);
        if (!ok) return;
        sim.addDoctor(type, a == 1);
    }
    for (int i = 0; i < roomCount; ++i) {
        int a;
        if (!readInt(("Room R" + std::to_string(i + 1) + " available? (1=yes, 0=no): ").c_str(), a)) return;
        if (a != 0 && a != 1) { std::cout << "Availability must be 0 or 1.\n"; return; }
        int type = readResourceType(("Room R" + std::to_string(i + 1) + " type (1-3): ").c_str(), ok);
        if (!ok) return;
        sim.addRoom(type, a == 1);
    }

    if (!readInt("Number of patients: ", patientCount) || patientCount < 0 || patientCount > 10000) {
        std::cout << "Patient count must be between 0 and 10000.\n"; return;
    }
    for (int i = 0; i < patientCount; ++i) {
        int arrival, severity, type, duration;
        std::cout << "\nPatient P" << (i + 1) << "\n";
        if (!readInt("  Arrival time (>=0): ", arrival)) return;
        if (!readInt("  Severity (1=most critical, 5=least critical): ", severity)) return;
        type = readResourceType("  Required specialty (1-3): ", ok);
        if (!ok) return;
        if (!readInt("  Treatment duration (>0): ", duration)) return;
        if (!sim.addPatient(arrival, severity, type, duration)) {
            std::cout << "Invalid patient data. Scenario cancelled.\n"; return;
        }
    }

    std::cout << "\nDynamic event types:\n"
              << "1=Patient deteriorates, 2=Doctor unavailable, 3=Doctor available,\n"
              << "4=Room unavailable, 5=Room available\n";
    if (!readInt("Number of dynamic events: ", eventCount) || eventCount < 0 || eventCount > 10000) {
        std::cout << "Event count must be between 0 and 10000.\n"; return;
    }
    for (int i = 0; i < eventCount; ++i) {
        int time, type, target, newSeverity = 0;
        std::cout << "\nEvent " << (i + 1) << "\n";
        if (!readInt("  Event time (>=0): ", time) || time < 0) {
            std::cout << "Event time must be non-negative.\n"; return;
        }
        if (!readInt("  Event type (1-5): ", type) || type < 1 || type > 5) {
            std::cout << "Event type must be between 1 and 5.\n"; return;
        }
        if (!readInt("  Target patient/doctor/room ID: ", target) || target < 1) {
            std::cout << "Target ID must be positive.\n"; return;
        }
        EventType eventType;
        if (type == 1) {
            if (target > patientCount) { std::cout << "Unknown patient ID.\n"; return; }
            if (!readInt("  New severity (1-5, must be worse): ", newSeverity)) return;
            eventType = EV_DETERIORATE;
        } else if (type == 2 || type == 3) {
            if (target > doctorCount) { std::cout << "Unknown doctor ID.\n"; return; }
            eventType = (type == 2) ? EV_DOC_DOWN : EV_DOC_UP;
        } else {
            if (target > roomCount) { std::cout << "Unknown room ID.\n"; return; }
            eventType = (type == 4) ? EV_ROOM_DOWN : EV_ROOM_UP;
        }
        sim.addEvent(time, eventType, target, newSeverity);
    }

    std::cout << "\nRunning simulation...\n";
    sim.run();
    sim.printPatientTable("\nTreatment allocation table:");
    printManualMetrics(sim.getMetrics());
}

// ======================================================================= menu mode
// Pick a ready-made scenario and a strategy without typing any patient data.
static void runMenu() {
    while (true) {
        std::cout << "\n===== SIMULATION MENU =====\n"
                  << "1) Mandatory case\n2) 10 patients\n3) 100 patients\n4) 1000 patients\n0) Exit\n";
        int scenario, choice;
        if (!readInt("Scenario: ", scenario) || scenario == 0) return;
        if (scenario < 0 || scenario > 4) { std::cout << "Invalid scenario.\n"; continue; }

        std::cout << "1) Proposed\n2) Severity-only\n3) FIFO\n4) Compare all three\n";
        if (!readInt("Strategy: ", choice)) return;
        if (choice < 1 || choice > 4) { std::cout << "Invalid strategy.\n"; continue; }

        int n = (scenario == 2) ? 10 : (scenario == 3 ? 100 : 1000);
        int first = (choice == 4) ? 0 : choice - 1;
        int last  = (choice == 4) ? 2 : choice - 1;
        bool small = scenario <= 2;                 // event log and table only for small cases

        for (int st = first; st <= last; st++) {
            Simulator s((Strategy)st, small && choice != 4);
            if (scenario == 1) buildDemo(s);
            else loadInto(s, makeDataset(n, 2026));
            std::cout << "\n---- " << strategyName(st) << " ----" << std::endl;
            s.run();
            if (small) s.printPatientTable("\nTreatment table:");
            printManualMetrics(s.getMetrics());
        }
    }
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
    if (csv) fprintf(csv, "n,strategy,treated,avgWait,maxWait,critCount,criticalPending,critAvg,critMax,doctorUtil,roomUtil,overThreshold,makespan,ops,decisionMicros,decisions,violations,ignored\n");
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
    if (strcmp(mode, "manual") == 0) { runManual(); return 0; }
    if (strcmp(mode, "menu") == 0) { runMenu(); return 0; }
    if (all || strcmp(mode, "test") == 0) { runTests(); printf("\n"); }
    if (all || strcmp(mode, "compare") == 0) runCompare();
    if (strcmp(mode, "export") == 0) {
        Dataset d1 = makeDataset(10, 2026), d2 = makeDataset(100, 2026), d3 = makeDataset(1000, 2026);
        dumpDataset(d1, "dataset_small_10.txt"); dumpDataset(d2, "dataset_medium_100.txt"); dumpDataset(d3, "dataset_large_1000.txt");
    }
    return 0;
}