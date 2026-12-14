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
#define CTRL_PORT 9001

static volatile int f_surge, f_hot, f_silent;

static void apply(const char *cmd) {
    if (strncmp(cmd, "surge", 5) == 0) f_surge ^= 1;
    else if (strncmp(cmd, "overheat", 8) == 0) f_hot ^= 1;
    else if (strncmp(cmd, "silence", 7) == 0) f_silent ^= 1;
    else if (strncmp(cmd, "kill", 4) == 0) kill(getpid(), SIGKILL);   /* a real process death */
}

static void *input_thread(void *arg) {
    char line[32];
    (void)arg;
    while (fgets(line, sizeof(line), stdin)) {
        if (line[0] == 's') apply("surge");
        else if (line[0] == 'o') apply("overheat");
        else if (line[0] == 'm') apply("silence");
        else if (line[0] == 'q') exit(0);
        printf("[sensor] surge=%d overheat=%d silent=%d\n", f_surge, f_hot, f_silent);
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
        char buf[64], reply[96];
        ssize_t n;
        int c = accept(srv, NULL, NULL);
        if (c == -1) continue;
        n = read(c, buf, sizeof(buf) - 1);
        if (n > 0) { buf[n] = 0; apply(buf); }
        snprintf(reply, sizeof(reply), "surge=%d overheat=%d silent=%d\n", f_surge, f_hot, f_silent);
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
    if (isatty(STDIN_FILENO)) {            /* only read keys when a terminal is attached */
        pthread_create(&th2, NULL, input_thread, NULL);
        printf("[sensor] keys + Enter: s=surge  o=overheat  m=silence  q=quit\n");
    }

    int temp_dc = 850, tick = 0;
    for (;;) {
        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof(p), NULL) == -1) { perror("MsgReceivePulse"); break; }
        if (p.code != TICK_CODE) continue;
        tick++;

        int target = f_hot ? 1300 : 850;
        if (temp_dc < target) temp_dc += 10; else if (temp_dc > target) temp_dc -= 10;
        if (f_silent) continue;            /* silence = sensor stops reporting but stays alive */

        sensor_msg_t m;
        memset(&m, 0, sizeof(m));
        m.type = MSG_SENSOR;
        m.valid = 1;
        m.voltage_mv = f_surge ? 16500 : 13800;
        m.temp_dc = temp_dc;
        if (MsgSend(coid, &m, sizeof(m), NULL, 0) == -1) { perror("MsgSend"); break; }

        if (tick % 10 == 0)
            printf("[sensor] %.1f V  %.1f C\n", m.voltage_mv / 1000.0, m.temp_dc / 10.0);
    }
    return EXIT_SUCCESS;
}