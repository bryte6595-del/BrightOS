#ifndef BRIGHTOS_PROCESS_H
#define BRIGHTOS_PROCESS_H

/* Load a static ELF32 executable from the FAT16 root and schedule it in Ring 3. */
int process_exec(const char *name);

#endif
