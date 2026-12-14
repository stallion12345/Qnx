#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>
#include "common.h"

int main(void) {
    int coid = -1;
    for (;;) {
        if (coid == -1) coid = name_open(GUARDIAN_NAME, 0);
        if (coid == -1) { printf("waiting for guardian...\n"); sleep(1); continue; }

        status_req_t rq;
        status_t st;
        rq.type = MSG_STATUS;
        if (MsgSend(coid, &rq, sizeof(rq), &st, sizeof(st)) == -1) {
            name_close(coid);
            coid = -1;
            sleep(1);
            continue;
        }

        printf("\033[2J\033[H");
        printf("=== VEHICLE GUARDIAN (simulation) ===\n\n");
        printf("State      : %s   cause: %s   ALARM: %s\n",
               state_name(st.d.state), cause_name(st.d.cause), st.d.alarm ? "ON" : "off");
        printf("Speed      : %d kph   ceiling: ", (int)st.speed_kph);
        if (st.d.speed_ceiling >= 0) printf("%d kph\n", (int)st.d.speed_ceiling);
        else printf("none\n");
        printf("Throttle   : allowed %d\n", (int)st.d.throttle_allowed);
        printf("Start      : %s    Doors: %s\n",
               st.d.start_allowed ? "allowed" : "BLOCKED", st.d.doors_free ? "FREE" : "LOCKED");
        printf("Sensors    : %.1f V  %.1f C   data age: %d ms\n",
               st.voltage_mv / 1000.0, st.temp_dc / 10.0, (int)st.sensor_age_ms);
        printf("Timing     : late ticks %d, max gap %d ms (VM timing, indicative only)\n",
               (int)st.late_ticks, (int)st.max_gap_ms);
        printf("Events     : %d\nLast event : %s\n", (int)st.event_count, st.last_event);
        fflush(stdout);
        usleep(500000);
    }
    return 0;
}