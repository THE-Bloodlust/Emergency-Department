#ifndef RESOURCE_H
#define RESOURCE_H
#include "Common.h"
// Resource.h - doctors / treatment rooms and the compatibility rule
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
// Compatibility rule: any resource can serve a GENERAL patient; a CARDIAC or TRAUMA
// patient needs a resource of exactly that specialty.
inline bool compatible(int resType, int req) {
    return resType == req || req == GENERAL; // returns if compatible resource found
}
#endif // RESOURCE_H
