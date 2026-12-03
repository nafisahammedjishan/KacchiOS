//2203170
#ifndef PSTATE_H
#define PSTATE_H

#include "types.h"

typedef enum {
    PS_FREE = 0,         
    PS_READY,            
    PS_CURRENT,      
    PS_TERMINATED,       
    PS_BLOCKED,        
    PS_SLEEPING,    
    PS_SUSPENDED,      
    PS_COUNT
} pstate_t;

#define PS_OK            0
#define PS_ERR_ILLEGAL  (-20)

struct pcb;

int         ps_transition(struct pcb *p, pstate_t to);
int         ps_is_legal(pstate_t from, pstate_t to);
const char *ps_name(pstate_t s);

int   proc_suspend(int32_t pid);           // READY/CURRENT -> SUSPENDED
int   proc_resume(int32_t pid);            // SUSPENDED -> READY  
void  proc_sleep(uint32_t ticks);          // CURRENT -> SLEEPING (-> READY)
void  proc_sleep_ms(uint32_t ms);
int   proc_block_current(void);            // IRQs off: CURRENT -> BLOCKED  
int   proc_unblock(struct pcb *p);         // IRQs off: BLOCKED -> READY 
void  proc_wake_sleeper(struct pcb *p);    // IRQs off: SLEEPING -> READY 

void     ps_trace_dump(void);
void     ps_trace_clear(void);
uint32_t ps_transition_count(pstate_t from, pstate_t to);
uint32_t ps_illegal_count(void);

#endif
