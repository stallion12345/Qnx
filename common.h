#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>
#include <sys/iofunc.h>

#define GUARDIAN_NAME "guardian"
#define MSG_SENSOR (_IO_MAX + 10)
#define MSG_DRIVE  (_IO_MAX + 11)
#define MSG_STATUS (_IO_MAX + 12)

enum { ST_NORMAL = 0, ST_DIAGNOSING, ST_CAP, ST_LOCKED, ST_UNRESPONSIVE, ST_CRASHED };
enum { CAUSE_NONE = 0, CAUSE_SURGE, CAUSE_OVERHEAT, CAUSE_SENSOR, CAUSE_UNKNOWN,
       CAUSE_DRIVER_UNRESPONSIVE, CAUSE_CRASH };

typedef struct { uint16_t type; uint16_t valid; int32_t voltage_mv; int32_t temp_dc; } sensor_msg_t;
typedef struct {
    uint16_t type;
    int32_t speed_kph;
    int32_t throttle_req;
    int32_t engine_on;
    int32_t doors_locked;
    int32_t crash_latched;
    int32_t airbags_deployed;
    int32_t egress_open;
    int32_t backup_cap_active;
    uint32_t driver_input_seq;
    int32_t monitor_on;
} drive_msg_t;
typedef struct { uint16_t type; } status_req_t;

typedef struct {
    int32_t state;
    int32_t cause;
    int32_t speed_ceiling;   /* kph, -1 = none */
    int32_t throttle_allowed;
    int32_t alarm;
    int32_t start_allowed;
    int32_t doors_free;
} decision_t;

typedef struct {
    decision_t d;
    int32_t voltage_mv;
    int32_t temp_dc;
    int32_t speed_kph;
    int32_t sensor_age_ms;
    int32_t late_ticks;
    int32_t max_gap_ms;
    int32_t event_count;
    int32_t crash_latched;
    int32_t airbags_deployed;
    int32_t egress_open;
    int32_t backup_cap_active;
    char last_event[96];
} status_t;

static inline const char *state_name(int s) {
    switch (s) {
    case ST_NORMAL: return "NORMAL";
    case ST_DIAGNOSING: return "DIAGNOSING";
    case ST_CAP: return "CAP";
    case ST_LOCKED: return "LOCKED";
    case ST_UNRESPONSIVE: return "UNRESPONSIVE";
    case ST_CRASHED: return "CRASHED";
    }
    return "?";
}
static inline const char *cause_name(int c) {
    switch (c) {
    case CAUSE_NONE: return "none";
    case CAUSE_SURGE: return "SURGE";
    case CAUSE_OVERHEAT: return "OVERHEAT";
    case CAUSE_SENSOR: return "SENSOR";
    case CAUSE_UNKNOWN: return "UNKNOWN";
    case CAUSE_DRIVER_UNRESPONSIVE: return "DRIVER_UNRESPONSIVE";
    case CAUSE_CRASH: return "CRASH";
    }
    return "?";
}
#endif