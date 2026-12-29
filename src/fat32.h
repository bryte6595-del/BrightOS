#ifndef BRIGHTOS_FAT32_H
#define BRIGHTOS_FAT32_H
typedef unsigned char fat32_u8;
typedef unsigned int fat32_u32;
typedef struct fat32_file {
    char name[256];
    fat32_u32 size;
    fat32_u32 first_cluster;
} fat32_file_t;
int fat32_mount(void);
int fat32_is_mounted(void);
int fat32_list_root(char *output, fat32_u32 capacity);
int fat32_find_root(const char *name, fat32_file_t *file);
int fat32_find_path(const char *path, fat32_file_t *file);
int fat32_create_root_directory(const char *name);
int fat32_list_directory(const char *name, char *output, fat32_u32 capacity);
int fat32_create_directory(const char *path);
int fat32_list_path(const char *path, char *output, fat32_u32 capacity);
int fat32_remove_directory(const char *path);
int fat32_rename_path(const char *old_path, const char *new_path);
int fat32_move_path(const char *old_path, const char *new_path);
int fat32_delete_path_file(const char *path);
int fat32_write_root_file(const char *name, const fat32_u8 *data,
                          fat32_u32 size);
int fat32_read_file(const fat32_file_t *file, fat32_u8 *buffer,
                    fat32_u32 capacity, fat32_u32 *bytes_read);
#endif
