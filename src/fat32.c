/*
 * BrightOS FAT32 read-only filesystem.
 * Supports superfloppy/primary MBR volumes, 8.3 root entries and file reads.
 * Writes are intentionally not exposed until FAT32 metadata updates are tested.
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
static u32 root_cluster;
static u8 sector[SECTOR_SIZE];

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
        if(x!=y) return 0; ++i;
    }
    return a[i]==b[i];
}
static int scan_root(const char *wanted, fat32_file_t *file, char *out, u32 cap) {
    u32 cl=root_cluster, steps=0, length=0, count=0;
    if(out && cap) out[0]='\0';
    while(cl>=2u && cl<cluster_count+2u && steps++<cluster_count) {
        u32 s;
        for(s=0;s<sectors_per_cluster;++s) {
            u32 i;
            if(!read_rel(cluster_lba(cl)+s,sector)) return -1;
            for(i=0;i<16u;++i) {
                const u8 *e=&sector[i*ENTRY_SIZE];
                char name[13];
                if(e[0]==0u) return (int)count;
                if(e[0]==0xE5u || e[11]==ATTR_LFN || (e[11]&ATTR_VOLUME)) continue;
                format_name(e,name);
                if(wanted && name_equal(wanted,name)) {
                    if(e[11]&ATTR_DIR) return 0;
                    file->name[0]='\0';
                    { u32 j=0; while(name[j] && j<12u){file->name[j]=name[j];++j;}file->name[j]='\0';}
                    file->first_cluster=((u32)rd16(&e[20])<<16)|rd16(&e[26]);
                    file->size=rd32(&e[28]); return 1;
                }
                if(out) {
                    u32 j=0;
                    while(name[j]) { if(length+1u>=cap) return -1; out[length++]=name[j++]; }
                    if((e[11]&ATTR_DIR) && length+1u<cap) out[length++]='/';
                    if(length+1u>=cap) return -1;
                    out[length++]='\n'; out[length]='\0';
                }
                ++count;
            }
        }
        {
            u32 next;
            if(!next_cluster(cl,&next) || next>=FAT_EOC) break;
            cl=next;
        }
    }
    return wanted ? 0 : (int)count;
}
int fat32_mount(void) {
    u32 total16, fats, reserved, data_sectors, entries;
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
    reserved=rd16(&sector[14]); fats=sector[16]; sectors_per_cluster=sector[13];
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
