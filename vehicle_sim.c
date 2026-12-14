#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>
#include "common.h"

#define TICK_CODE (_PULSE_CODE_MINAVAIL + 1)
#define CTRL_PORT 9002

static pthread_mutex_t control_lock = PTHREAD_MUTEX_INITIALIZER;
static int engine_on, driver_on;
static int doors_locked;
static int crash_latched, airbags_deployed, egress_open, backup_cap_active;
static double speed_kph;
static int start_allowed = 1;
static int monitor_on = 1;
static uint32_t driver_input_seq;
static decision_t latest_decision;

static void *input_thread(void *arg) {
    char line[32];
    (void)arg;
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == 't') {
            pthread_mutex_lock(&control_lock);
            if (engine_on) {
                driver_on ^= 1;
                driver_input_seq++;
            }
            int throttle = driver_on;
            pthread_mutex_unlock(&control_lock);
            printf("[drive] throttle %s\n", throttle ? "ON" : "off");
        }
        else if (line[0] == 'q') exit(0);
    }
    return NULL;
}

static void *ctrl_thread(void *arg) {
    int one = 1;
    struct sockaddr_in addr;
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    (void)arg;
    if (srv == -1) { perror("socket"); return NULL; }
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(CTRL_PORT);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == -1 || listen(srv, 4) == -1) {
        perror("bind/listen");
        close(srv);
        return NULL;
    }
    for (;;) {
        char buf[64], reply[256];
        int crash_triggered = 0, reset_done = 0;
        ssize_t n;
        int c = accept(srv, NULL, NULL);
        if (c == -1) continue;
        n = read(c, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = 0;
            buf[strcspn(buf, "\r\n")] = 0;
        } else {
            buf[0] = 0;
        }
        pthread_mutex_lock(&control_lock);
        if (strcmp(buf, "start") == 0) {
            driver_input_seq++;
            if (start_allowed && !crash_latched) {
                engine_on = 1;
                driver_on = 0;
                doors_locked = 1;
            }
        } else if (strcmp(buf, "stop") == 0) {
            driver_input_seq++;
            engine_on = 0;
            driver_on = 0;
            if (speed_kph == 0) doors_locked = 0;
        } else if (strcmp(buf, "throttle") == 0) {
            driver_input_seq++;
            if (engine_on) driver_on ^= 1;
        } else if (strcmp(buf, "release") == 0) {
            if (speed_kph == 0 && !crash_latched) doors_locked = 0;
        } else if (strcmp(buf, "crash") == 0) {
            if (engine_on && speed_kph > 0 && !crash_latched) {
                crash_latched = 1;
                airbags_deployed = 1;
                egress_open = 1;
                backup_cap_active = 1;
                engine_on = 0;
                driver_on = 0;
                speed_kph = 0;
                doors_locked = 0;
                crash_triggered = 1;
            }
        } else if (strcmp(buf, "reset") == 0) {
            if (crash_latched) {
                crash_latched = 0;
                airbags_deployed = 0;
                egress_open = 0;
                backup_cap_active = 0;
                engine_on = 0;
                driver_on = 0;
                speed_kph = 0;
                doors_locked = 0;
                driver_input_seq++;
                reset_done = 1;
            }
        } else if (strcmp(buf, "input") == 0) {
            driver_input_seq++;              /* any driver activity: resets the idle timer */
        } else if (strcmp(buf, "monitor") == 0) {
            monitor_on = !monitor_on;
        }
        snprintf(reply, sizeof(reply),
                 "engine=%d throttle=%d start_allowed=%d headlights=%d tail_lights=%d "
                 "hazard=%d alarm=%d monitor=%d doors_locked=%d crash_latched=%d "
                 "airbags_deployed=%d egress_open=%d backup_cap_active=%d "
                 "crash_triggered=%d reset_done=%d\n",
                 engine_on, driver_on, start_allowed, engine_on, engine_on,
                 latest_decision.cause == CAUSE_DRIVER_UNRESPONSIVE || crash_latched,
                 latest_decision.alarm, monitor_on, doors_locked, crash_latched,
                 airbags_deployed, egress_open, backup_cap_active,
                 crash_triggered, reset_done);
        pthread_mutex_unlock(&control_lock);
        write(c, reply, strlen(reply));
        close(c);
    }
    return NULL;
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sched_param sp;
    sp.sched_priority = 20;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    int coid = name_open(GUARDIAN_NAME, 0);
    if (coid == -1) { perror("name_open (is guardian running?)"); return EXIT_FAILURE; }

    int chid = ChannelCreate(0);
    int self = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, SIGEV_PULSE_PRIO_INHERIT, TICK_CODE, 0);
    timer_t timer;
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) == -1) { perror("timer_create"); return EXIT_FAILURE; }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = 100 * 1000000L;
    its.it_interval = its.it_value;
    timer_settime(timer, 0, &its, NULL);

    pthread_t th1, th2;
    pthread_create(&th1, NULL, ctrl_thread, NULL);
    if (isatty(STDIN_FILENO)) {
        pthread_create(&th2, NULL, input_thread, NULL);
        printf("[drive] keys + Enter: t=toggle throttle  q=quit\n");
    }

    int tick = 0;
    decision_t d;
    memset(&d, 0, sizeof(d));

    for (;;) {
        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof(p), NULL) == -1) { perror("MsgReceivePulse"); break; }
        if (p.code != TICK_CODE) continue;
        tick++;

        drive_msg_t m;
        memset(&m, 0, sizeof(m));
        m.type = MSG_DRIVE;
        pthread_mutex_lock(&control_lock);
        m.speed_kph = (int)speed_kph;
        m.throttle_req = engine_on && driver_on ? 70 : 0;
        m.engine_on = engine_on;
        m.doors_locked = doors_locked;
        m.crash_latched = crash_latched;
        m.airbags_deployed = airbags_deployed;
        m.egress_open = egress_open;
        m.backup_cap_active = backup_cap_active;
        m.driver_input_seq = driver_input_seq;
        m.monitor_on = monitor_on;
        pthread_mutex_unlock(&control_lock);
        if (MsgSend(coid, &m, sizeof(m), &d, sizeof(d)) == -1) { perror("MsgSend"); break; }

        pthread_mutex_lock(&control_lock);
        start_allowed = d.start_allowed;
        latest_decision = d;
        pthread_mutex_unlock(&control_lock);

        pthread_mutex_lock(&control_lock);
        if (crash_latched) {
            speed_kph = 0;
            doors_locked = 0;
        } else {
            speed_kph += d.throttle_allowed * 0.02;
            speed_kph -= 0.3;
            if (speed_kph < 0) speed_kph = 0;
            if (speed_kph > 180) speed_kph = 180;
            if (latest_decision.state != ST_NORMAL) doors_locked = 0;
            else if (speed_kph > 0) doors_locked = 1;
            else if (!engine_on) doors_locked = 0;
        }
        int current_speed = (int)speed_kph;
        int current_doors_locked = doors_locked;
        pthread_mutex_unlock(&control_lock);

        if (tick % 10 == 0)
            printf("[drive] speed=%3d  throttle %d->%d  doors=%s  %s/%s  ceiling=%d\n",
                   current_speed, m.throttle_req, (int)d.throttle_allowed,
                   current_doors_locked ? "LOCKED" : "FREE",
                   state_name(d.state), cause_name(d.cause), (int)d.speed_ceiling);
    }
    return EXIT_SUCCESS;
}