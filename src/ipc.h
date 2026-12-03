//2203170
#ifndef IPC_H
#define IPC_H

#include "process.h"

typedef struct message {
    pid_t    from;
    uint32_t tag;            
    uint32_t value;
    uint32_t sent_tick;
} message_t;

typedef struct mailbox {
    message_t ring[MBOX_CAPACITY];
    uint8_t   head;        
    uint8_t   count;
    uint8_t   peak;         
    uint8_t   reserved;
    uint32_t  delivered;    
    uint32_t  rejected;    
} mailbox_t;

#define IPC_OK           0
#define IPC_ERR_NOPROC  (-30)
#define IPC_ERR_FULL    (-31)
#define IPC_ERR_EMPTY   (-32)
#define IPC_ERR_PERM    (-33)

struct mailbox *ipc_mailbox_create(pid_t owner);
int  ipc_send(pid_t to, uint32_t tag, uint32_t value);
int  ipc_recv(message_t *out);            
int  ipc_try_recv(message_t *out);     
int  ipc_pending(pid_t pid);             
const char *ipc_strerror(int err);
void ipc_report(void);

#endif
