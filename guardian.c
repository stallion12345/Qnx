#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <signal.h>
#include <pthread.h>
#include <sched.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>
#include "common.h"

#define TICK_PULSE_CODE (_PULSE_CODE_MINAVAIL + 1)
#define TICK_MS 100
/* ASSUMED values: label every one as an assumption in the README */
#define VOLT_SURGE_MV 15500
#define TEMP_HOT_DC   1100
#define MISSING_TICKS 5
#define CONFIRM_TICKS 10
#define DIAG_TICKS    30
#define CLEAR_TICKS   20
#define CAP_KPH       60
#define DRIVER_IDLE_TICKS 45

typedef union {
    uint16_t type;
    struct _pulse pulse;
    sensor_msg_t sensor;
    drive_msg_t drive;
    status_req_t status;
} recv_buf_t;

static long ticks, last_sensor_tick;
static int sensor_seen;
static sensor_msg_t sens;
static drive_msg_t drv;
static decision_t dec;
static int diag_ticks, cause_run, last_cause, clear_run;
static int late_ticks, max_gap_ms, have_prev;
static struct timespec prev_tick;
static uint32_t last_driver_input_seq;
static long last_driver_input_tick;
static int last_monitor_on;

/* hash-chained event log */
static FILE *evlog;
static uint64_t chain = 1469598103934665603ULL;
static int event_count;
static char last_event[96];

static uint64_t fnv1a(uint64_t h, const char *s) {
    while (*s) { h ^= (unsigned char)*s++; h *= 1099511628211ULL; }
    return h;
}

static void log_event(const char *fmt, ...) {
    char body[96], line[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);
    snprintf(line, sizeof(line), "%ld|%s", ticks, body);
    chain = fnv1a(chain, line);
    if (evlog) {
        fprintf(evlog, "%s|%016llx\n", line, (unsigned long long)chain);
        fflush(evlog);
    }
    snprintf(last_event, sizeof(last_event), "%s", line);
    event_count++;
}

static int current_cause(void) {
    if (!sensor_seen) return (ticks > 30) ? CAUSE_SENSOR : CAUSE_NONE;  /* 3 s startup grace */
    if ((ticks - last_sensor_tick) > MISSING_TICKS || !sens.valid) return CAUSE_SENSOR;
    if (sens.voltage_mv > VOLT_SURGE_MV) return CAUSE_SURGE;
    if (sens.temp_dc > TEMP_HOT_DC) return CAUSE_OVERHEAT;
    return CAUSE_NONE;
}

static void go(int ns, int cause) {
    log_event("%s->%s cause=%s speed=%d", state_name(dec.state), state_name(ns),
              cause_name(cause), (int)drv.speed_kph);
    printf("[guardian] t=%.1fs  %s -> %s  cause=%s\n", ticks * TICK_MS / 1000.0,
           state_name(dec.state), state_name(ns), cause_name(cause));
    dec.state = ns;
    dec.cause = cause;
    clear_run = 0;
}

static void enter_cap(int cause) {
    int frozen = dec.speed_ceiling;
    go(ST_CAP, cause);
    dec.speed_ceiling = (frozen >= 0 && frozen < CAP_KPH) ? frozen : CAP_KPH;
}

static void step(void) {
    int cur = current_cause();

    if (drv.crash_latched) {
        if (dec.state != ST_CRASHED) go(ST_CRASHED, CAUSE_CRASH);
        dec.alarm = 1;
        dec.speed_ceiling = 0;
        dec.start_allowed = 0;
        dec.throttle_allowed = 0;
        dec.doors_free = !drv.doors_locked;
        return;
    }

    if (dec.state == ST_CRASHED) {
        go(ST_NORMAL, CAUSE_NONE);
        dec.speed_ceiling = -1;
        dec.alarm = 0;
    }

    if (drv.driver_input_seq != last_driver_input_seq) {
        last_driver_input_seq = drv.driver_input_seq;
        last_driver_input_tick = ticks;
        if (dec.state == ST_UNRESPONSIVE) {
            go(ST_NORMAL, CAUSE_NONE);
            dec.speed_ceiling = -1;
        }
    }

    if (drv.monitor_on != last_monitor_on) {
        last_monitor_on = drv.monitor_on;
        last_driver_input_tick = ticks;
    }
    if (!drv.monitor_on && dec.state == ST_UNRESPONSIVE) {
        go(ST_NORMAL, CAUSE_NONE);
        dec.speed_ceiling = -1;
    }

    /* Preserve active sensor faults; otherwise monitor any moving, non-locked car. */
    if (cur == CAUSE_NONE && drv.monitor_on && dec.state != ST_LOCKED &&
        dec.state != ST_UNRESPONSIVE && drv.engine_on && drv.speed_kph > 0 &&
        ticks - last_driver_input_tick >= DRIVER_IDLE_TICKS) {
        go(ST_UNRESPONSIVE, CAUSE_DRIVER_UNRESPONSIVE);
        dec.speed_ceiling = drv.speed_kph;
    }

    switch (dec.state) {
    case ST_NORMAL:
        dec.alarm = 0;
        dec.speed_ceiling = -1;
        if (cur != CAUSE_NONE) {
            if (drv.speed_kph == 0) {
                go(ST_LOCKED, cur);                  /* stationary: block the start */
            } else {
                go(ST_DIAGNOSING, CAUSE_NONE);       /* moving: warn, freeze ceiling, diagnose */
                dec.speed_ceiling = drv.speed_kph;
                diag_ticks = 0; cause_run = 0; last_cause = CAUSE_NONE;
            }
        }
        break;

    case ST_DIAGNOSING:
        dec.alarm = 1;
        diag_ticks++;
        if (cur == CAUSE_NONE) {
            cause_run = 0; last_cause = CAUSE_NONE;
            if (++clear_run >= CLEAR_TICKS) {        /* false alarm */
                go(ST_NORMAL, CAUSE_NONE);
                dec.alarm = 0; dec.speed_ceiling = -1;
            }
        } else {
            clear_run = 0;
            if (cur == last_cause) cause_run++; else { cause_run = 1; last_cause = cur; }
            if (cause_run >= CONFIRM_TICKS) enter_cap(cur);
        }
        if (dec.state == ST_DIAGNOSING && diag_ticks >= DIAG_TICKS)
            enter_cap(CAUSE_UNKNOWN);                /* cause not found: fail safe */
        break;

    case ST_CAP:
        dec.alarm = 1;
        if (drv.speed_kph == 0) go(ST_LOCKED, dec.cause);
        break;

    case ST_LOCKED:
        dec.alarm = 1;
        if (cur == CAUSE_NONE) {
            if (++clear_run >= CLEAR_TICKS) {
                go(ST_NORMAL, CAUSE_NONE);
                dec.alarm = 0; dec.speed_ceiling = -1;
            }
        } else {
            clear_run = 0;
            if (cur != dec.cause) {
                log_event("LOCKED additional cause=%s", cause_name(cur));
                dec.cause = cur;
            }
        }
        break;

    case ST_UNRESPONSIVE:
        dec.alarm = 1;
        if (cur != CAUSE_NONE) {                    /* a real fault outranks the driver alert */
            if (drv.speed_kph == 0) {
                go(ST_LOCKED, cur);
            } else {
                go(ST_DIAGNOSING, CAUSE_NONE);
                dec.speed_ceiling = drv.speed_kph;
                diag_ticks = 0; cause_run = 0; last_cause = CAUSE_NONE;
            }
        }
        break;

    case ST_CRASHED:
        break;
    }

    /* throttle gate: block further acceleration, never brake or cut power */
    dec.start_allowed = (dec.state != ST_LOCKED && dec.state != ST_UNRESPONSIVE &&
                         dec.state != ST_CRASHED);
    dec.doors_free = !drv.doors_locked;
    if (dec.state == ST_LOCKED || dec.state == ST_UNRESPONSIVE ||
        dec.state == ST_CRASHED) dec.throttle_allowed = 0;
    else if (dec.speed_ceiling >= 0 && drv.speed_kph >= dec.speed_ceiling) dec.throttle_allowed = 0;
    else dec.throttle_allowed = drv.throttle_req;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    dec.state = ST_NORMAL;
    dec.speed_ceiling = -1;
    dec.doors_free = 1;
    dec.start_allowed = 1;

    evlog = fopen("/tmp/guardian_events.log", "a");
    log_event("guardian started");

    int prio = (argc > 1) ? atoi(argv[1]) : 25;   /* 0 = leave at default priority */
    if (prio > 0) {
        struct sched_param sp;
        sp.sched_priority = prio;
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
            printf("[guardian] could not set priority %d\n", prio);
    }
    printf("[guardian] priority arg=%d\n", prio);

    name_attach_t *attach = name_attach(NULL, GUARDIAN_NAME, 0);
    if (attach == NULL) { perror("name_attach"); return EXIT_FAILURE; }

    int self = ConnectAttach(0, 0, attach->chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, SIGEV_PULSE_PRIO_INHERIT, TICK_PULSE_CODE, 0);
    timer_t timer;
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1) { perror("timer_create"); return EXIT_FAILURE; }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = TICK_MS * 1000000L;
    its.it_interval = its.it_value;
    timer_settime(timer, 0, &its, NULL);

    printf("[guardian] running, tick=%d ms\n", TICK_MS);

    for (;;) {
        recv_buf_t msg;
        int rcvid = MsgReceive(attach->chid, &msg, sizeof(msg), NULL);
        if (rcvid == -1) { perror("MsgReceive"); break; }

        if (rcvid == 0) {                                  /* pulse */
            if (msg.pulse.code == TICK_PULSE_CODE) {
                struct timespec now;
                clock_gettime(CLOCK_MONOTONIC, &now);
                if (have_prev) {
                    long gap = (now.tv_sec - prev_tick.tv_sec) * 1000L
                             + (now.tv_nsec - prev_tick.tv_nsec) / 1000000L;
                    if (gap > max_gap_ms) max_gap_ms = (int)gap;
                    if (gap > 2 * TICK_MS) late_ticks++;
                }
                prev_tick = now;
                have_prev = 1;
                ticks++;
                step();
            } else if (msg.pulse.code == _PULSE_CODE_DISCONNECT) {
                ConnectDetach(msg.pulse.scoid);
            }
            continue;
        }
        if (msg.type == _IO_CONNECT) { MsgReply(rcvid, EOK, NULL, 0); continue; }
        if (msg.type <= _IO_MAX)     { MsgError(rcvid, ENOSYS); continue; }

        if (msg.type == MSG_SENSOR) {
            sens = msg.sensor;
            sensor_seen = 1;
            last_sensor_tick = ticks;
            MsgReply(rcvid, EOK, NULL, 0);
        } else if (msg.type == MSG_DRIVE) {
            drv = msg.drive;
            MsgReply(rcvid, EOK, &dec, sizeof(dec));
        } else if (msg.type == MSG_STATUS) {
            status_t st;
            memset(&st, 0, sizeof(st));
            st.d = dec;
            st.voltage_mv = drv.crash_latched ? 0 : sens.voltage_mv;
            st.temp_dc = sens.temp_dc;
            st.speed_kph = drv.speed_kph;
            st.crash_latched = drv.crash_latched;
            st.airbags_deployed = drv.airbags_deployed;
            st.egress_open = drv.egress_open;
            st.backup_cap_active = drv.backup_cap_active;
            st.sensor_age_ms = sensor_seen ? (int)((ticks - last_sensor_tick) * TICK_MS) : -1;
            st.late_ticks = late_ticks;
            st.max_gap_ms = max_gap_ms;
            st.event_count = event_count;
            snprintf(st.last_event, sizeof(st.last_event), "%s", last_event);
            MsgReply(rcvid, EOK, &st, sizeof(st));
        } else {
            MsgError(rcvid, ENOSYS);
        }
    }
    name_detach(attach, 0);
    return EXIT_SUCCESS;
}