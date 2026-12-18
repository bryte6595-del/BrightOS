#ifndef BRIGHTOS_TASKING_H
#define BRIGHTOS_TASKING_H

typedef unsigned int task_u32;
typedef void (*task_entry_t)(void);

void tasking_init(void);
int task_create(task_entry_t entry);
void task_yield(void);
void *tasking_preempt(void *frame_pointer);
int tasking_self_test(void);
int tasking_start_background(void);
task_u32 tasking_count(void);
task_u32 tasking_current_id(void);
task_u32 tasking_heartbeat(void);

#endif
