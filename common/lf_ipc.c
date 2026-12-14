#include "lf_ipc.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "lf_shm.h"
#include "lf_time.h"

int lf_set_fifo(int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
}

int lf_server_attach(struct lf_server *s, const char *name)
{
    s->att = name_attach(NULL, name, 0);
    if (!s->att) return -1;
    s->self_coid = ConnectAttach(0, 0, s->att->chid, _NTO_SIDE_CHANNEL, 0);
    if (s->self_coid == -1) {
        int e = errno;
        name_detach(s->att, 0);
        s->att = NULL;
        errno = e;
        return -1;
    }
    return 0;
}

long lf_server_receive(struct lf_server *s, void *buf, size_t size, struct _msg_info *info, size_t *len)
{
    for (;;) {
        rcvid_t rcvid = MsgReceive(s->att->chid, buf, size, info);
        if (rcvid == -1) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (rcvid == 0) {
            struct _pulse *p = buf;
            if (p->code == _PULSE_CODE_DISCONNECT) {
                ConnectDetach(p->scoid);
                info->scoid = p->scoid;
                return 0;
            }
            if (p->code == _PULSE_CODE_UNBLOCK || p->code < 0) continue; /* other kernel pulses: ignore */
            return 0;
        }
        if (len) *len = (size_t)info->msglen;
        const union lf_srv_any *m = buf;
        if (info->msglen >= (long)sizeof(uint16_t) && m->hdr.type == _IO_CONNECT) {
            MsgReply(rcvid, EOK, NULL, 0); /* name_open() */
            continue;
        }
        if (info->msglen >= (long)sizeof(uint16_t) && m->hdr.type > _IO_BASE && m->hdr.type <= _IO_MAX) {
            MsgError(rcvid, ENOSYS); /* other I/O messages (e.g. close from name_close) */
            continue;
        }
        return (long)rcvid;
    }
}

int lf_period_init(struct lf_period *p, int coid, int code, int prio, uint64_t period_ns, uint64_t start_ns)
{
    memset(p, 0, sizeof *p);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, prio, code, 0);
    if (timer_create(CLOCK_MONOTONIC, &ev, &p->tid) == -1) return -1;
    p->period_ns = period_ns;
    p->next_ns = start_ns ? start_ns : lf_now_ns() + period_ns;
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value = lf_ns_to_ts(p->next_ns);
    return timer_settime(p->tid, TIMER_ABSTIME, &its, NULL);
}

uint64_t lf_period_tick(struct lf_period *p, uint64_t now_ns)
{
    uint64_t release = p->next_ns;
    int64_t late = (int64_t)(now_ns - release);
    p->last_lateness_ns = late;
    if (late > p->max_lateness_ns) p->max_lateness_ns = late;
    if (late >= (int64_t)p->period_ns) p->misses++;
    p->releases++;
    p->next_ns += p->period_ns;
    while (p->next_ns <= now_ns) { /* releases that passed while we were not running */
        p->next_ns += p->period_ns;
        p->skipped++;
        p->misses++;
    }
    struct itimerspec its;
    memset(&its, 0, sizeof its);
    its.it_value = lf_ns_to_ts(p->next_ns);
    timer_settime(p->tid, TIMER_ABSTIME, &its, NULL); /* cannot fail for a valid timer and time */
    return release;
}

int lf_proc_announce(const char *name)
{
    char path[64];
    snprintf(path, sizeof path, "%s%s", LF_SHM_PROC_PREFIX, name);
    void *p;
    if (lf_shm_create(path, sizeof(struct lf_shm_proc), &p) != 0) return -1;
    struct lf_shm_proc *r = p;
    struct lf_proc_info in;
    memset(&in, 0, sizeof in);
    in.pid = getpid();
    in.uid = getuid();
    in.gid = getgid();
    in.low_prio = -1;
    struct sched_param sp;
    int pol = 0;
    if (pthread_getschedparam(pthread_self(), &pol, &sp) == 0) {
        in.policy = pol;
        in.prio = sp.sched_priority;
        if (pol == SCHED_SPORADIC) {
            in.low_prio = sp.sched_ss_low_priority;
            in.budget_us = (uint32_t)(timespec2nsec(&sp.sched_ss_init_budget) / 1000);
            in.period_us = (uint32_t)(timespec2nsec(&sp.sched_ss_repl_period) / 1000);
        }
    }
    in.start_ns = lf_now_ns();
    strncpy(in.name, name, sizeof in.name - 1);
    lf_seq_write_begin(&r->lock);
    r->st = in;
    lf_seq_write_end(&r->lock);
    munmap(p, sizeof(struct lf_shm_proc)); /* written once; the region stays until the next start.sh */
    return 0;
}
