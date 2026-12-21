#include "elf32.h"
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#define EH 52u
#define PH 32u
#define MAX_PH 32u
#define PT_LOAD 1u
#define PT_DYNAMIC 2u
#define PT_INTERP 3u
#define PT_TLS 7u
#define PF_X 1u
#define PF_W 2u
#define USER_BASE 0xC0000000u

static u16 r16(const u8 *p) { return (u16)(p[0] | ((u16)p[1] << 8)); }
static u32 r32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void w16(u8 *p, u16 v) { p[0]=(u8)v; p[1]=(u8)(v>>8); }
static void w32(u8 *p, u32 v) {
    p[0]=(u8)v; p[1]=(u8)(v>>8); p[2]=(u8)(v>>16); p[3]=(u8)(v>>24);
}
static int inside(u32 off, u32 len, u32 size) {
    return off <= size && len <= size - off;
}
static int pow2(u32 n) { return n != 0u && (n & (n-1u)) == 0u; }

int elf32_validate(const void *image, u32 size, elf32_info_t *info) {
    const u8 *b=(const u8 *)image;
    u32 entry, phoff, loads=0u, entry_ok=0u, i;
    u16 phentsize, phnum;
    elf32_info_t out;
    if (!b || size < EH) return 0;
    if (b[0]!=0x7Fu || b[1]!='E' || b[2]!='L' || b[3]!='F' ||
        b[4]!=1u || b[5]!=1u || b[6]!=1u ||
        r16(b+16)!=2u || r16(b+18)!=3u || r32(b+20)!=1u ||
        r16(b+40)!=EH) return 0;
    entry=r32(b+24); phoff=r32(b+28);
    phentsize=r16(b+42); phnum=r16(b+44);
    if (phentsize!=PH || phnum==0u || phnum>MAX_PH ||
        !inside(phoff,(u32)phnum*PH,size)) return 0;

    for (i=0u;i<phnum;++i) {
        const u8 *p=b+phoff+i*PH;
        u32 type=r32(p), off=r32(p+4), va=r32(p+8);
        u32 filesz=r32(p+16), memsz=r32(p+20), flags=r32(p+24);
        u32 align=r32(p+28), end, j;
        if (type==PT_DYNAMIC || type==PT_INTERP || type==PT_TLS) return 0;
        if (type!=PT_LOAD) continue;
        if (memsz==0u || filesz>memsz || !inside(off,filesz,size) ||
            va<USER_BASE || memsz>0xFFFFFFFFu-va ||
            (flags & ~7u)!=0u || ((flags&(PF_X|PF_W))==(PF_X|PF_W)))
            return 0;
        end=va+memsz;
        if (align>1u && (!pow2(align) || ((va-off)&(align-1u))!=0u))
            return 0;
        for (j=0u;j<i;++j) {
            const u8 *q=b+phoff+j*PH;
            if (r32(q)==PT_LOAD) {
                u32 old=r32(q+8), oldsz=r32(q+20);
                if (va<old+oldsz && old<end) return 0;
            }
        }
        if ((flags&PF_X)!=0u && entry>=va && entry<end) entry_ok=1u;
        ++loads;
    }
    if (loads==0u || !entry_ok) return 0;
    out.entry=entry; out.program_header_count=phnum;
    out.load_segment_count=loads;
    if (info) *info=out;
    return 1;
}

int elf32_self_test(void) {
    u8 b[88]; elf32_info_t info; u32 i;
    for(i=0u;i<sizeof(b);++i)b[i]=0u;
    b[0]=0x7Fu;b[1]='E';b[2]='L';b[3]='F';b[4]=1u;b[5]=1u;b[6]=1u;
    w16(b+16,2u);w16(b+18,3u);w32(b+20,1u);w32(b+24,USER_BASE);
    w32(b+28,EH);w16(b+40,EH);w16(b+42,PH);w16(b+44,1u);
    w32(b+52,PT_LOAD);w32(b+56,84u);w32(b+60,USER_BASE);
    w32(b+68,4u);w32(b+72,16u);w32(b+76,PF_X|4u);w32(b+80,1u);
    b[84]=0x90u;b[85]=0x90u;b[86]=0xC3u;b[87]=0x90u;
    if(!elf32_validate(b,sizeof(b),&info) || info.entry!=USER_BASE ||
       info.program_header_count!=1u || info.load_segment_count!=1u) return 0;
    b[0]=0u;if(elf32_validate(b,sizeof(b),0))return 0;b[0]=0x7Fu;
    if(elf32_validate(b,87u,0))return 0;
    w32(b+72,3u);if(elf32_validate(b,sizeof(b),0))return 0;w32(b+72,16u);
    w32(b+56,0xFFFFFFF0u);if(elf32_validate(b,sizeof(b),0))return 0;w32(b+56,84u);
    w32(b+60,USER_BASE-1u);if(elf32_validate(b,sizeof(b),0))return 0;w32(b+60,USER_BASE);
    w32(b+76,PF_X|PF_W);if(elf32_validate(b,sizeof(b),0))return 0;w32(b+76,PF_X|4u);
    w32(b+24,USER_BASE+32u);if(elf32_validate(b,sizeof(b),0))return 0;w32(b+24,USER_BASE);
    w16(b+44,33u);if(elf32_validate(b,sizeof(b),0))return 0;
    return 1;
}
