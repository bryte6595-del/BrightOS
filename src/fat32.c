/*
 * BrightOS FAT32 filesystem.
 * Supports superfloppy/primary MBR volumes, VFAT long-name listing/lookup,
 * file reads and bounded 8.3 root-file create/replace operations.
 */
#include "fat32.h"
#include "blockdev.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define SECTOR_SIZE 512u
#define ENTRY_SIZE 32u
#define ATTR_VOLUME 0x08u
#define ATTR_DIR 0x10u
#define ATTR_LFN 0x0Fu
#define FAT_EOC 0x0FFFFFF8u
#define FAT_BAD 0x0FFFFFF7u
static int mounted;
static u32 volume_start, volume_sectors, total_sectors, fat_start;
static u32 sectors_per_fat, data_start, sectors_per_cluster, cluster_count;
static u32 fat_count;
static u32 root_cluster;
static u8 sector[SECTOR_SIZE];
#define FAT32_WRITE_MAX_CLUSTERS 128u
static u32 write_clusters[FAT32_WRITE_MAX_CLUSTERS];

static u16 rd16(const u8 *p) { return (u16)(p[0] | ((u16)p[1] << 8)); }
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static int read_rel(u32 lba, u8 *out) {
    if (lba >= total_sectors || volume_start + lba < volume_start) return 0;
    return blockdev_read_sector(volume_start + lba, out);
}
static int valid_bpb(const u8 *b) {
    return b[510] == 0x55u && b[511] == 0xAAu &&
        rd16(&b[11]) == 512u && b[13] && !(b[13] & (b[13]-1u)) &&
        rd16(&b[14]) && b[16] && rd32(&b[36]) && rd32(&b[44]) >= 2u;
}
static u32 cluster_lba(u32 cluster) {
    return data_start + (cluster - 2u) * sectors_per_cluster;
}
static int next_cluster(u32 cluster, u32 *next) {
    u32 offset = cluster * 4u;
    u32 fat_sector = fat_start + offset / SECTOR_SIZE;
    if (cluster < 2u || cluster >= cluster_count + 2u ||
        offset / SECTOR_SIZE >= sectors_per_fat || !read_rel(fat_sector, sector))
        return 0;
    *next = rd32(&sector[offset % SECTOR_SIZE]) & 0x0FFFFFFFu;
    return *next == 0u || *next == FAT_BAD ? 0 : 1;
}
static void format_name(const u8 *e, char out[13]) {
    u32 n=0, i;
    for(i=0;i<8u && e[i]!=' ';++i) out[n++]=(char)e[i];
    if(e[8]!=' ') { out[n++]='.'; for(i=8;i<11u && e[i]!=' ';++i) out[n++]=(char)e[i]; }
    out[n]='\0';
}
static int name_equal(const char *a, const char *b) {
    u32 i=0;
    while(a[i] && b[i]) {
        char x=a[i], y=b[i];
        if(x>='a'&&x<='z') x=(char)(x-'a'+'A');
        if(y>='a'&&y<='z') y=(char)(y-'a'+'A');
        if(x!=y) return 0;
        ++i;
    }
    return a[i]==b[i];
}
static u8 lfn_checksum(const u8 name[11])
{
    u32 i;
    u8 sum = 0u;
    for (i = 0u; i < 11u; ++i)
        sum = (u8)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + name[i]);
    return sum;
}

static int scan_root(const char *wanted, fat32_file_t *file, char *out, u32 cap)
{
    u32 cl = root_cluster, steps = 0u, length = 0u, count = 0u;
    char long_name[256];
    u8 expected_checksum = 0u;
    u32 expected_sequence = 0u;
    int lfn_active = 0;

    if (out && cap) out[0] = '\0';
    while (cl >= 2u && cl < cluster_count + 2u &&
           steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 i;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (i = 0u; i < 16u; ++i) {
                const u8 *e = &sector[i * ENTRY_SIZE];
                char short_name[13];
                const char *display_name;
                if (e[0] == 0u) return wanted ? 0 : (int)count;
                if (e[0] == 0xE5u) {
                    lfn_active = 0;
                    continue;
                }
                if (e[11] == ATTR_LFN) {
                    u32 sequence = e[0] & 0x1Fu;
                    u32 j;
                    if (e[0] & 0x40u) {
                        u32 k;
                        for (k = 0u; k < sizeof(long_name); ++k)
                            long_name[k] = '\0';
                        lfn_active = sequence != 0u && sequence <= 20u;
                        expected_checksum = e[13];
                        expected_sequence = sequence;
                    }
                    if (!lfn_active || sequence == 0u ||
                        sequence != expected_sequence ||
                        e[13] != expected_checksum) {
                        lfn_active = 0;
                        continue;
                    }
                    for (j = 0u; j < 13u; ++j) {
                        u32 source_offset;
                        u32 target_offset = (sequence - 1u) * 13u + j;
                        u16 codepoint;
                        if (j < 5u) source_offset = 1u + j * 2u;
                        else if (j < 11u) source_offset = 14u + (j - 5u) * 2u;
                        else source_offset = 28u + (j - 11u) * 2u;
                        codepoint = rd16(&e[source_offset]);
                        if (target_offset >= 255u) continue;
                        if (codepoint == 0u || codepoint == 0xFFFFu)
                            long_name[target_offset] = '\0';
                        else if (codepoint < 0x80u)
                            long_name[target_offset] = (char)codepoint;
                        else
                            long_name[target_offset] = '?';
                    }
                    if (expected_sequence != 0u) --expected_sequence;
                    continue;
                }
                if (e[11] & ATTR_VOLUME) {
                    lfn_active = 0;
                    continue;
                }

                format_name(e, short_name);
                display_name = short_name;
                if (lfn_active && expected_sequence == 0u &&
                    expected_checksum == lfn_checksum(e)) {
                    long_name[255] = '\0';
                    if (long_name[0] != '\0') display_name = long_name;
                }
                lfn_active = 0;

                if (wanted && name_equal(wanted, display_name)) {
                    u32 j = 0u;
                    if (e[11] & ATTR_DIR) return 0;
                    while (display_name[j] && j < sizeof(file->name) - 1u) {
                        file->name[j] = display_name[j];
                        ++j;
                    }
                    file->name[j] = '\0';
                    file->first_cluster = ((u32)rd16(&e[20]) << 16) |
                                          rd16(&e[26]);
                    file->size = rd32(&e[28]);
                    return 1;
                }
                if (out) {
                    u32 j = 0u;
                    while (display_name[j]) {
                        if (length + 1u >= cap) return -1;
                        out[length++] = display_name[j++];
                    }
                    if ((e[11] & ATTR_DIR) && length + 1u < cap)
                        out[length++] = '/';
                    if (length + 1u >= cap) return -1;
                    out[length++] = '\n';
                    out[length] = '\0';
                }
                ++count;
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next) || next >= FAT_EOC) break;
            cl = next;
        }
    }
    return wanted ? 0 : (int)count;
}

int fat32_mount(void) {
    u32 total16, fats, reserved, data_sectors;
    mounted=0; volume_start=0; volume_sectors=blockdev_sector_count();
    if(!blockdev_is_present() || !blockdev_read_sector(0,sector)) return 0;
    if(!valid_bpb(sector)) {
        u32 i; int found=0;
        if(sector[510]!=0x55u || sector[511]!=0xAAu) return 0;
        for(i=0;i<4u;++i) {
            const u8 *p=&sector[446u+i*16u];
            u8 type=p[4]; u32 start=rd32(&p[8]), count=rd32(&p[12]);
            if((type!=0x0Bu && type!=0x0Cu) || !start || !count ||
               start>volume_sectors || count>volume_sectors-start) continue;
            if(blockdev_read_sector(start,sector) && valid_bpb(sector)) {
                volume_start=start; volume_sectors=count; found=1; break;
            }
        }
        if(!found) return 0;
    }
    reserved=rd16(&sector[14]); fats=sector[16]; fat_count=fats; sectors_per_cluster=sector[13];
    total16=rd16(&sector[19]); total_sectors=total16?total16:rd32(&sector[32]);
    sectors_per_fat=rd32(&sector[36]); root_cluster=rd32(&sector[44])&0x0FFFFFFFu;
    if(!reserved || !fats || fats>2u || !sectors_per_fat || !total_sectors ||
       total_sectors>volume_sectors || root_cluster<2u ||
       reserved>=total_sectors ||
       sectors_per_fat>(total_sectors-reserved)/fats) return 0;
    fat_start=reserved; data_start=reserved+fats*sectors_per_fat;
    if(data_start>=total_sectors) return 0;
    data_sectors=total_sectors-data_start;
    cluster_count=data_sectors/sectors_per_cluster;
    if(cluster_count<65525u || cluster_count>=0x0FFFFFF5u) return 0;
    if(sectors_per_fat < (cluster_count + 2u + 127u) / 128u ||
       root_cluster>=cluster_count+2u) return 0;
    mounted=1; return 1;
}
int fat32_is_mounted(void) { return mounted; }
int fat32_list_root(char *out, fat32_u32 cap) {
    if(!mounted || !out || !cap) return -1;
    return scan_root((const char *)0,(fat32_file_t *)0,out,cap);
}
int fat32_find_root(const char *name, fat32_file_t *file) {
    if(!mounted || !name || !file) return 0;
    return scan_root(name,file,(char *)0,0);
}
int fat32_read_file(const fat32_file_t *file, fat32_u8 *buffer,
                    fat32_u32 capacity, fat32_u32 *bytes_read) {
    u32 cl, remaining, copied=0, steps=0;
    if(!mounted || !file || !bytes_read || (file->size && !buffer) ||
       file->size>capacity) return 0;
    cl=file->first_cluster; remaining=file->size;
    while(remaining) {
        u32 s;
        if(cl<2u || cl>=cluster_count+2u || steps++>=cluster_count) return 0;
        for(s=0;s<sectors_per_cluster && remaining;++s) {
            u32 n=remaining<SECTOR_SIZE?remaining:SECTOR_SIZE, i;
            if(!read_rel(cluster_lba(cl)+s,sector)) return 0;
            for(i=0;i<n;++i) buffer[copied+i]=sector[i];
            copied+=n; remaining-=n;
        }
        if(remaining) {
            u32 next;
            if(!next_cluster(cl,&next) || next>=FAT_EOC) return 0;
            cl=next;
        }
    }
    *bytes_read=copied; return 1;
}


static int read_fat_entry32(u32 cluster, u32 *value)
{
    u32 offset = cluster * 4u;
    u32 sector_index = offset / SECTOR_SIZE;
    u32 entry_offset = offset % SECTOR_SIZE;
    if (cluster < 2u || cluster >= cluster_count + 2u ||
        sector_index >= sectors_per_fat ||
        !read_rel(fat_start + sector_index, sector)) return 0;
    *value = rd32(&sector[entry_offset]) & 0x0FFFFFFFu;
    return 1;
}

static int write_fat_entry32(u32 cluster, u32 value)
{
    u32 offset = cluster * 4u;
    u32 sector_index = offset / SECTOR_SIZE;
    u32 entry_offset = offset % SECTOR_SIZE;
    u32 copy;
    if (cluster < 2u || cluster >= cluster_count + 2u ||
        sector_index >= sectors_per_fat || value > 0x0FFFFFFFu) return 0;
    for (copy = 0u; copy < fat_count; ++copy) {
        u32 lba = 0u;
        if (copy > (0xFFFFFFFFu - fat_start - sector_index) / sectors_per_fat)
            return 0;
        lba = fat_start + copy * sectors_per_fat + sector_index;
        if (!read_rel(lba, sector)) return 0;
        sector[entry_offset] = (u8)(value & 0xFFu);
        sector[entry_offset + 1u] = (u8)(value >> 8);
        sector[entry_offset + 2u] = (u8)(value >> 16);
        sector[entry_offset + 3u] = (u8)((sector[entry_offset + 3u] & 0xF0u) | ((value >> 24) & 0x0Fu));
        if (!blockdev_write_sector(volume_start + lba, sector)) return 0;
    }
    return 1;
}

static int make_short_name32(const char *name, u8 output[11])
{
    u32 i = 0u, base = 0u, ext = 0u;
    while (i < 11u) output[i++] = (u8)' ';
    i = 0u;
    while (name[i] && name[i] != '.') {
        char ch = name[i++];
        if (base >= 8u) return 0;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
              ch == '_' || ch == '-')) return 0;
        output[base++] = (u8)ch;
    }
    if (!base) return 0;
    if (name[i] == '.') {
        ++i;
        while (name[i]) {
            char ch = name[i++];
            if (ext >= 3u) return 0;
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                  ch == '_' || ch == '-')) return 0;
            output[8u + ext++] = (u8)ch;
        }
    }
    return 1;
}


static int make_lfn_alias32(const char *name, u8 output[11], u32 *name_length)
{
    u32 length = 0u, base = 0u, ext = 0u, i;
    int after_dot = 0;
    if (!name || !name[0] || !name_length) return 0;
    while (name[length]) {
        char ch = name[length];
        if (length >= 12u || (u8)ch < 0x20u || (u8)ch > 0x7Eu ||
            ch == '"' || ch == '*' || ch == '/' || ch == ':' ||
            ch == '<' || ch == '>' || ch == '?' || ch == '\\' ||
            ch == '|') return 0;
        if (ch == '.') {
            if (after_dot || length == 0u || name[length + 1u] == '\0')
                return 0;
            after_dot = 1;
        }
        ++length;
    }
    if (name[length - 1u] == ' ' || name[length - 1u] == '.') return 0;
    for (i = 0u; i < 11u; ++i) output[i] = (u8)' ';
    for (i = 0u; i < length && name[i] != '.'; ++i) {
        char ch = name[i];
        if (ch == ' ' || ch == '_' || ch == '-') continue;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
            return 0;
        if (base < 6u) output[base++] = (u8)ch;
    }
    if (!base) return 0;
    output[6] = (u8)'~';
    output[7] = (u8)'1';
    if (after_dot) {
        u32 dot = 0u;
        while (name[dot] && name[dot] != '.') ++dot;
        for (i = dot + 1u; i < length && ext < 3u; ++i) {
            char ch = name[i];
            if (ch == ' ' || ch == '_' || ch == '-') continue;
            if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
            if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
                return 0;
            output[8u + ext++] = (u8)ch;
        }
    }
    *name_length = length;
    return 1;
}

static int resolve_directory32(const char *path, u32 *result);
static int directory_slot32(u32 directory, u32 *slot_lba, u32 *slot_offset);

static int split_file_path32(const char *path, char leaf[13], u32 *parent)
{
    char parent_path[256];
    u32 length = 0u, slash = 0xFFFFFFFFu, i, start;
    if (!path || !parent || !path[0]) return 0;
    while (path[length]) {
        if (length >= 255u) return 0;
        ++length;
    }
    while (length && path[length - 1u] == '/') --length;
    if (!length) return 0;
    for (i = 0u; i < length; ++i)
        if (path[i] == '/') slash = i;
    start = slash == 0xFFFFFFFFu ? 0u : slash + 1u;
    if (length - start == 0u || length - start > 12u) return 0;
    for (i = 0u; i < length - start; ++i) leaf[i] = path[start + i];
    leaf[length - start] = '\0';
    *parent = root_cluster;
    if (slash != 0xFFFFFFFFu && slash != 0u) {
        for (i = 0u; i < slash; ++i) parent_path[i] = path[i];
        parent_path[slash] = '\0';
        if (!resolve_directory32(parent_path, parent)) return 0;
    }
    return 1;
}

int fat32_write_root_file(const char *name, const fat32_u8 *data,
                          fat32_u32 size)
{
    u8 short_name[11];
    char leaf[13];
    u32 parent = root_cluster;
    u32 cluster_bytes, required, found = 0u, cl, steps = 0u;
    u32 slot_lba = 0u, slot_offset = 0u, root = root_cluster;
    u32 long_name_length = 0u;
    int long_name_write = 0;
    u32 old_cluster = 0u, old_size = 0u, data_offset = 0u;
    int slot_found = 0, replacing = 0, deleted_found = 0;
    u32 deleted_lba = 0u, deleted_offset = 0u;
    u32 i;

    if (!mounted || !name || (size && !data) ||
        !split_file_path32(name, leaf, &parent)) return 0;
    root = parent;
    if (!make_short_name32(leaf, short_name)) {
        fat32_file_t existing;
        if (parent != root_cluster ||
            !make_lfn_alias32(leaf, short_name, &long_name_length) ||
            fat32_find_root(leaf, &existing)) return 0;
        long_name_write = 1;
    }
    cluster_bytes = sectors_per_cluster * SECTOR_SIZE;
    if (!cluster_bytes || size > FAT32_WRITE_MAX_CLUSTERS * cluster_bytes)
        return 0;
    required = size ? (size + cluster_bytes - 1u) / cluster_bytes : 0u;

    /* Locate a reusable root slot, reject duplicate directories and names. */
    while (root >= 2u && root < cluster_count + 2u && steps++ < cluster_count &&
           !slot_found) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster && !slot_found; ++s) {
            u32 e;
            u32 lba = cluster_lba(root) + s;
            if (!read_rel(lba, sector)) return 0;
            for (e = 0u; e < 16u; ++e) {
                u8 *entry = &sector[e * ENTRY_SIZE];
                int match = 1;
                if (entry[0] == 0u) {
                    if (!long_name_write || e < 15u) {
                        slot_lba = volume_start + lba;
                        slot_offset = e * ENTRY_SIZE;
                        slot_found = 1;
                        break;
                    }
                    continue;
                }
                if (entry[0] == 0xE5u) {
                    if (long_name_write) {
                        if (e < 15u &&
                            (sector[(e + 1u) * ENTRY_SIZE] == 0u ||
                             sector[(e + 1u) * ENTRY_SIZE] == 0xE5u)) {
                            slot_lba = volume_start + lba;
                            slot_offset = e * ENTRY_SIZE;
                            slot_found = 1;
                            break;
                        }
                    } else if (!deleted_found) {
                        deleted_lba = volume_start + lba;
                        deleted_offset = e * ENTRY_SIZE;
                        deleted_found = 1;
                    }
                    continue;
                }
                if (entry[11] == ATTR_LFN || (entry[11] & ATTR_VOLUME))
                    continue;
                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != short_name[i]) { match = 0; break; }
                }
                if (match) {
                    if (long_name_write || (entry[11] & ATTR_DIR)) return 0;
                    slot_lba = volume_start + lba;
                    slot_offset = e * ENTRY_SIZE;
                    old_cluster = ((u32)rd16(&entry[20]) << 16) |
                                  rd16(&entry[26]);
                    old_size = rd32(&entry[28]);
                    replacing = 1;
                    slot_found = 1;
                    break;
                }
            }
        }
        if (!slot_found) {
            u32 next;
            if (!next_cluster(root, &next) || next >= FAT_EOC) break;
            root = next;
        }
    }
    if (!slot_found && deleted_found) {
        slot_lba = deleted_lba;
        slot_offset = deleted_offset;
        slot_found = 1;
    }
    if (!slot_found && !long_name_write &&
        directory_slot32(parent, &slot_lba, &slot_offset))
        slot_found = 1;
    if (!slot_found) return 0;

    /* Collect all free clusters before writing anything to the FAT. */
    for (cl = 2u; cl < cluster_count + 2u && found < required; ++cl) {
        u32 value;
        if (!read_fat_entry32(cl, &value)) return 0;
        if (value == 0u) write_clusters[found++] = cl;
    }
    if (found != required) return 0;

    /* Write zero-padded file data to clusters not yet referenced by a FAT chain. */
    for (i = 0u; i < required; ++i) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 n = size - data_offset;
            u32 j, lba = cluster_lba(write_clusters[i]) + s;
            if (n > SECTOR_SIZE) n = SECTOR_SIZE;
            for (j = 0u; j < SECTOR_SIZE; ++j)
                sector[j] = j < n ? data[data_offset + j] : 0u;
            if (!read_rel(lba, sector)) return 0;
            /* Restore data after the bounds-checked read into the shared buffer. */
            for (j = 0u; j < SECTOR_SIZE; ++j)
                sector[j] = j < n ? data[data_offset + j] : 0u;
            if (!blockdev_write_sector(volume_start + lba, sector)) return 0;
            data_offset += n;
        }
    }

    /* Link each new cluster in every FAT copy. On failure, free the partial chain. */
    for (i = 0u; i < required; ++i) {
        u32 next = i + 1u < required ? write_clusters[i + 1u] : FAT_EOC;
        if (!write_fat_entry32(write_clusters[i], next)) {
            u32 rollback;
            for (rollback = 0u; rollback <= i; ++rollback)
                (void)write_fat_entry32(write_clusters[rollback], 0u);
            return 0;
        }
    }

    /* Publish the directory entry only after data and FAT metadata are ready. */
    if (!blockdev_read_sector(slot_lba, sector)) {
        for (i = 0u; i < required; ++i)
            (void)write_fat_entry32(write_clusters[i], 0u);
        return 0;
    }
    if (long_name_write) {
        u8 *lfn = &sector[slot_offset];
        u32 j;
        for (j = 0u; j < ENTRY_SIZE; ++j) lfn[j] = 0u;
        lfn[0] = 0x41u;
        lfn[11] = ATTR_LFN;
        lfn[13] = lfn_checksum(short_name);
        for (j = 0u; j < 13u; ++j) {
            u16 codepoint;
            u32 offset;
            if (j < long_name_length) codepoint = (u8)leaf[j];
            else if (j == long_name_length) codepoint = 0u;
            else codepoint = 0xFFFFu;
            if (j < 5u) offset = 1u + j * 2u;
            else if (j < 11u) offset = 14u + (j - 5u) * 2u;
            else offset = 28u + (j - 11u) * 2u;
            lfn[offset] = (u8)codepoint;
            lfn[offset + 1u] = (u8)(codepoint >> 8);
        }
        slot_offset += ENTRY_SIZE;
    }
    for (i = 0u; i < ENTRY_SIZE; ++i) sector[slot_offset + i] = 0u;
    for (i = 0u; i < 11u; ++i) sector[slot_offset + i] = short_name[i];
    sector[slot_offset + 11u] = 0x20u;
    if (required) {
        sector[slot_offset + 20u] = (u8)(write_clusters[0] >> 16);
        sector[slot_offset + 21u] = (u8)(write_clusters[0] >> 24);
        sector[slot_offset + 26u] = (u8)write_clusters[0];
        sector[slot_offset + 27u] = (u8)(write_clusters[0] >> 8);
    }
    sector[slot_offset + 28u] = (u8)size;
    sector[slot_offset + 29u] = (u8)(size >> 8);
    sector[slot_offset + 30u] = (u8)(size >> 16);
    sector[slot_offset + 31u] = (u8)(size >> 24);
    if (!blockdev_write_sector(slot_lba, sector)) {
        for (i = 0u; i < required; ++i)
            (void)write_fat_entry32(write_clusters[i], 0u);
        return 0;
    }

    /* Reclaim replaced content after commit; failure can leak clusters, not corrupt the new file. */
    if (replacing && old_cluster >= 2u && old_cluster < cluster_count + 2u) {
        cl = old_cluster;
        steps = 0u;
        while (steps++ < cluster_count && cl >= 2u && cl < cluster_count + 2u) {
            u32 next;
            if (!read_fat_entry32(cl, &next) ||
                !write_fat_entry32(cl, 0u) || next >= FAT_EOC ||
                next < 2u || next >= cluster_count + 2u) break;
            cl = next;
        }
    }
    (void)old_size;
    return 1;
}


/*
 * First directory-support increment: create and list a short-name directory
 * directly under the FAT32 root. Nested path traversal and directory growth
 * are deliberately not claimed by this implementation.
 */
static int find_root_directory32(const char *name, u32 *directory_cluster)
{
    u8 short_name[11];
    u32 cl = root_cluster, steps = 0u;

    if (!name || !directory_cluster || !make_short_name32(name, short_name))
        return 0;

    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                u32 i;
                int matches = 1;
                if (entry[0] == 0u) return 0;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME)) continue;
                for (i = 0u; i < 11u; ++i) {
                    if (entry[i] != short_name[i]) {
                        matches = 0;
                        break;
                    }
                }
                if (matches) {
                    if (!(entry[11] & ATTR_DIR)) return 0;
                    *directory_cluster =
                        ((u32)rd16(&entry[20]) << 16) | rd16(&entry[26]);
                    if (*directory_cluster < 2u ||
                        *directory_cluster >= cluster_count + 2u) return -1;
                    return 1;
                }
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return 0;
            cl = next;
        }
    }
    return -1;
}

int fat32_list_directory(const char *name, char *out, fat32_u32 cap)
{
    u32 cl, steps = 0u, length = 0u;
    int count = 0;
    int found;

    if (!mounted || !name || !out || !cap) return -1;
    out[0] = '\0';
    found = find_root_directory32(name, &cl);
    if (found <= 0) return found;

    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                char display[13];
                u32 i;
                if (entry[0] == 0u) return count;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME) || entry[0] == '.') continue;
                format_name(entry, display);
                for (i = 0u; display[i]; ++i) {
                    if (length + 1u >= cap) return -1;
                    out[length++] = display[i];
                }
                if ((entry[11] & ATTR_DIR) != 0u) {
                    if (length + 1u >= cap) return -1;
                    out[length++] = '/';
                }
                if (length + 1u >= cap) return -1;
                out[length++] = '\n';
                out[length] = '\0';
                ++count;
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return count;
            cl = next;
        }
    }
    return -1;
}

int fat32_create_root_directory(const char *name)
{
    u8 short_name[11];
    u32 cl, steps = 0u, slot_lba = 0u, slot_offset = 0u;
    u32 new_cluster = 0u, i;
    int slot_found = 0;

    if (!mounted || !name || !make_short_name32(name, short_name)) return 0;

    /* Find a free root slot and reject any existing entry with this name. */
    cl = root_cluster;
    while (cl >= 2u && cl < cluster_count + 2u &&
           steps++ < cluster_count && !slot_found) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster && !slot_found; ++s) {
            u32 e, lba = cluster_lba(cl) + s;
            if (!read_rel(lba, sector)) return 0;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                u32 j;
                int matches = 1;
                if (entry[0] == 0u || entry[0] == 0xE5u) {
                    slot_lba = volume_start + lba;
                    slot_offset = e * ENTRY_SIZE;
                    slot_found = 1;
                    break;
                }
                if (entry[11] == ATTR_LFN || (entry[11] & ATTR_VOLUME))
                    continue;
                for (j = 0u; j < 11u; ++j) {
                    if (entry[j] != short_name[j]) {
                        matches = 0;
                        break;
                    }
                }
                if (matches) return 0;
            }
        }
        if (!slot_found) {
            u32 next;
            if (!next_cluster(cl, &next)) return 0;
            if (next >= FAT_EOC) break;
            cl = next;
        }
    }
    if (!slot_found) return 0;

    /* Reserve one free cluster for the directory. */
    for (i = 2u; i < cluster_count + 2u; ++i) {
        u32 value;
        if (!read_fat_entry32(i, &value)) return 0;
        if (value == 0u) {
            new_cluster = i;
            break;
        }
    }
    if (!new_cluster) return 0;

    /* Initialize a clean directory cluster, including mandatory dot entries. */
    for (i = 0u; i < sectors_per_cluster; ++i) {
        u32 j, lba = cluster_lba(new_cluster) + i;
        for (j = 0u; j < SECTOR_SIZE; ++j) sector[j] = 0u;
        if (i == 0u) {
            u32 parent = root_cluster;
            for (j = 0u; j < 11u; ++j) {
                sector[j] = (u8)' ';
                sector[ENTRY_SIZE + j] = (u8)' ';
            }
            sector[0] = (u8)'.';
            sector[11] = ATTR_DIR;
            sector[20] = (u8)(new_cluster >> 16);
            sector[21] = (u8)(new_cluster >> 24);
            sector[26] = (u8)new_cluster;
            sector[27] = (u8)(new_cluster >> 8);
            sector[ENTRY_SIZE] = (u8)'.';
            sector[ENTRY_SIZE + 1u] = (u8)'.';
            sector[ENTRY_SIZE + 11u] = ATTR_DIR;
            sector[ENTRY_SIZE + 20u] = (u8)(parent >> 16);
            sector[ENTRY_SIZE + 21u] = (u8)(parent >> 24);
            sector[ENTRY_SIZE + 26u] = (u8)parent;
            sector[ENTRY_SIZE + 27u] = (u8)(parent >> 8);
        }
        if (!blockdev_write_sector(volume_start + lba, sector)) {
            (void)write_fat_entry32(new_cluster, 0u);
            return 0;
        }
    }

    if (!write_fat_entry32(new_cluster, FAT_EOC)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }

    if (!blockdev_read_sector(slot_lba, sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    if (sector[slot_offset] != 0u && sector[slot_offset] != 0xE5u) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    for (i = 0u; i < ENTRY_SIZE; ++i) sector[slot_offset + i] = 0u;
    for (i = 0u; i < 11u; ++i) sector[slot_offset + i] = short_name[i];
    sector[slot_offset + 11u] = ATTR_DIR;
    sector[slot_offset + 20u] = (u8)(new_cluster >> 16);
    sector[slot_offset + 21u] = (u8)(new_cluster >> 24);
    sector[slot_offset + 26u] = (u8)new_cluster;
    sector[slot_offset + 27u] = (u8)(new_cluster >> 8);
    if (!blockdev_write_sector(slot_lba, sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    return 1;
}


/* Path-aware FAT32 directory operations. Components currently use valid 8.3
 * names; path traversal is bounded and every FAT chain walk is cluster-count
 * bounded so damaged media cannot create an infinite loop. */
static int directory_lookup32(u32 directory, const u8 wanted[11],
                              u32 *child_cluster)
{
    u32 cl = directory, steps = 0u;
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                u32 j;
                int match = 1;
                if (entry[0] == 0u) return 0;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME)) continue;
                for (j = 0u; j < 11u; ++j) {
                    if (entry[j] != wanted[j]) { match = 0; break; }
                }
                if (match) {
                    if (!(entry[11] & ATTR_DIR)) return 2;
                    if (child_cluster) {
                        *child_cluster = ((u32)rd16(&entry[20]) << 16) |
                                         rd16(&entry[26]);
                        if (*child_cluster < 2u ||
                            *child_cluster >= cluster_count + 2u) return -1;
                    }
                    return 1;
                }
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return 0;
            cl = next;
        }
    }
    return -1;
}

static int resolve_directory32(const char *path, u32 *result)
{
    u32 current = root_cluster, pos = 0u, length = 0u;
    char component[13];
    if (!path || !result) return 0;
    while (path[pos] == '/') ++pos;
    while (path[pos]) {
        u8 short_name[11];
        u32 child = 0u;
        int found;
        length = 0u;
        while (path[pos] && path[pos] != '/') {
            if (length >= 12u) return 0;
            component[length++] = path[pos++];
        }
        component[length] = '\0';
        while (path[pos] == '/') ++pos;
        if (!length || name_equal(component, ".")) continue;
        if (name_equal(component, "..")) {
            u32 s;
            int parent_found = 0;
            if (current == root_cluster) continue;
            if (!read_rel(cluster_lba(current), sector)) return 0;
            for (s = 0u; s < 16u; ++s) {
                const u8 *entry = &sector[s * ENTRY_SIZE];
                if (entry[0] == '.' && entry[1] == '.') {
                    child = ((u32)rd16(&entry[20]) << 16) | rd16(&entry[26]);
                    parent_found = 1;
                    break;
                }
            }
            if (!parent_found) return 0;
            current = child < 2u ? root_cluster : child;
            continue;
        }
        if (!make_short_name32(component, short_name)) return 0;
        found = directory_lookup32(current, short_name, &child);
        if (found != 1) return 0;
        current = child;
    }
    *result = current;
    return 1;
}

int fat32_find_path(const char *path, fat32_file_t *file)
{
    char leaf[13];
    u8 wanted[11];
    u32 directory, cl, steps = 0u;
    if (!mounted || !file || !split_file_path32(path, leaf, &directory) ||
        !make_short_name32(leaf, wanted)) return 0;
    cl = directory;
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                u32 j;
                int match = 1;
                if (entry[0] == 0u) return 0;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME)) continue;
                for (j = 0u; j < 11u; ++j) {
                    if (entry[j] != wanted[j]) { match = 0; break; }
                }
                if (match) {
                    u32 n = 0u;
                    if (entry[11] & ATTR_DIR) return 0;
                    format_name(entry, leaf);
                    while (leaf[n] && n < sizeof(file->name) - 1u) {
                        file->name[n] = leaf[n];
                        ++n;
                    }
                    file->name[n] = '\0';
                    file->first_cluster = ((u32)rd16(&entry[20]) << 16) |
                                          rd16(&entry[26]);
                    file->size = rd32(&entry[28]);
                    return 1;
                }
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return 0;
            cl = next;
        }
    }
    return -1;
}

static int allocate_cluster32(u32 *allocated)
{
    u32 candidate;
    for (candidate = 2u; candidate < cluster_count + 2u; ++candidate) {
        u32 value, s, j;
        if (!read_fat_entry32(candidate, &value)) return 0;
        if (value != 0u) continue;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 lba = cluster_lba(candidate) + s;
            for (j = 0u; j < SECTOR_SIZE; ++j) sector[j] = 0u;
            if (!blockdev_write_sector(volume_start + lba, sector)) return 0;
        }
        if (!write_fat_entry32(candidate, FAT_EOC)) {
            (void)write_fat_entry32(candidate, 0u);
            return 0;
        }
        *allocated = candidate;
        return 1;
    }
    return 0;
}

/* Find an unused slot in a directory, extending its FAT chain when full. */
static int directory_slot32(u32 directory, u32 *slot_lba, u32 *slot_offset)
{
    u32 cl = directory, steps = 0u, last = directory;
    int reached_end = 0;
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        last = cl;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e, rel = cluster_lba(cl) + s;
            if (!read_rel(rel, sector)) return 0;
            for (e = 0u; e < 16u; ++e) {
                u8 first = sector[e * ENTRY_SIZE];
                if (first == 0u || first == 0xE5u) {
                    *slot_lba = volume_start + rel;
                    *slot_offset = e * ENTRY_SIZE;
                    return 1;
                }
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return 0;
            if (next >= FAT_EOC) { reached_end = 1; break; }
            cl = next;
        }
    }
    if (!reached_end) return 0;
    {
        u32 added;
        if (!allocate_cluster32(&added)) return 0;
        if (!write_fat_entry32(last, added)) {
            (void)write_fat_entry32(added, 0u);
            return 0;
        }
        *slot_lba = volume_start + cluster_lba(added);
        *slot_offset = 0u;
        return 1;
    }
}

int fat32_create_directory(const char *path)
{
    char parent_path[256], leaf[13];
    u8 short_name[11];
    u32 length = 0u, slash = 0xFFFFFFFFu, i;
    u32 parent = root_cluster, existing = 0u, slot_lba, slot_offset;
    u32 new_cluster;
    int found;

    if (!mounted || !path || !path[0]) return 0;
    while (path[length]) {
        if (length >= 255u) return 0;
        ++length;
    }
    while (length && path[length - 1u] == '/') --length;
    if (!length) return 0;
    for (i = 0u; i < length; ++i)
        if (path[i] == '/') slash = i;
    {
        u32 leaf_start = slash == 0xFFFFFFFFu ? 0u : slash + 1u;
        u32 leaf_length = length - leaf_start;
        if (!leaf_length || leaf_length > 12u) return 0;
        for (i = 0u; i < leaf_length; ++i) leaf[i] = path[leaf_start + i];
        leaf[leaf_length] = '\0';
        if (slash != 0xFFFFFFFFu) {
            if (slash >= sizeof(parent_path)) return 0;
            for (i = 0u; i < slash; ++i) parent_path[i] = path[i];
            parent_path[slash] = '\0';
            if (slash && !resolve_directory32(parent_path, &parent)) return 0;
        }
    }
    if (!make_short_name32(leaf, short_name)) return 0;
    found = directory_lookup32(parent, short_name, &existing);
    if (found != 0) return 0;
    if (!directory_slot32(parent, &slot_lba, &slot_offset)) return 0;
    if (!allocate_cluster32(&new_cluster)) return 0;

    /* The FAT32 root's parent is represented by cluster zero in '..'. */
    if (!blockdev_read_sector(volume_start + cluster_lba(new_cluster), sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    for (i = 0u; i < 11u; ++i) {
        sector[i] = (u8)' ';
        sector[ENTRY_SIZE + i] = (u8)' ';
    }
    sector[0] = (u8)'.';
    sector[11] = ATTR_DIR;
    sector[20] = (u8)(new_cluster >> 16);
    sector[21] = (u8)(new_cluster >> 24);
    sector[26] = (u8)new_cluster;
    sector[27] = (u8)(new_cluster >> 8);
    sector[ENTRY_SIZE] = (u8)'.';
    sector[ENTRY_SIZE + 1u] = (u8)'.';
    sector[ENTRY_SIZE + 11u] = ATTR_DIR;
    sector[ENTRY_SIZE + 20u] = (u8)((parent == root_cluster ? 0u : parent) >> 16);
    sector[ENTRY_SIZE + 21u] = (u8)((parent == root_cluster ? 0u : parent) >> 24);
    sector[ENTRY_SIZE + 26u] = (u8)(parent == root_cluster ? 0u : parent);
    sector[ENTRY_SIZE + 27u] = (u8)((parent == root_cluster ? 0u : parent) >> 8);
    if (!blockdev_write_sector(volume_start + cluster_lba(new_cluster), sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }

    if (!blockdev_read_sector(slot_lba, sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    if (sector[slot_offset] != 0u && sector[slot_offset] != 0xE5u) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    for (i = 0u; i < ENTRY_SIZE; ++i) sector[slot_offset + i] = 0u;
    for (i = 0u; i < 11u; ++i) sector[slot_offset + i] = short_name[i];
    sector[slot_offset + 11u] = ATTR_DIR;
    sector[slot_offset + 20u] = (u8)(new_cluster >> 16);
    sector[slot_offset + 21u] = (u8)(new_cluster >> 24);
    sector[slot_offset + 26u] = (u8)new_cluster;
    sector[slot_offset + 27u] = (u8)(new_cluster >> 8);
    if (!blockdev_write_sector(slot_lba, sector)) {
        (void)write_fat_entry32(new_cluster, 0u);
        return 0;
    }
    return 1;
}

int fat32_list_path(const char *path, char *out, fat32_u32 cap)
{
    u32 cl, steps = 0u, length = 0u;
    int count = 0;
    if (!mounted || !path || !out || !cap ||
        !resolve_directory32(path, &cl)) return -1;
    out[0] = '\0';
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                char display[13];
                u32 i;
                if (entry[0] == 0u) return count;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME) || entry[0] == '.') continue;
                format_name(entry, display);
                for (i = 0u; display[i]; ++i) {
                    if (length + 1u >= cap) return -1;
                    out[length++] = display[i];
                }
                if (entry[11] & ATTR_DIR) {
                    if (length + 1u >= cap) return -1;
                    out[length++] = '/';
                }
                if (length + 1u >= cap) return -1;
                out[length++] = '\n';
                out[length] = '\0';
                ++count;
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return count;
            cl = next;
        }
    }
    return -1;
}


static int find_entry_path32(const char *path, u32 *parent,
                             u32 *entry_lba, u32 *entry_offset,
                             u32 *first_cluster, int *is_directory)
{
    char leaf[13];
    u8 wanted[11];
    u32 directory, cl, steps = 0u;
    if (!split_file_path32(path, leaf, &directory) ||
        !make_short_name32(leaf, wanted)) return 0;
    cl = directory;
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e, rel = cluster_lba(cl) + s;
            if (!read_rel(rel, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                u32 j;
                int match = 1;
                if (entry[0] == 0u) return 0;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME)) continue;
                for (j = 0u; j < 11u; ++j) {
                    if (entry[j] != wanted[j]) { match = 0; break; }
                }
                if (match) {
                    if (parent) *parent = directory;
                    if (entry_lba) *entry_lba = volume_start + rel;
                    if (entry_offset) *entry_offset = e * ENTRY_SIZE;
                    if (first_cluster)
                        *first_cluster = ((u32)rd16(&entry[20]) << 16) |
                                         rd16(&entry[26]);
                    if (is_directory) *is_directory = (entry[11] & ATTR_DIR) != 0u;
                    return 1;
                }
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return 0;
            cl = next;
        }
    }
    return -1;
}

static int directory_empty32(u32 directory)
{
    u32 cl = directory, steps = 0u;
    while (cl >= 2u && cl < cluster_count + 2u && steps++ < cluster_count) {
        u32 s;
        for (s = 0u; s < sectors_per_cluster; ++s) {
            u32 e;
            if (!read_rel(cluster_lba(cl) + s, sector)) return -1;
            for (e = 0u; e < 16u; ++e) {
                const u8 *entry = &sector[e * ENTRY_SIZE];
                if (entry[0] == 0u) return 1;
                if (entry[0] == 0xE5u || entry[11] == ATTR_LFN ||
                    (entry[11] & ATTR_VOLUME)) continue;
                if (entry[0] == '.' &&
                    (entry[1] == ' ' || entry[1] == '.')) continue;
                return 0;
            }
        }
        {
            u32 next;
            if (!next_cluster(cl, &next)) return -1;
            if (next >= FAT_EOC) return 1;
            cl = next;
        }
    }
    return -1;
}

/* Validate the complete chain before freeing any cluster. */
static int validate_cluster_chain32(u32 first)
{
    u32 cl = first, steps = 0u;
    if (first < 2u || first >= cluster_count + 2u) return 0;
    while (steps++ < cluster_count) {
        u32 next;
        if (!read_fat_entry32(cl, &next)) return 0;
        if (next >= FAT_EOC) return 1;
        if (next < 2u || next >= cluster_count + 2u) return 0;
        cl = next;
    }
    return 0;
}

static int free_cluster_chain32(u32 first)
{
    u32 cl = first, steps = 0u;
    if (!validate_cluster_chain32(first)) return 0;
    while (steps++ < cluster_count) {
        u32 next;
        if (!read_fat_entry32(cl, &next) || !write_fat_entry32(cl, 0u))
            return 0;
        if (next >= FAT_EOC) return 1;
        cl = next;
    }
    return 0;
}

int fat32_remove_directory(const char *path)
{
    u32 entry_lba, entry_offset, directory;
    int is_directory, empty;
    if (!mounted) return 0;
    if (find_entry_path32(path, (u32 *)0, &entry_lba, &entry_offset,
                          &directory, &is_directory) != 1 || !is_directory)
        return 0;
    empty = directory_empty32(directory);
    if (empty != 1 || !validate_cluster_chain32(directory)) return 0;
    if (!blockdev_read_sector(entry_lba, sector)) return 0;
    if (!(sector[entry_offset + 11u] & ATTR_DIR) ||
        sector[entry_offset] == 0xE5u) return 0;
    sector[entry_offset] = 0xE5u;
    if (!blockdev_write_sector(entry_lba, sector)) return 0;
    return free_cluster_chain32(directory);
}

int fat32_rename_path(const char *old_path, const char *new_path)
{
    char old_leaf[13], new_leaf[13];
    u8 old_name[11], new_name[11];
    u32 old_parent, new_parent, entry_lba, entry_offset;
    int is_directory;
    u32 i;
    if (!mounted ||
        !split_file_path32(old_path, old_leaf, &old_parent) ||
        !split_file_path32(new_path, new_leaf, &new_parent) ||
        old_parent != new_parent ||
        !make_short_name32(old_leaf, old_name) ||
        !make_short_name32(new_leaf, new_name)) return 0;
    for (i = 0u; i < 11u; ++i)
        if (old_name[i] != new_name[i]) break;
    if (i == 11u) return 1;
    if (directory_lookup32(new_parent, new_name, (u32 *)0) != 0)
        return 0;
    if (find_entry_path32(old_path, (u32 *)0, &entry_lba, &entry_offset,
                          (u32 *)0, &is_directory) != 1) return 0;
    if (!blockdev_read_sector(entry_lba, sector)) return 0;
    if (sector[entry_offset] == 0xE5u ||
        ((sector[entry_offset + 11u] & ATTR_DIR) != 0u) != is_directory)
        return 0;
    for (i = 0u; i < 11u; ++i)
        sector[entry_offset + i] = new_name[i];
    return blockdev_write_sector(entry_lba, sector);
}


static int directory_is_descendant32(u32 candidate, u32 ancestor)
{
    u32 current = candidate, steps = 0u;
    while (steps++ < cluster_count) {
        u32 s, parent = 0u;
        int found = 0;
        if (current == ancestor) return 1;
        if (current == root_cluster) return 0;
        if (current < 2u || current >= cluster_count + 2u) return -1;
        if (!read_rel(cluster_lba(current), sector)) return -1;
        for (s = 0u; s < 16u; ++s) {
            const u8 *entry = &sector[s * ENTRY_SIZE];
            if (entry[0] == '.' && entry[1] == '.') {
                parent = ((u32)rd16(&entry[20]) << 16) | rd16(&entry[26]);
                found = 1;
                break;
            }
        }
        if (!found) return -1;
        current = parent < 2u ? root_cluster : parent;
    }
    return -1;
}

static int update_dotdot32(u32 directory, u32 parent)
{
    u32 s, parent_cluster = parent == root_cluster ? 0u : parent;
    if (directory < 2u || directory >= cluster_count + 2u) return 0;
    if (!read_rel(cluster_lba(directory), sector)) return 0;
    for (s = 0u; s < 16u; ++s) {
        u32 offset = s * ENTRY_SIZE;
        if (sector[offset] == '.' && sector[offset + 1u] == '.') {
            sector[offset + 20u] = (u8)(parent_cluster >> 16);
            sector[offset + 21u] = (u8)(parent_cluster >> 24);
            sector[offset + 26u] = (u8)parent_cluster;
            sector[offset + 27u] = (u8)(parent_cluster >> 8);
            return blockdev_write_sector(volume_start + cluster_lba(directory), sector);
        }
    }
    return 0;
}

int fat32_move_path(const char *old_path, const char *new_path)
{
    char old_leaf[13], new_leaf[13];
    u8 old_name[11], new_name[11], saved_entry[ENTRY_SIZE];
    u32 old_parent, new_parent, old_lba, old_offset, first_cluster;
    u32 new_lba, new_offset, i;
    int is_directory, moved_parent = 0;

    if (!mounted ||
        !split_file_path32(old_path, old_leaf, &old_parent) ||
        !split_file_path32(new_path, new_leaf, &new_parent) ||
        !make_short_name32(old_leaf, old_name) ||
        !make_short_name32(new_leaf, new_name)) return 0;
    for (i = 0u; i < 11u; ++i)
        if (old_name[i] != new_name[i]) break;
    if (i == 11u && old_parent == new_parent) return 1;
    if (directory_lookup32(new_parent, new_name, (u32 *)0) != 0) return 0;
    if (find_entry_path32(old_path, (u32 *)0, &old_lba, &old_offset,
                          &first_cluster, &is_directory) != 1) return 0;
    if (is_directory) {
        if (!validate_cluster_chain32(first_cluster)) return 0;
        if (old_parent != new_parent &&
            directory_is_descendant32(new_parent, first_cluster) != 0)
            return 0;
    } else if (first_cluster != 0u &&
               !validate_cluster_chain32(first_cluster)) {
        return 0;
    }

    if (!blockdev_read_sector(old_lba, sector)) return 0;
    for (i = 0u; i < ENTRY_SIZE; ++i)
        saved_entry[i] = sector[old_offset + i];
    if (saved_entry[0] == 0u || saved_entry[0] == 0xE5u) return 0;
    for (i = 0u; i < 11u; ++i) saved_entry[i] = new_name[i];

    if (!directory_slot32(new_parent, &new_lba, &new_offset)) return 0;
    if (!blockdev_read_sector(new_lba, sector)) return 0;
    if (sector[new_offset] != 0u && sector[new_offset] != 0xE5u) return 0;
    for (i = 0u; i < ENTRY_SIZE; ++i)
        sector[new_offset + i] = saved_entry[i];
    if (!blockdev_write_sector(new_lba, sector)) return 0;

    if (is_directory && old_parent != new_parent) {
        if (!update_dotdot32(first_cluster, new_parent)) {
            if (blockdev_read_sector(new_lba, sector)) {
                sector[new_offset] = 0xE5u;
                (void)blockdev_write_sector(new_lba, sector);
            }
            return 0;
        }
        moved_parent = 1;
    }

    if (!blockdev_read_sector(old_lba, sector)) {
        if (blockdev_read_sector(new_lba, sector)) {
            sector[new_offset] = 0xE5u;
            (void)blockdev_write_sector(new_lba, sector);
        }
        if (moved_parent) (void)update_dotdot32(first_cluster, old_parent);
        return 0;
    }
    if (sector[old_offset] == 0u || sector[old_offset] == 0xE5u) {
        if (blockdev_read_sector(new_lba, sector)) {
            sector[new_offset] = 0xE5u;
            (void)blockdev_write_sector(new_lba, sector);
        }
        if (moved_parent) (void)update_dotdot32(first_cluster, old_parent);
        return 0;
    }
    sector[old_offset] = 0xE5u;
    if (!blockdev_write_sector(old_lba, sector)) {
        if (blockdev_read_sector(new_lba, sector)) {
            sector[new_offset] = 0xE5u;
            (void)blockdev_write_sector(new_lba, sector);
        }
        if (moved_parent) (void)update_dotdot32(first_cluster, old_parent);
        return 0;
    }
    return 1;
}

int fat32_delete_path_file(const char *path)
{
    u32 entry_lba, entry_offset, first_cluster;
    int is_directory;
    if (!mounted ||
        find_entry_path32(path, (u32 *)0, &entry_lba, &entry_offset,
                          &first_cluster, &is_directory) != 1 ||
        is_directory) return 0;
    if (first_cluster != 0u && !validate_cluster_chain32(first_cluster))
        return 0;
    if (!blockdev_read_sector(entry_lba, sector)) return 0;
    if (sector[entry_offset] == 0u || sector[entry_offset] == 0xE5u ||
        (sector[entry_offset + 11u] & ATTR_DIR)) return 0;
    sector[entry_offset] = 0xE5u;
    if (!blockdev_write_sector(entry_lba, sector)) return 0;
    if (first_cluster == 0u) return 1;
    return free_cluster_chain32(first_cluster);
}
