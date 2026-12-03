//2203170
#include "demo.h"
#include "process.h"
#include "pstate.h"
#include "scheduler.h"
#include "memory.h"
#include "heap.h"
#include "ipc.h"
#include "timer.h"
#include "kprintf.h"
#include "string.h"

#define TAG_DATA  1u
#define TAG_DONE  2u

// cpu/io 

static int cpu_bound(void *arg)
{
    int id = (int)arg;
    pid_t me = proc_getpid();
    int level = proc_get_level(me);
    volatile uint32_t acc = 0;

    kprintf("[cpu-%d] pid %d starts on L%d (CPU-bound: never sleeps)\n", id, me, level);
    while (proc_get_cpu_ticks(me) < 60) {
        for (uint32_t i = 0; i < 20000; i++)
            acc += i ^ (acc >> 3);
        int now = proc_get_level(me);
        if (now != level) {
            kprintf("[cpu-%d] used its whole quantum -> demoted to L%d (after %u CPU ticks)\n",
                    id, now, proc_get_cpu_ticks(me));
            level = now;
        }
    }
    kprintf("[cpu-%d] done after %u CPU ticks, finished on L%d\n", id, proc_get_cpu_ticks(me), level);
    return 0;
}

static int io_bound(void *arg)
{
    (void)arg;
    pid_t me = proc_getpid();
    volatile uint32_t acc = 0;
    for (int burst = 1; burst <= 12; burst++) {
        for (uint32_t i = 0; i < 3000; i++)   /* tiny CPU burst */
            acc += i;
        proc_sleep_ms(40);                     /* "waiting for I/O" */
    }
    kprintf("[io] pid %d: 12 short bursts + sleeps, only %u CPU tick(s) -> still on L%d\n",
            me, proc_get_cpu_ticks(me), proc_get_level(me));
    return 0;
}

//ipc

static int consumer(void *arg)
{
    (void)arg;
    message_t m;
    uint32_t sum = 0;
    kprintf("[consumer] pid %d waiting for messages (mailbox empty -> BLOCKED)\n", proc_getpid());
    for (;;) {
        ipc_recv(&m);
        if (m.tag == TAG_DONE)
            break;
        sum += m.value;
        kprintf("[consumer] got value %u from pid %d (sent t=%u, received t=%u)\n",
                m.value, m.from, m.sent_tick, timer_ticks());
    }
    kprintf("[consumer] DONE message received, sum = %u\n", sum);
    return (int)sum;
}

static int producer(void *arg)
{
    pid_t to = (pid_t)arg;
    for (uint32_t i = 1; i <= 5; i++) {
        int rc = ipc_send(to, TAG_DATA, i * i);
        kprintf("[producer] send(%u) -> pid %d : %s\n", i * i, to, ipc_strerror(rc));
        proc_sleep(5);
    }
    ipc_send(to, TAG_DONE, 0);
    return 0;
}

//memory

static int mem_user(void *arg)
{
    (void)arg;
    static const uint32_t sizes[6] = { 24, 100, 1000, 3000, 9000, 40000 };
    void *blk[6];
    pid_t me = proc_getpid();

    kprintf("[mem] pid %d allocates 6 blocks from the buddy heap:\n", me);
    for (int i = 0; i < 6; i++) {
        blk[i] = kmalloc(sizes[i]);
        kprintf("   kmalloc(%5u) -> %p   buddy block %6u B\n",
                sizes[i], blk[i], heap_block_size(blk[i]));
    }
    kfree(blk[1]);
    kfree(blk[3]);
    kprintf("[mem] freed 2 blocks; leaking the other 4 on purpose (%u B still owned, incl. mailbox)\n",
            heap_usage_of(me));
    kprintf("[mem] exiting - the reaper must return the stack and the leaked blocks\n");
    return 0;
}

//aging 

static int burst_job(void *arg)
{
    (void)arg;
    pid_t me = proc_getpid();
    volatile uint32_t acc = 0;
    while (proc_get_cpu_ticks(me) < 1)         // 1 tick then exit
        acc++;
    return 0;
}

static int flood(void *arg)
{
    uint32_t duration = (uint32_t)arg;
    uint32_t end = timer_ticks() + duration;
    int spawned = 0;
    while ((int32_t)(end - timer_ticks()) > 0) {
        pid_t j = proc_create("burst", burst_job, NULL, 0);
        if (j > 0) {
            proc_set_flags(j, PF_QUIET | PF_NOTRACE);
            spawned++;
        }
        proc_sleep(1);
    }
    kprintf("[flood] stopped after %u ticks: %d short L0 jobs kept the CPU busy\n",
            duration, spawned);
    return 0;
}

static int lowly(void *arg)
{
    uint32_t born = (uint32_t)arg;
    proc_info_t me;
    proc_info(proc_getpid(), &me);
    kprintf("[lowly] pid %d finally ran after waiting %u ticks; aging promoted it %u time(s), "
            "now on L%d\n", me.pid, timer_ticks() - born, me.promotions, me.level);
    return 0;
}

static int worker(void *arg)
{
    (void)arg;
    pid_t me = proc_getpid();
    uint32_t start = timer_ticks(), next = start + 200;
    volatile uint32_t acc = 0;
    kprintf("[worker] pid %d: CPU-bound for 20 s - try `suspend %d`, `resume %d`, `kill %d`\n",
            me, me, me, me);
    while ((int32_t)(timer_ticks() - (start + 2000)) < 0) {
        for (uint32_t i = 0; i < 5000; i++)
            acc += i;
        if ((int32_t)(timer_ticks() - next) >= 0) {
            kprintf("[worker] pid %d alive: %u CPU ticks so far, now on L%d\n",
                    me, proc_get_cpu_ticks(me), proc_get_level(me));
            next += 200;
        }
    }
    kprintf("[worker] pid %d finished after 20 s\n", me);
    return 0;
}

static int listener(void *arg)
{
    (void)arg;
    pid_t me = proc_getpid();
    message_t m;
    kprintf("[listener] pid %d is BLOCKED waiting for mail - try `send %d 42`, `send %d 0` stops it\n",
            me, me, me);
    for (;;) {
        ipc_recv(&m);
        if (m.value == 0)
            break;
        kprintf("[listener] got %u from pid %d (waited in BLOCKED, woke up READY)\n", m.value, m.from);
    }
    kprintf("[listener] value 0 received - exiting\n");
    return 0;
}

static uint32_t divide_by(uint32_t divisor)
{
    uint32_t q;
    __asm__ volatile ("xorl %%edx, %%edx\n\tdivl %1" : "=a"(q) : "r"(divisor), "a"(100u) : "edx");
    return q;
}

static int divide_by_zero(void *arg)
{
    (void)arg;
    kprintf("[divzero] pid %d is about to divide by zero...\n", proc_getpid());
    uint32_t r = divide_by(0);
    kprintf("[divzero] unreachable: %u\n", r);
    return 0;
}

static int recurse(int depth)
{
    volatile uint8_t frame[240];
    if (depth > 100000)                       
        return 0;
    for (int i = 0; i < 240; i++)
        frame[i] = (uint8_t)depth;
    if (depth % 8 == 0)
        kprintf("[deeprec] depth %d, ~%u B of stack in use\n", depth, (uint32_t)depth * 260u);
    proc_sleep(1);                            
    return recurse(depth + 1) + frame[depth % 240];
}

static int deep_recursion(void *arg)
{
    (void)arg;
    kprintf("[deeprec] pid %d recursing without limit (stack is %u B)\n", proc_getpid(), STACK_SIZE);
    return recurse(1);
}


static void start(const char *name, proc_entry_t fn, void *arg, int level)
{
    pid_t pid = proc_create(name, fn, arg, level);
    if (pid < 0)
        kprintf("[demo] could not create '%s': %s\n", name, proc_strerror(pid));
}

static void run_cpu(void) { start("cpu-1", cpu_bound, (void *)1, 0); start("cpu-2", cpu_bound, (void *)2, 0); }
static void run_io(void)  { start("io", io_bound, NULL, 0); }
static void run_mix(void) { run_cpu(); run_io(); }

static void run_ipc(void)
{
    pid_t c = proc_create("consumer", consumer, NULL, 0);
    if (c < 0) { kprintf("[demo] cannot create consumer\n"); return; }
    start("producer", producer, (void *)c, 1);
}

static void run_mem(void) { start("memhog", mem_user, NULL, 0); }

static void run_aging(void)
{
    if (sched_get_aging())
        kprintf("[demo] aging ON (%u ticks): 'flood' keeps L0 busy for 300 ticks while 'lowly'\n"
                "       waits on L3 - watch aging lift it. Compare with `aging off`.\n",
                sched_get_aging());
    else
        kprintf("[demo] aging OFF: 'flood' keeps L0 busy for 300 ticks; 'lowly' on L3 should\n"
                "       starve until the flood stops. `aging on` restores the default.\n");
    start("lowly", lowly, (void *)timer_ticks(), SCHED_LEVELS - 1);
    start("flood", flood, (void *)300, 0);
}

static void run_worker(void)   { start("worker", worker, NULL, 1); }
static void run_listener(void) { start("listener", listener, NULL, 0); }
static void run_fault(void)    { start("divzero", divide_by_zero, NULL, 1); }
static void run_overflow(void) { start("deeprec", deep_recursion, NULL, 1); }

typedef struct demo { const char *name; void (*run)(void); const char *what; } demo_t;

static const demo_t demos[] = {
    { "cpu",      run_cpu,      "2 CPU-bound processes, MLFQ demotes them L0 -> L3" },
    { "io",       run_io,       "interactive process (bursts + sleeps) stays on L0" },
    { "mix",      run_mix,      "cpu + io together" },
    { "ipc",      run_ipc,      "producer/consumer with blocking mailbox receive" },
    { "mem",      run_mem,      "buddy allocations, leak, reclaim at termination" },
    { "aging",    run_aging,    "starvation vs. aging (use `aging off` to compare)" },
    { "worker",   run_worker,   "20 s CPU-bound process to suspend / resume / kill" },
    { "listener", run_listener, "BLOCKED until you `send` it a message" },
    { "fault",    run_fault,    "divide by zero kills only the faulting process" },
    { "overflow", run_overflow, "runaway recursion caught by the stack guard band" },
};

void demo_list(void)
{
    kprintf("demos (start with `run <name>`):\n");
    for (unsigned i = 0; i < sizeof(demos) / sizeof(demos[0]); i++)
        kprintf("  %-9s %s\n", demos[i].name, demos[i].what);
}

int demo_run(const char *name)
{
    for (unsigned i = 0; i < sizeof(demos) / sizeof(demos[0]); i++) {
        if (strcmp(name, demos[i].name) == 0) {
            demos[i].run();
            return 0;
        }
    }
    return -1;
}
