//2203170
#include "pstate.h"
#include "process.h"
#include "scheduler.h"
#include "timer.h"
#include "interrupts.h"
#include "kprintf.h"
#include "string.h"

static const char *const state_names[PS_COUNT] = {
    "FREE", "READY", "CURRENT", "TERMINATED", "BLOCKED", "SLEEPING", "SUSPENDED"
};

static const uint8_t legal[PS_COUNT][PS_COUNT] = {
    /*                FREE READY CURR TERM BLOCK SLEEP SUSP */
    /* FREE       */ { 0,   1,    0,   0,   0,    0,    0 },
    /* READY      */ { 0,   0,    1,   1,   0,    0,    1 },
    /* CURRENT    */ { 0,   1,    0,   1,   1,    1,    1 },
    /* TERMINATED */ { 1,   0,    0,   0,   0,    0,    0 },
    /* BLOCKED    */ { 0,   1,    0,   1,   0,    0,    0 },
    /* SLEEPING   */ { 0,   1,    0,   1,   0,    0,    0 },
    /* SUSPENDED  */ { 0,   1,    0,   1,   0,    0,    0 },
};

#define TRACE_LEN 32

typedef struct trace_rec {
    uint32_t tick;
    pid_t    pid;
    char     name[PNAME_LEN];
    uint8_t  from, to;
} trace_rec_t;

static trace_rec_t trace[TRACE_LEN];
static uint32_t    trace_total;                 
static uint32_t    counts[PS_COUNT][PS_COUNT];
static uint32_t    illegal;

const char *ps_name(pstate_t s)
{
    return (s < PS_COUNT) ? state_names[s] : "?";
}

int ps_is_legal(pstate_t from, pstate_t to)
{
    return from < PS_COUNT && to < PS_COUNT && legal[from][to];
}

int ps_transition(struct pcb *p, pstate_t to)
{
    uint32_t flags = irq_save();
    pstate_t from = p->state;

    if (!ps_is_legal(from, to)) {
        illegal++;
        irq_restore(flags);
        kprintf("[pstate] REJECTED illegal transition for pid %d '%s': %s -> %s\n",
                p->pid, p->name, ps_name(from), ps_name(to));
        return PS_ERR_ILLEGAL;
    }

    p->state = to;
    counts[from][to]++;

    int dispatch_noise = (from == PS_READY && to == PS_CURRENT) ||
                         (from == PS_CURRENT && to == PS_READY);
    if (!dispatch_noise && !(p->flags & PF_NOTRACE)) {
        trace_rec_t *r = &trace[trace_total % TRACE_LEN];
        r->tick = timer_ticks();
        r->pid  = p->pid;
        memcpy(r->name, p->name, PNAME_LEN);
        r->from = (uint8_t)from;
        r->to   = (uint8_t)to;
        trace_total++;
    }
    irq_restore(flags);
    return PS_OK;
}

//extra state services

int proc_suspend(pid_t pid)
{
    if (pid == PID_NULL)
        return PROC_ERR_PERM;

    uint32_t flags = irq_save();
    pcb_t *p = proc_lookup(pid);
    int rc = PROC_OK;

    if (!p) {
        rc = PROC_ERR_NOPROC;
    } else if (p->state == PS_READY) {
        sched_dequeue(p);                   
        rc = ps_transition(p, PS_SUSPENDED);
    } else if (p->state == PS_CURRENT) {
        rc = ps_transition(p, PS_SUSPENDED); 
        schedule();                          
    } else {
        rc = PROC_ERR_STATE;            
    }
    irq_restore(flags);
    return rc;
}

int proc_resume(pid_t pid)
{
    uint32_t flags = irq_save();
    pcb_t *p = proc_lookup(pid);
    int rc = PROC_OK;

    if (!p)
        rc = PROC_ERR_NOPROC;
    else if (p->state != PS_SUSPENDED)
        rc = PROC_ERR_STATE;
    else {
        rc = ps_transition(p, PS_READY);
        sched_enqueue(p);                    
        schedule();                          
    }
    irq_restore(flags);
    return rc;
}

void proc_sleep(uint32_t ticks)
{
    uint32_t flags = irq_save();
    pcb_t *p = proc_current;
    if (p->pid != PID_NULL) {             
        ps_transition(p, PS_SLEEPING);
        timer_sleep_enqueue(p, ticks);
        schedule();                         
    }
    irq_restore(flags);
}

void proc_sleep_ms(uint32_t ms)
{
    proc_sleep(timer_ms_to_ticks(ms));
}

int proc_block_current(void)
{
    pcb_t *p = proc_current;
    if (p->pid == PID_NULL)
        return PROC_ERR_PERM;
    int rc = ps_transition(p, PS_BLOCKED);
    if (rc == PS_OK)
        schedule();                       
    return rc;
}

int proc_unblock(struct pcb *p)
{
    if (p->state != PS_BLOCKED)
        return PROC_ERR_STATE;
    int rc = ps_transition(p, PS_READY);
    if (rc == PS_OK)
        sched_enqueue(p);
    return rc;
}

void proc_wake_sleeper(struct pcb *p)
{
    if (p->state == PS_SLEEPING && ps_transition(p, PS_READY) == PS_OK)
        sched_enqueue(p);
}

//observability

uint32_t ps_transition_count(pstate_t from, pstate_t to)
{
    return (from < PS_COUNT && to < PS_COUNT) ? counts[from][to] : 0;
}

uint32_t ps_illegal_count(void) { return illegal; }

void ps_trace_clear(void)
{
    uint32_t flags = irq_save();
    trace_total = 0;
    memset(counts, 0, sizeof(counts));
    irq_restore(flags);
}

void ps_trace_dump(void)
{
    trace_rec_t copy[TRACE_LEN];
    uint32_t snapshot[PS_COUNT][PS_COUNT];
    uint32_t flags = irq_save();
    uint32_t total = trace_total;
    memcpy(copy, trace, sizeof(copy));
    memcpy(snapshot, counts, sizeof(snapshot));
    irq_restore(flags);

    uint32_t n = total < TRACE_LEN ? total : TRACE_LEN;
    kprintf("[trace] last %u lifecycle transitions (dispatch/preempt are counted below):\n", n);
    for (uint32_t i = total - n; i < total; i++) {
        trace_rec_t *r = &copy[i % TRACE_LEN];
        kprintf("  t=%-6u pid %-4d %-12s %-10s -> %s\n", r->tick, r->pid, r->name,
                ps_name((pstate_t)r->from), ps_name((pstate_t)r->to));
    }
    kprintf("[trace] transition counts (from -> to):\n");
    for (int f = 0; f < PS_COUNT; f++)
        for (int t = 0; t < PS_COUNT; t++)
            if (snapshot[f][t])
                kprintf("  %-10s -> %-10s %u\n", ps_name((pstate_t)f), ps_name((pstate_t)t),
                        snapshot[f][t]);
    if (illegal)
        kprintf("  rejected illegal transitions: %u\n", illegal);
}
