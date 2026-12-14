#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include "common.h"

#define RM_PATH "/dev/guardian/status"
#define TCP_PORT 9000

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t attr;
static int g_coid = -1;
static char out[768];

static int render(int *coid, char *buf, size_t sz) {
    status_t st;
    status_req_t rq;
    int n;
    rq.type = MSG_STATUS;

    if (*coid == -1) *coid = name_open(GUARDIAN_NAME, 0);
    if (*coid == -1 || MsgSend(*coid, &rq, sizeof(rq), &st, sizeof(st)) == -1) {
        if (*coid != -1) { name_close(*coid); *coid = -1; }
        return snprintf(buf, sz, "state=NOT_RUNNING\n");
    }
    n = snprintf(buf, sz,
        "state=%s\ncause=%s\nalarm=%s\nspeed_kph=%d\nspeed_ceiling_kph=%d\n"
        "throttle_allowed=%d\nstart=%s\ndoors=%s\nvoltage_mv=%d\ntemp_dc=%d\n"
        "airbags_deployed=%d\negress_open=%d\nbackup_cap_active=%d\ncrash_latched=%d\n"
        "sensor_age_ms=%d\nlate_ticks=%d\nmax_gap_ms=%d\nevents=%d\nlast_event=%s\n",
        state_name(st.d.state), cause_name(st.d.cause), st.d.alarm ? "ON" : "off",
        (int)st.speed_kph, (int)st.d.speed_ceiling, (int)st.d.throttle_allowed,
        st.d.start_allowed ? "allowed" : "BLOCKED",
        st.egress_open ? "AUTO-OPENED (EGRESS)" :
            (st.d.doors_free ? "FREE" : "LOCKED"),
        (int)st.voltage_mv, (int)st.temp_dc,
        (int)st.airbags_deployed, (int)st.egress_open, (int)st.backup_cap_active,
        (int)st.crash_latched,
        (int)st.sensor_age_ms, (int)st.late_ticks, (int)st.max_gap_ms,
        (int)st.event_count, st.last_event);
    return n;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb) {
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK) return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;

    int nbytes = 0;
    if (ocb->offset == 0) {                     /* each open gives a fresh snapshot */
        int n = render(&g_coid, out, sizeof(out));
        if (n >= (int)sizeof(out)) n = (int)sizeof(out) - 1;
        nbytes = (n < (int)msg->i.nbytes) ? n : (int)msg->i.nbytes;
    }
    _IO_SET_READ_NBYTES(ctp, nbytes);
    if (nbytes > 0) {
        SETIOV(ctp->iov, out, nbytes);
        ocb->offset += nbytes;
        return _RESMGR_NPARTS(1);
    }
    return _RESMGR_NPARTS(0);
}

static void *tcp_thread(void *arg) {
    int coid = -1;
    char buf[768];
    int one = 1;
    struct sockaddr_in addr;
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    (void)arg;
    if (srv == -1) { perror("socket"); return NULL; }
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(TCP_PORT);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) == -1 || listen(srv, 4) == -1) {
        perror("bind/listen");
        close(srv);
        return NULL;
    }
    printf("[guardian_rm] status also on TCP port %d\n", TCP_PORT);
    for (;;) {
        int c = accept(srv, NULL, NULL);
        int n;
        if (c == -1) continue;
        n = render(&coid, buf, sizeof(buf));
        if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
        write(c, buf, n);
        close(c);
    }
    return NULL;
}

int main(void) {
    struct sched_param sp;
    sp.sched_priority = 20;      /* below the guardian (25), above the hog */
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    dispatch_t *dpp = dispatch_create();
    if (dpp == NULL) { perror("dispatch_create"); return EXIT_FAILURE; }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof(rattr));
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    iofunc_attr_init(&attr, S_IFREG | 0444, NULL, NULL);

    if (resmgr_attach(dpp, &rattr, RM_PATH, _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &attr) == -1) {
        perror("resmgr_attach");
        return EXIT_FAILURE;
    }

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    printf("[guardian_rm] serving %s\n", RM_PATH);
    pthread_t th;
    pthread_create(&th, NULL, tcp_thread, NULL);
    for (;;) {
        ctp = dispatch_block(ctp);
        if (ctp == NULL) { perror("dispatch_block"); break; }
        dispatch_handler(ctp);
    }
    return EXIT_SUCCESS;
}