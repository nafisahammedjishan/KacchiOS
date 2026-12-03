//2203170
#include "ipc.h"
#include "memory.h"
#include "pstate.h"
#include "scheduler.h"
#include "timer.h"
#include "interrupts.h"
#include "kprintf.h"
#include "string.h"

static struct { uint32_t sent, received, full, no_target, blocked_waits; } st;

struct mailbox *ipc_mailbox_create(pid_t owner)
{
    mailbox_t *mb = (mailbox_t *)kmalloc_for(owner, sizeof(mailbox_t));
    if (mb)
        memset(mb, 0, sizeof(*mb));
    return mb;
}

static void take(mailbox_t *mb, message_t *out)
{
    *out = mb->ring[mb->head];
    mb->head = (uint8_t)((mb->head + 1) % MBOX_CAPACITY);
    mb->count--;
    st.received++;
}

int ipc_send(pid_t to, uint32_t tag, uint32_t value)
{
    uint32_t flags = irq_save();
    pcb_t *dst = proc_lookup(to);

    if (!dst || !dst->mbox || dst->state == PS_TERMINATED) {
        st.no_target++;
        irq_restore(flags);
        return IPC_ERR_NOPROC;
    }
    mailbox_t *mb = dst->mbox;
    if (mb->count == MBOX_CAPACITY) {
        mb->rejected++;
        st.full++;
        irq_restore(flags);
        return IPC_ERR_FULL;
    }

    message_t *m = &mb->ring[(mb->head + mb->count) % MBOX_CAPACITY];
    m->from      = proc_getpid();
    m->tag       = tag;
    m->value     = value;
    m->sent_tick = timer_ticks();
    mb->count++;
    if (mb->count > mb->peak)
        mb->peak = mb->count;
    mb->delivered++;
    st.sent++;

    if (dst->state == PS_BLOCKED) {           // receiver is waiting for us
        proc_unblock(dst);                    // BLOCKED -> READY
        schedule();                           
    }
    irq_restore(flags);
    return IPC_OK;
}

int ipc_recv(message_t *out)
{
    uint32_t flags = irq_save();
    pcb_t *me = proc_current;
    if (me->pid == PID_NULL || !me->mbox) {   
        irq_restore(flags);
        return IPC_ERR_PERM;
    }
    while (me->mbox->count == 0) {
        st.blocked_waits++;
        proc_block_current();                
    }
    take(me->mbox, out);
    irq_restore(flags);
    return IPC_OK;
}

int ipc_try_recv(message_t *out)
{
    uint32_t flags = irq_save();
    pcb_t *me = proc_current;
    int rc = IPC_ERR_EMPTY;
    if (!me->mbox)
        rc = IPC_ERR_PERM;
    else if (me->mbox->count) {
        take(me->mbox, out);
        rc = IPC_OK;
    }
    irq_restore(flags);
    return rc;
}

int ipc_pending(pid_t pid)
{
    uint32_t flags = irq_save();
    pcb_t *p = proc_lookup(pid);
    int n = (p && p->mbox) ? p->mbox->count : -1;
    irq_restore(flags);
    return n;
}

const char *ipc_strerror(int err)
{
    switch (err) {
    case IPC_OK:          return "ok";
    case IPC_ERR_NOPROC:  return "no such process";
    case IPC_ERR_FULL:    return "mailbox full";
    case IPC_ERR_EMPTY:   return "mailbox empty";
    case IPC_ERR_PERM:    return "not allowed";
    default:              return "error";
    }
}

void ipc_report(void)
{
    kprintf("[ipc] %u sent, %u received, %u refused (mailbox full), %u to missing pid, "
            "%u blocking waits\n", st.sent, st.received, st.full, st.no_target, st.blocked_waits);
}
