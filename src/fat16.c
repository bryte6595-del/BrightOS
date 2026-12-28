/*
 * BrightOS FAT16 filesystem.
 * Supports root 8.3 file reads/creation and empty subdirectory creation/listing.
 */

#include "fat16.h"
#include "blockdev.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define FAT16_SECTOR_SIZE 512u
#define FAT16_ROOT_ENTRY_SIZE 32u
#define FAT16_END_OF_DIR 0x00u
#define FAT16_DELETED 0xE5u
#define FAT16_ATTR_VOLUME 0x08u
#define FAT16_ATTR_DIRECTORY 0x10u
#define FAT16_ATTR_LONG_NAME 0x0Fu
#define FAT16_EOC_MIN 0xFFF8u
#define FAT16_BAD_CLUSTER 0xFFF7u
#define FAT16_WRITE_MAX_CLUSTERS 128u

static int mounted;
static u32 sectors_per_cluster;
static u32 reserved_sectors;
static u32 fat_count;
static u32 sectors_per_fat;
static u32 root_entry_count;
static u32 root_dir_sectors;
static u32 first_root_sector;
static u32 first_data_sector;
static u32 total_sectors;
static u32 cluster_count;
static u32 volume_start_lba;
static u32 volume_sector_count;

static u8 sector_buffer[FAT16_SECTOR_SIZE];
static u16 write_clusters[FAT16_WRITE_MAX_CLUSTERS];

static u16 read_u16(const u8 *bytes);
static u32 read_u32(const u8 *bytes);

static int bpb_header_valid(const u8 *sector)
{
    u32 total = read_u16(&sector[19]) != 0u ?
                read_u16(&sector[19]) : read_u32(&sector[32]);
    u32 cluster_sectors = sector[13];

    return sector[510] == 0x55u && sector[511] == 0xAAu &&
           read_u16(&sector[11]) == FAT16_SECTOR_SIZE &&
           cluster_sectors != 0u &&
           (cluster_sectors & (cluster_sectors - 1u)) == 0u &&
           read_u16(&sector[14]) != 0u && sector[16] != 0u &&
           read_u16(&sector[17]) != 0u && read_u16(&sector[22]) != 0u &&
           total != 0u;
}

static u16 read_u16(const u8 *bytes)
{
    return (u16)((u16)bytes[0] | ((u16)bytes[1] << 8));
}

static u32 read_u32(const u8 *bytes)
{
    return (u32)bytes[0] |
           ((u32)bytes[1] << 8) |
           ((u32)bytes[2] << 16) |
           ((u32)bytes[3] << 24);
}

static char upper_ascii(char character)
{
    if (character >= 'a' && character <= 'z') {
        return (char)(character - 'a' + 'A');
    }
    return character;
}

static int append_char(char *output, u32 capacity, u32 *length, char value)
{
    if (*length + 1u >= capacity) {
        return 0;
    }
    output[(*length)++] = value;
    output[*length] = '\0';
    return 1;
}

static void format_name(const u8 *entry, char output[13])
{
    u32 index = 0u;
    u32 name_index;

    for (name_index = 0u; name_index < 8u && entry[name_index] != ' ';
         ++name_index) {
        output[index++] = (char)entry[name_index];
    }

    if (entry[8] != ' ') {
        output[index++] = '.';
        for (name_index = 8u; name_index < 11u && entry[name_index] != ' ';
             ++name_index) {
            output[index++] = (char)entry[name_index];
        }
    }

    output[index] = '\0';
}

static int is_regular_file(const u8 *entry)
{
    if (entry[0] == FAT16_END_OF_DIR || entry[0] == FAT16_DELETED) {
        return 0;
    }
    if (entry[11] == FAT16_ATTR_LONG_NAME ||
        (entry[11] & FAT16_ATTR_VOLUME) != 0u ||
        (entry[11] & FAT16_ATTR_DIRECTORY) != 0u) {
        return 0;
    }
    return 1;
}

static int make_short_name(const char *name, u8 output[11])
{
    u32 base_length = 0u;
    u32 extension_length = 0u;
    u32 index = 0u;

    while (index < 11u) {
        output[index++] = (u8)' ';
    }

    index = 0u;
    while (name[index] != '\0' && name[index] != '.') {
        if (base_length >= 8u) {
            return 0;
        }
        output[base_length++] = (u8)upper_ascii(name[index++]);
    }

    if (name[index] == '.') {
        ++index;
        while (name[index] != '\0') {
            if (extension_length >= 3u) {
                return 0;
            }
            output[8u + extension_length++] =
                (u8)upper_ascii(name[index++]);
        }
    }

    return base_length > 0u;
}

static int read_fat_entry(u32 cluster, u16 *next_cluster)
{
    u32 byte_offset = cluster * 2u;
    u32 fat_sector_index = byte_offset / FAT16_SECTOR_SIZE;
    u32 entry_offset = byte_offset % FAT16_SECTOR_SIZE;
    u32 fat_sector = reserved_sectors + fat_sector_index;

    if (fat_sector_index >= sectors_per_fat || fat_sector >= total_sectors ||
        !blockdev_read_sector(volume_start_lba + fat_sector, sector_buffer)) {
        return 0;
    }

    *next_cluster = read_u16(&sector_buffer[entry_offset]);
    return 1;
}

int fat16_mount(void)
{
    u32 bytes_per_sector;
    u32 total16;
    u32 total32;
    u32 data_sectors;
    u32 fat_entries;

    mounted = 0;
    volume_start_lba = 0u;
    volume_sector_count = blockdev_sector_count();
    if (!blockdev_is_present() || !blockdev_read_sector(0u, sector_buffer)) {
        return 0;
    }

    /*
     * Accept a FAT16 superfloppy first. Otherwise inspect the four primary
     * MBR entries for a FAT16 partition and mount its volume boot sector.
     */
    if (!bpb_header_valid(sector_buffer)) {
        u8 mbr_sector[FAT16_SECTOR_SIZE];
        u32 index;
        int found_partition = 0;

        if (sector_buffer[510] != 0x55u || sector_buffer[511] != 0xAAu) {
            return 0;
        }
        for (index = 0u; index < FAT16_SECTOR_SIZE; ++index) {
            mbr_sector[index] = sector_buffer[index];
        }

        for (index = 0u; index < 4u; ++index) {
            const u8 *partition = &mbr_sector[446u + index * 16u];
            u8 type = partition[4];
            u32 start = read_u32(&partition[8]);
            u32 count = read_u32(&partition[12]);

            if ((type != 0x04u && type != 0x06u && type != 0x0Eu) ||
                start == 0u || count == 0u ||
                start > blockdev_sector_count() ||
                count > blockdev_sector_count() - start) {
                continue;
            }

            if (blockdev_read_sector(start, sector_buffer) &&
                bpb_header_valid(sector_buffer)) {
                volume_start_lba = start;
                volume_sector_count = count;
                found_partition = 1;
                break;
            }
        }

        if (!found_partition) {
            return 0;
        }
    }

    bytes_per_sector = read_u16(&sector_buffer[11]);
    sectors_per_cluster = sector_buffer[13];
    reserved_sectors = read_u16(&sector_buffer[14]);
    fat_count = sector_buffer[16];
    root_entry_count = read_u16(&sector_buffer[17]);
    total16 = read_u16(&sector_buffer[19]);
    sectors_per_fat = read_u16(&sector_buffer[22]);
    total32 = read_u32(&sector_buffer[32]);

    total_sectors = total16 != 0u ? total16 : total32;

    if (bytes_per_sector != FAT16_SECTOR_SIZE ||
        sectors_per_cluster == 0u ||
        (sectors_per_cluster & (sectors_per_cluster - 1u)) != 0u ||
        reserved_sectors == 0u || fat_count == 0u ||
        root_entry_count == 0u || sectors_per_fat == 0u ||
        total_sectors == 0u) {
        return 0;
    }

    root_dir_sectors =
        (root_entry_count * FAT16_ROOT_ENTRY_SIZE +
         (FAT16_SECTOR_SIZE - 1u)) / FAT16_SECTOR_SIZE;

    first_root_sector = reserved_sectors + fat_count * sectors_per_fat;
    first_data_sector = first_root_sector + root_dir_sectors;

    if (first_data_sector >= total_sectors ||
        total_sectors > volume_sector_count) {
        return 0;
    }

    data_sectors = total_sectors - first_data_sector;
    cluster_count = data_sectors / sectors_per_cluster;

    /* FAT16 cluster-count range, excluding FAT12 and FAT32 volumes. */
    if (cluster_count < 4085u || cluster_count >= 65525u) {
        return 0;
    }

    fat_entries = (sectors_per_fat * FAT16_SECTOR_SIZE) / 2u;
    if (fat_entries < cluster_count + 2u) {
        return 0;
    }

    mounted = 1;
    return 1;
}

int fat16_is_mounted(void)
{
    return mounted;
}

int fat16_list_root(char *output, fat16_u32 capacity)
{
    u32 sector_index;
    u32 length = 0u;
    int file_count = 0;

    if (!mounted || output == (char *)0 || capacity == 0u) {
        return -1;
    }

    output[0] = '\0';

    for (sector_index = 0u; sector_index < root_dir_sectors; ++sector_index) {
        u32 entry_index;

        if (!blockdev_read_sector(volume_start_lba + first_root_sector + sector_index,
                              sector_buffer)) {
            return -1;
        }

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            const u8 *entry =
                &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
            char name[13];
            u32 name_index;

            if (entry[0] == FAT16_END_OF_DIR) {
                return file_count;
            }
            if (entry[0] == FAT16_DELETED ||
                entry[11] == FAT16_ATTR_LONG_NAME ||
                (entry[11] & FAT16_ATTR_VOLUME) != 0u) {
                continue;
            }

            format_name(entry, name);
            for (name_index = 0u; name[name_index] != '\0'; ++name_index) {
                if (!append_char(output, capacity, &length, name[name_index])) {
                    return -1;
                }
            }
            if ((entry[11] & FAT16_ATTR_DIRECTORY) != 0u &&
                !append_char(output, capacity, &length, '/')) {
                return -1;
            }
            if (!append_char(output, capacity, &length, '\n')) {
                return -1;
            }
            ++file_count;
        }
    }

    return file_count;
}

int fat16_find_root(const char *name, fat16_file_t *file)
{
    u8 short_name[11];
    u32 sector_index;

    if (!mounted || name == (const char *)0 ||
        file == (fat16_file_t *)0 || !make_short_name(name, short_name)) {
        return 0;
    }

    for (sector_index = 0u; sector_index < root_dir_sectors; ++sector_index) {
        u32 entry_index;

        if (!blockdev_read_sector(volume_start_lba + first_root_sector + sector_index,
                              sector_buffer)) {
            return -1;
        }

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            const u8 *entry =
                &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];

            if (entry[0] == FAT16_END_OF_DIR) {
                return 0;
            }
            if (!is_regular_file(entry)) {
                continue;
            }

            {
                u32 index;
                int matches = 1;
                for (index = 0u; index < 11u; ++index) {
                    if (entry[index] != short_name[index]) {
                        matches = 0;
                        break;
                    }
                }

                if (matches) {
                    format_name(entry, file->name);
                    file->first_cluster = read_u16(&entry[26]);
                    file->size = read_u32(&entry[28]);
                    return 1;
                }
            }
        }
    }

    return 0;
}

static int write_fat_entry(u32 cluster, u16 value)
{
    u32 fat_index;
    u32 byte_offset = cluster * 2u;
    u32 sector_index = byte_offset / FAT16_SECTOR_SIZE;
    u32 entry_offset = byte_offset % FAT16_SECTOR_SIZE;

    if (sector_index >= sectors_per_fat) {
        return 0;
    }

    for (fat_index = 0u; fat_index < fat_count; ++fat_index) {
        u32 relative_lba = reserved_sectors +
                           fat_index * sectors_per_fat + sector_index;
        u32 absolute_lba = volume_start_lba + relative_lba;

        if (relative_lba >= total_sectors ||
            !blockdev_read_sector(absolute_lba, sector_buffer)) {
            return 0;
        }

        sector_buffer[entry_offset] = (u8)(value & 0xFFu);
        sector_buffer[entry_offset + 1u] = (u8)(value >> 8);
        if (!blockdev_write_sector(absolute_lba, sector_buffer)) {
            return 0;
        }
    }

    return 1;
}



/*
 * Delete a regular file from the FAT16 root directory.
 * Validate the complete cluster chain before changing on-disk metadata.
 */
/*
 * Delete a regular file from the FAT16 root directory.
 *
 * The FAT reader shares sector_buffer with directory operations. Preserve the
 * directory location and first cluster before reading the FAT, and re-read the
 * directory sector before marking the entry deleted. This prevents a FAT read
 * from accidentally replacing the directory data held in the shared buffer.
 *
 * Deletion is deliberately bounded to the same 128-cluster limit as writes.
 * Refuse malformed, cyclic, free, reserved, or bad-cluster chains before
 * changing on-disk metadata.
 */
int fat16_delete_root_file(const char *name)
{
    u8 short_name[11];
    u32 sector_index;

    if (!mounted || name == (const char *)0 ||
        !make_short_name(name, short_name)) return 0;

    for (sector_index = 0u; sector_index < root_dir_sectors; ++sector_index) {
        u32 entry_index;
        u32 directory_lba = volume_start_lba + first_root_sector + sector_index;

        if (!blockdev_read_sector(directory_lba, sector_buffer)) return 0;

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            u8 *entry = &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
            u32 index;
            u32 first_cluster;
            u32 file_size;
            u32 cluster_bytes;
            u32 required_clusters;
            u32 cluster;
            u32 chain_count = 0u;
            u32 entry_offset = entry_index * FAT16_ROOT_ENTRY_SIZE;
            int matches = 1;

            if (entry[0] == FAT16_END_OF_DIR) return 0;
            if (!is_regular_file(entry)) continue;

            for (index = 0u; index < 11u; ++index) {
                if (entry[index] != short_name[index]) {
                    matches = 0;
                    break;
                }
            }
            if (!matches) continue;

            first_cluster = read_u16(&entry[26]);
            file_size = read_u32(&entry[28]);
            cluster_bytes = sectors_per_cluster * FAT16_SECTOR_SIZE;
            required_clusters = file_size == 0u ? 0u :
                (file_size + cluster_bytes - 1u) / cluster_bytes;
            if (required_clusters > FAT16_WRITE_MAX_CLUSTERS ||
                (file_size != 0u && first_cluster == 0u)) return 0;
            cluster = first_cluster;

            /* Collect and validate the complete chain before any writes. */
            while (cluster != 0u) {
                u16 next_cluster;

                if (chain_count >= FAT16_WRITE_MAX_CLUSTERS ||
                    cluster < 2u || cluster >= cluster_count + 2u ||
                    !read_fat_entry(cluster, &next_cluster) ||
                    next_cluster == 0u || next_cluster == 1u ||
                    next_cluster == FAT16_BAD_CLUSTER) {
                    return 0;
                }

                write_clusters[chain_count++] = (u16)cluster;

                if (next_cluster >= FAT16_EOC_MIN) {
                    cluster = 0u;
                } else {
                    if (next_cluster < 2u ||
                        next_cluster >= cluster_count + 2u) return 0;
                    cluster = next_cluster;
                }
            }

            if (chain_count < required_clusters) return 0;

            /* Re-read and verify the directory entry after FAT inspection. */
            if (!blockdev_read_sector(directory_lba, sector_buffer)) return 0;
            entry = &sector_buffer[entry_offset];
            if (!is_regular_file(entry) ||
                read_u16(&entry[26]) != first_cluster) return 0;
            for (index = 0u; index < 11u; ++index) {
                if (entry[index] != short_name[index]) return 0;
            }

            entry[0] = FAT16_DELETED;
            if (!blockdev_write_sector(directory_lba, sector_buffer)) return 0;

            /* A failed FAT update can leak space, but cannot leave a live
             * directory entry pointing at clusters that were already freed. */
            for (index = 0u; index < chain_count; ++index) {
                if (!write_fat_entry(write_clusters[index], 0u)) return 0;
            }
            if (chain_count > 1u) {
                serial_write("BRIGHTOS_FAT16_DELETE_MULTICLUSTER_OK\n");
            }
            return 1;
        }
    }
    return 0;
}

/* Batch allocated-chain metadata updates into one write per affected FAT sector. */
static int write_cluster_chain(const u16 *clusters, u32 count, int clear)
{
    u32 first_sector;
    u32 last_sector;
    u32 fat_index;

    if (count == 0u) return 1;
    first_sector = ((u32)clusters[0] * 2u) / FAT16_SECTOR_SIZE;
    last_sector = ((u32)clusters[count - 1u] * 2u) / FAT16_SECTOR_SIZE;
    if (last_sector >= sectors_per_fat) return 0;

    for (fat_index = 0u; fat_index < fat_count; ++fat_index) {
        u32 sector_index;
        for (sector_index = first_sector; sector_index <= last_sector; ++sector_index) {
            u32 relative_lba = reserved_sectors + fat_index * sectors_per_fat + sector_index;
            u32 absolute_lba = volume_start_lba + relative_lba;
            u32 index;

            if (relative_lba >= total_sectors ||
                !blockdev_read_sector(absolute_lba, sector_buffer)) return 0;

            for (index = 0u; index < count; ++index) {
                u32 cluster = clusters[index];
                u32 byte_offset = cluster * 2u;
                u32 entry_sector = byte_offset / FAT16_SECTOR_SIZE;
                u32 entry_offset = byte_offset % FAT16_SECTOR_SIZE;
                u16 value;

                if (entry_sector != sector_index) continue;
                if (clear) value = 0u;
                else value = index + 1u < count ? clusters[index + 1u] : FAT16_EOC_MIN;
                sector_buffer[entry_offset] = (u8)(value & 0xFFu);
                sector_buffer[entry_offset + 1u] = (u8)(value >> 8);
            }
            if (!blockdev_write_sector(absolute_lba, sector_buffer)) return 0;
        }
    }
    return 1;
}

int fat16_write_root_file(const char *name, const fat16_u8 *data,
                         fat16_u32 size)
{
    u8 short_name[11];
    fat16_file_t existing_file;
    u32 cluster_bytes;
    u32 required_clusters;
    u32 found_clusters = 0u;
    u32 cluster;
    u32 sector_index;
    u32 slot_lba = 0u;
    u32 slot_offset = 0u;
    u32 data_offset = 0u;
    u32 remaining = size;
    int slot_found = 0;
    int existing;
    u32 index;

    if (!mounted || name == (const char *)0 ||
        (size != 0u && data == (const fat16_u8 *)0) ||
        !make_short_name(name, short_name)) {
        return 0;
    }

    for (index = 0u; index < 11u; ++index) {
        u8 character = short_name[index];
        if (character != (u8)' ' &&
            !((character >= (u8)'A' && character <= (u8)'Z') ||
              (character >= (u8)'0' && character <= (u8)'9') ||
              character == (u8)'_' || character == (u8)'-')) {
            return 0;
        }
    }

    existing = fat16_find_root(name, &existing_file);
    if (existing < 0) {
        return 0;
    }

    /*
     * Reuse an existing file's directory slot when replacing it. New data is
     * allocated separately and published only after all writes succeed, so
     * the old file remains readable until the replacement is committed.
     */
    for (sector_index = 0u; sector_index < root_dir_sectors && !slot_found;
         ++sector_index) {
        u32 entry_index;

        if (!blockdev_read_sector(volume_start_lba + first_root_sector +
                             sector_index, sector_buffer)) {
            return 0;
        }

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            u32 absolute_entry = sector_index *
                                 (FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE) +
                                 entry_index;
            const u8 *entry =
                &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
            int matches = 1;
            u32 name_index;

            if (absolute_entry >= root_entry_count ||
                entry[0] == FAT16_END_OF_DIR) {
                break;
            }
            if (entry[0] == FAT16_DELETED ||
                entry[11] == FAT16_ATTR_LONG_NAME ||
                (existing == 1 && !is_regular_file(entry))) {
                continue;
            }

            for (name_index = 0u; name_index < 11u; ++name_index) {
                if (entry[name_index] != short_name[name_index]) {
                    matches = 0;
                    break;
                }
            }
            if (matches && existing == 0) {
                return 0; /* A directory or non-regular entry already owns this name. */
            }
            if (matches && existing == 1) {
                slot_lba = volume_start_lba + first_root_sector + sector_index;
                slot_offset = entry_index * FAT16_ROOT_ENTRY_SIZE;
                slot_found = 1;
                break;
            }
            if (!matches && existing == 0 &&
                (entry[0] == FAT16_END_OF_DIR || entry[0] == FAT16_DELETED)) {
                slot_lba = volume_start_lba + first_root_sector + sector_index;
                slot_offset = entry_index * FAT16_ROOT_ENTRY_SIZE;
                slot_found = 1;
                break;
            }
        }

        if (existing == 0 && !slot_found) {
            for (entry_index = 0u;
                 entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
                 ++entry_index) {
                u32 absolute_entry = sector_index *
                    (FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE) + entry_index;
                const u8 *entry =
                    &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
                if (absolute_entry < root_entry_count &&
                    (entry[0] == FAT16_END_OF_DIR ||
                     entry[0] == FAT16_DELETED)) {
                    slot_lba = volume_start_lba + first_root_sector + sector_index;
                    slot_offset = entry_index * FAT16_ROOT_ENTRY_SIZE;
                    slot_found = 1;
                    break;
                }
            }
        }
    }

    if (!slot_found) {
        return 0;
    }

    cluster_bytes = sectors_per_cluster * FAT16_SECTOR_SIZE;
    if (size > FAT16_WRITE_MAX_CLUSTERS * cluster_bytes) {
        return 0;
    }
    required_clusters = size == 0u ? 0u :
                        (size + cluster_bytes - 1u) / cluster_bytes;
    if (required_clusters > FAT16_WRITE_MAX_CLUSTERS) {
        return 0;
    }

    /* Find the complete cluster set before changing on-disk metadata. */
    for (cluster = 2u; cluster < cluster_count + 2u &&
         found_clusters < required_clusters; ++cluster) {
        u16 current_value;
        if (!read_fat_entry(cluster, &current_value)) {
            return 0;
        }
        if (current_value == 0u) {
            write_clusters[found_clusters++] = (u16)cluster;
        }
    }
    if (found_clusters != required_clusters) {
        return 0;
    }

    /* Write data first. Unreferenced data in free clusters is harmless. */
    for (index = 0u; index < required_clusters; ++index) {
        u32 sector_in_cluster;
        for (sector_in_cluster = 0u;
             sector_in_cluster < sectors_per_cluster;
             ++sector_in_cluster) {
            u32 lba = first_data_sector +
                      ((u32)write_clusters[index] - 2u) *
                          sectors_per_cluster +
                      sector_in_cluster;
            u32 copy_count = remaining < FAT16_SECTOR_SIZE ?
                             remaining : FAT16_SECTOR_SIZE;
            u32 byte_index;

            if (lba >= total_sectors) {
                return 0;
            }
            for (byte_index = 0u; byte_index < FAT16_SECTOR_SIZE; ++byte_index) {
                sector_buffer[byte_index] = 0u;
            }
            for (byte_index = 0u; byte_index < copy_count; ++byte_index) {
                sector_buffer[byte_index] = data[data_offset + byte_index];
            }
            if (!blockdev_write_sector(volume_start_lba + lba, sector_buffer)) {
                return 0;
            }
            data_offset += copy_count;
            remaining -= copy_count;
        }
    }

    /* Link clusters in every FAT copy with grouped sector writes. */
    if (!write_cluster_chain(write_clusters, required_clusters, 0)) {
        (void)write_cluster_chain(write_clusters, required_clusters, 1);
        return 0;
    }

    /* Publish the directory entry last so partial data is not visible. */
    if (!blockdev_read_sector(slot_lba, sector_buffer)) {
        (void)write_cluster_chain(write_clusters, required_clusters, 1);
        return 0;
    }

    for (index = 0u; index < FAT16_ROOT_ENTRY_SIZE; ++index) {
        sector_buffer[slot_offset + index] = 0u;
    }
    for (index = 0u; index < 11u; ++index) {
        sector_buffer[slot_offset + index] = short_name[index];
    }
    sector_buffer[slot_offset + 11u] = 0x20u; /* Archive attribute. */
    if (required_clusters != 0u) {
        sector_buffer[slot_offset + 26u] = (u8)(write_clusters[0] & 0xFFu);
        sector_buffer[slot_offset + 27u] = (u8)(write_clusters[0] >> 8);
    }
    sector_buffer[slot_offset + 28u] = (u8)(size & 0xFFu);
    sector_buffer[slot_offset + 29u] = (u8)((size >> 8) & 0xFFu);
    sector_buffer[slot_offset + 30u] = (u8)((size >> 16) & 0xFFu);
    sector_buffer[slot_offset + 31u] = (u8)((size >> 24) & 0xFFu);

    if (!blockdev_write_sector(slot_lba, sector_buffer)) {
        (void)write_cluster_chain(write_clusters, required_clusters, 1);
        return 0;
    }

    /*
     * The directory entry now points at the complete replacement. Reclaim
     * the previous chain afterwards; a reclaim failure leaks space but cannot
     * make the newly committed file point at freed clusters.
     */
    if (existing == 1 && existing_file.first_cluster >= 2u &&
        existing_file.first_cluster < cluster_count + 2u) {
        u32 old_cluster = existing_file.first_cluster;
        u32 steps = 0u;
        while (steps++ < cluster_count && old_cluster >= 2u &&
               old_cluster < cluster_count + 2u) {
            u16 next_cluster;
            if (!read_fat_entry(old_cluster, &next_cluster)) {
                break;
            }
            if (!write_fat_entry(old_cluster, 0u)) {
                break;
            }
            if (next_cluster >= FAT16_EOC_MIN) {
                break;
            }
            if (next_cluster == FAT16_BAD_CLUSTER || next_cluster < 2u ||
                next_cluster >= cluster_count + 2u) {
                break;
            }
            old_cluster = next_cluster;
        }
    }

    return 1;
}

int fat16_create_root_directory(const char *name)
{
    u8 short_name[11];
    u32 slot_lba = 0u;
    u32 slot_offset = 0u;
    u32 slot_sector_index;
    u32 new_cluster = 0u;
    u32 index;
    int slot_found = 0;

    if (!mounted || name == (const char *)0 ||
        !make_short_name(name, short_name)) {
        serial_write("FAT16_MKDIR_FAIL_VALIDATE\n");
        return 0;
    }

    for (index = 0u; index < 11u; ++index) {
        u8 character = short_name[index];
        if (character != (u8)' ' &&
            !((character >= (u8)'A' && character <= (u8)'Z') ||
              (character >= (u8)'0' && character <= (u8)'9') ||
              character == (u8)'_' || character == (u8)'-')) {
            return 0;
        }
    }

    /* Find a free root slot and reject duplicate file or directory names. */
    for (slot_sector_index = 0u;
         slot_sector_index < root_dir_sectors && !slot_found;
         ++slot_sector_index) {
        u32 entry_index;

        if (!blockdev_read_sector(volume_start_lba + first_root_sector +
                             slot_sector_index, sector_buffer)) {
            serial_write("FAT16_MKDIR_FAIL_ROOT_READ\n");
            return 0;
        }

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            u32 absolute_entry = slot_sector_index *
                                 (FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE) +
                                 entry_index;
            const u8 *entry =
                &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];

            if (absolute_entry >= root_entry_count) {
                break;
            }
            if (entry[0] == FAT16_END_OF_DIR || entry[0] == FAT16_DELETED) {
                slot_lba = volume_start_lba + first_root_sector +
                           slot_sector_index;
                slot_offset = entry_index * FAT16_ROOT_ENTRY_SIZE;
                slot_found = 1;
                break;
            }

            if (entry[11] != FAT16_ATTR_LONG_NAME) {
                int matches = 1;
                for (index = 0u; index < 11u; ++index) {
                    if (entry[index] != short_name[index]) {
                        matches = 0;
                        break;
                    }
                }
                if (matches) {
                    serial_write("FAT16_MKDIR_FAIL_DUPLICATE\n");
                    return 0;
                }
            }
        }
    }

    if (!slot_found) {
        serial_write("FAT16_MKDIR_FAIL_NO_ROOT_SLOT\n");
        return 0;
    }

    /* Allocate one free cluster for the new directory. */
    for (index = 2u; index < cluster_count + 2u; ++index) {
        u16 value;
        if (!read_fat_entry(index, &value)) {
            serial_write("FAT16_MKDIR_FAIL_FAT_READ\n");
            return 0;
        }
        if (value == 0u) {
            new_cluster = index;
            break;
        }
    }
    if (new_cluster == 0u) {
        serial_write("FAT16_MKDIR_FAIL_NO_CLUSTER\n");
        return 0;
    }

    /* Initialize '.' and '..' in the first sector; clear the whole cluster. */
    {
        u32 sector_in_cluster;
        for (sector_in_cluster = 0u;
             sector_in_cluster < sectors_per_cluster;
             ++sector_in_cluster) {
            u32 byte_index;
            u32 lba = first_data_sector +
                      (new_cluster - 2u) * sectors_per_cluster +
                      sector_in_cluster;

            for (byte_index = 0u; byte_index < FAT16_SECTOR_SIZE; ++byte_index) {
                sector_buffer[byte_index] = 0u;
            }

            if (sector_in_cluster == 0u) {
                u32 entry_offset;
                for (byte_index = 0u; byte_index < 11u; ++byte_index) {
                    sector_buffer[byte_index] = (u8)' ';
                    sector_buffer[FAT16_ROOT_ENTRY_SIZE + byte_index] =
                        (u8)' ';
                }
                sector_buffer[0] = (u8)'.';
                sector_buffer[11] = FAT16_ATTR_DIRECTORY;
                sector_buffer[26] = (u8)(new_cluster & 0xFFu);
                sector_buffer[27] = (u8)(new_cluster >> 8);

                entry_offset = FAT16_ROOT_ENTRY_SIZE;
                sector_buffer[entry_offset] = (u8)'.';
                sector_buffer[entry_offset + 1u] = (u8)'.';
                sector_buffer[entry_offset + 11u] = FAT16_ATTR_DIRECTORY;
                /* Parent is the FAT16 root directory, represented by cluster 0. */
            }

            if (lba >= total_sectors ||
                !blockdev_write_sector(volume_start_lba + lba, sector_buffer)) {
                serial_write("FAT16_MKDIR_FAIL_CLUSTER_WRITE\n");
                return 0;
            }
        }
    }

    if (!write_fat_entry(new_cluster, FAT16_EOC_MIN)) {
        serial_write("FAT16_MKDIR_FAIL_FAT_WRITE\n");
        (void)write_fat_entry(new_cluster, 0u);
        return 0;
    }
    if (!blockdev_read_sector(slot_lba, sector_buffer)) {
        serial_write("FAT16_MKDIR_FAIL_ROOT_REREAD\n");
        (void)write_fat_entry(new_cluster, 0u);
        return 0;
    }

    for (index = 0u; index < FAT16_ROOT_ENTRY_SIZE; ++index) {
        sector_buffer[slot_offset + index] = 0u;
    }
    for (index = 0u; index < 11u; ++index) {
        sector_buffer[slot_offset + index] = short_name[index];
    }
    sector_buffer[slot_offset + 11u] = FAT16_ATTR_DIRECTORY;
    sector_buffer[slot_offset + 26u] = (u8)(new_cluster & 0xFFu);
    sector_buffer[slot_offset + 27u] = (u8)(new_cluster >> 8);

    if (!blockdev_write_sector(slot_lba, sector_buffer)) {
        serial_write("FAT16_MKDIR_FAIL_ROOT_WRITE\n");
        (void)write_fat_entry(new_cluster, 0u);
        return 0;
    }

    return 1;
}

int fat16_list_directory(const char *name, char *output, fat16_u32 capacity)
{
    u8 short_name[11];
    u32 directory_cluster = 0u;
    u32 root_sector_index;
    u32 length = 0u;
    u32 chain_steps = 0u;
    int found = 0;
    int entry_count = 0;

    if (!mounted || name == (const char *)0 ||
        output == (char *)0 || capacity == 0u ||
        !make_short_name(name, short_name)) {
        return -1;
    }

    output[0] = '\0';

    for (root_sector_index = 0u;
         root_sector_index < root_dir_sectors && !found;
         ++root_sector_index) {
        u32 entry_index;
        if (!blockdev_read_sector(volume_start_lba + first_root_sector +
                             root_sector_index, sector_buffer)) {
            return -1;
        }

        for (entry_index = 0u;
             entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
             ++entry_index) {
            u32 absolute_entry = root_sector_index *
                                 (FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE) +
                                 entry_index;
            const u8 *entry =
                &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
            u32 index;
            int matches = 1;

            if (absolute_entry >= root_entry_count ||
                entry[0] == FAT16_END_OF_DIR) {
                break;
            }
            if (entry[0] == FAT16_DELETED ||
                entry[11] == FAT16_ATTR_LONG_NAME ||
                (entry[11] & FAT16_ATTR_DIRECTORY) == 0u) {
                continue;
            }

            for (index = 0u; index < 11u; ++index) {
                if (entry[index] != short_name[index]) {
                    matches = 0;
                    break;
                }
            }
            if (matches) {
                directory_cluster = read_u16(&entry[26]);
                found = 1;
                break;
            }
        }
    }

    if (!found || directory_cluster < 2u ||
        directory_cluster >= cluster_count + 2u) {
        return found ? -1 : 0;
    }

    while (chain_steps++ < cluster_count) {
        u32 sector_in_cluster;
        for (sector_in_cluster = 0u;
             sector_in_cluster < sectors_per_cluster;
             ++sector_in_cluster) {
            u32 entry_index;
            u32 lba = first_data_sector +
                      (directory_cluster - 2u) * sectors_per_cluster +
                      sector_in_cluster;

            if (lba >= total_sectors ||
                !blockdev_read_sector(volume_start_lba + lba, sector_buffer)) {
                return -1;
            }

            for (entry_index = 0u;
                 entry_index < FAT16_SECTOR_SIZE / FAT16_ROOT_ENTRY_SIZE;
                 ++entry_index) {
                const u8 *entry =
                    &sector_buffer[entry_index * FAT16_ROOT_ENTRY_SIZE];
                char entry_name[13];
                u32 name_index;

                if (entry[0] == FAT16_END_OF_DIR) {
                    return entry_count;
                }
                if (entry[0] == FAT16_DELETED || entry[0] == (u8)'.' ||
                    entry[11] == FAT16_ATTR_LONG_NAME ||
                    (entry[11] & FAT16_ATTR_VOLUME) != 0u) {
                    continue;
                }

                format_name(entry, entry_name);
                for (name_index = 0u; entry_name[name_index] != '\0';
                     ++name_index) {
                    if (!append_char(output, capacity, &length,
                                     entry_name[name_index])) {
                        return -1;
                    }
                }
                if ((entry[11] & FAT16_ATTR_DIRECTORY) != 0u &&
                    !append_char(output, capacity, &length, '/')) {
                    return -1;
                }
                if (!append_char(output, capacity, &length, '\n')) {
                    return -1;
                }
                ++entry_count;
            }
        }

        {
            u16 next_cluster;
            if (!read_fat_entry(directory_cluster, &next_cluster) ||
                next_cluster == FAT16_BAD_CLUSTER ||
                next_cluster < 2u) {
                return -1;
            }
            if (next_cluster >= FAT16_EOC_MIN) {
                return entry_count;
            }
            if (next_cluster >= cluster_count + 2u) {
                return -1;
            }
            directory_cluster = next_cluster;
        }
    }

    return -1;
}

int fat16_read_file(const fat16_file_t *file, fat16_u8 *buffer,
                    fat16_u32 capacity, fat16_u32 *bytes_read)
{
    u32 remaining;
    u32 output_offset = 0u;
    u32 cluster;

    if (!mounted || file == (const fat16_file_t *)0 ||
        buffer == (fat16_u8 *)0 || bytes_read == (fat16_u32 *)0 ||
        file->size > capacity) {
        return 0;
    }

    *bytes_read = 0u;
    remaining = file->size;
    cluster = file->first_cluster;

    if (remaining == 0u) {
        return 1;
    }

    while (remaining > 0u) {
        u32 sector_in_cluster;

        if (cluster < 2u || cluster >= cluster_count + 2u ||
            cluster >= FAT16_EOC_MIN) {
            return 0;
        }

        for (sector_in_cluster = 0u;
             sector_in_cluster < sectors_per_cluster && remaining > 0u;
             ++sector_in_cluster) {
            u32 lba = first_data_sector +
                      (cluster - 2u) * sectors_per_cluster +
                      sector_in_cluster;
            u32 copy_count = remaining < FAT16_SECTOR_SIZE ?
                             remaining : FAT16_SECTOR_SIZE;
            u32 index;

            if (lba >= total_sectors ||
                !blockdev_read_sector(volume_start_lba + lba, sector_buffer)) {
                return 0;
            }

            for (index = 0u; index < copy_count; ++index) {
                buffer[output_offset + index] = sector_buffer[index];
            }

            output_offset += copy_count;
            remaining -= copy_count;
        }

        if (remaining > 0u) {
            u16 next_cluster;

            if (!read_fat_entry(cluster, &next_cluster) ||
                next_cluster == FAT16_BAD_CLUSTER ||
                next_cluster < 2u || next_cluster >= FAT16_EOC_MIN) {
                return 0;
            }
            cluster = next_cluster;
        }
    }

    *bytes_read = output_offset;
    return 1;
}
