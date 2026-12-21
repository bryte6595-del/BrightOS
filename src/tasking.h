#ifndef BRIGHTOS_TASKING_H
#define BRIGHTOS_TASKING_H

typedef unsigned int task_u32;
typedef void (*task_entry_t)(void);
typedef int (*task_user_cleanup_t)(int address_space_id, void *context);

void tasking_init(void);
int task_create(task_entry_t entry);
int task_create_user(task_u32 entry, task_u32 user_stack,
                    int address_space_id);
int task_create_user_owned(task_u32 entry, task_u32 user_stack,
                           int address_space_id,
                           task_user_cleanup_t cleanup, void *context);
void tasking_terminate_current(void);
void tasking_user_fault_current(void);
int tasking_current_space_id(void);
task_u32 tasking_user_exit_count(void);
task_u32 tasking_user_fault_count(void);
void task_yield(void);
void *tasking_preempt(void *frame_pointer);
int tasking_self_test(void);
int tasking_start_background(void);
task_u32 tasking_count(void);
task_u32 tasking_current_id(void);
task_u32 tasking_heartbeat(void);

#endif
