#ifndef BRIGHTOS_FAT16_H
#define BRIGHTOS_FAT16_H

typedef unsigned char fat16_u8;
typedef unsigned int fat16_u32;

typedef struct fat16_file {
    char name[13];
    fat16_u32 size;
    fat16_u32 first_cluster;
} fat16_file_t;

int fat16_mount(void);
int fat16_is_mounted(void);
int fat16_list_root(char *output, fat16_u32 capacity);
int fat16_find_root(const char *name, fat16_file_t *file);
int fat16_write_root_file(const char *name, const fat16_u8 *data,
                          fat16_u32 size);
int fat16_create_root_directory(const char *name);
int fat16_list_directory(const char *name, char *output,
                         fat16_u32 capacity);
int fat16_find_directory_file(const char *directory, const char *name,
                              fat16_file_t *file);
int fat16_read_file(const fat16_file_t *file, fat16_u8 *buffer,
                    fat16_u32 capacity, fat16_u32 *bytes_read);

#endif
