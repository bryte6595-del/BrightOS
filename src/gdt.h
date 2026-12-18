#ifndef BRIGHTOS_GDT_H
#define BRIGHTOS_GDT_H

#define GDT_KERNEL_CODE_SELECTOR 0x08u
#define GDT_KERNEL_DATA_SELECTOR 0x10u
#define GDT_USER_CODE_SELECTOR   0x1Bu
#define GDT_USER_DATA_SELECTOR   0x23u
#define GDT_TSS_SELECTOR         0x28u

void gdt_init(void);
void gdt_set_kernel_stack(unsigned int stack_top);
void gdt_reset_kernel_stack(void);
unsigned int gdt_get_kernel_stack(void);
int gdt_self_test(void);
unsigned int gdt_self_test_status(void);

#endif
