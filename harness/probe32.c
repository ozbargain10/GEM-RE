/* probe8.c - standalone DRAGNKL1 harness under Wine on the host (no VM).
 * Real info struct template (info.bin) + naive but real callbacks so that
 * DRAGInit can complete and we can watch how far the pipeline goes.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (__cdecl *f_new)(int, int, int);
typedef int (__cdecl *f_init)(void *, void *, void *, void *);
typedef int (__cdecl *f_one)(void *, void *);
typedef int (__cdecl *f_proc)(void *, int, void *, void *);
typedef int (__cdecl *f_def)(void *);
typedef int (__cdecl *f_flt)(void *, int, float);

static int g_n7c, g_n84, g_n74, g_n78, g_n80;
static void *g_last7c, *g_last84;

/* cb1 @ +0x74 : (struct*, buf, 0, this) -> int */
static unsigned g_base;
static int g_inblk=0; static int g_dumped=0;
static int __cdecl cb74(void *a, void *b, int c, void *d)
{
    if (g_inblk && b && c > 0 && c <= 4096) {
        unsigned short *p = (unsigned short *)b;
        unsigned nn = (c > 72 ? 72u : (unsigned)c);
        unsigned n = (unsigned)(nn * 1469u * 3u);
        for (unsigned i = 0; i < n; i++) p[i] = (unsigned short)(100 + (i % 4000));
        if (g_n74 < 5) printf("  cb74 FILLED %p with %d rows\n", b, c);
    }
    if (g_n74++ < 30) {
        printf("  cb74 n=%d (%p,%p,%d,%p) ret_rva=%08x", g_n74, a, b, c, d,
            (unsigned)(DWORD_PTR)__builtin_return_address(0) - g_base);
        if (b) { unsigned short *q=(unsigned short*)b; printf("  data %04x %04x %04x", q[0],q[1],q[2]); }
        printf("\n");
    }
    return 0;
}
/* cb2 @ +0x78 : (buf, buf2, 0, this) -> int */
static int __cdecl cb78(void *a, void *b, int c, void *d)
{
    g_n78++;
    if (g_inblk && !g_dumped && b) {
        g_dumped = 1;
        FILE *f = fopen("blkout2.bin", "wb");
        if (f) { fwrite(b, 1, 20051850, f); fclose(f); printf("  cb78[blk] dumped 20051850 bytes -> blkout2.bin\n"); }
        return 1;
    }
    if (g_n78 < 10) {
        printf("  cb78 n=%d (%p,%p,%d,%p) ret_rva=%08x\n", g_n78, a, b, c, d,
            (unsigned)(DWORD_PTR)__builtin_return_address(0) - g_base);
        if (b) { unsigned short *q=(unsigned short*)b; printf("    bytes: %04x %04x %04x %04x %04x %04x %04x %04x\n", q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7]); }
    }
    return 0;
}
/* cb3 @ +0x7c : (size, &out) -> int, *out = pointer */
static unsigned char *g_arena;
static unsigned g_arena_size = 160u * 1024u * 1024u;
static unsigned g_arena_off;
static int __cdecl cb7c(void **out, unsigned size)
{
    unsigned sz = size ? ((size + 15u) & ~15u) : 16u;
    if (!g_arena) { g_arena = (unsigned char *)VirtualAlloc(NULL, g_arena_size, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE); printf("arena %p (%u)\n", g_arena, g_arena_size); }
    if (g_arena_off + sz > g_arena_size) { printf("arena full\n"); return 1; }
    void *p = g_arena + g_arena_off;
    g_arena_off += sz;
    memset(p, 0, sz);
    *out = p;
    g_last7c = p;
    if (size == 20051850) {
        unsigned short *inp = (unsigned short *)p;
        unsigned px = 1469u * 2275u; /* pixels per channel */
        for (unsigned r = 0; r < 2275u; r++)
            for (unsigned cc = 0; cc < 1469u; cc++) {
                unsigned idx = (r*1469u + cc) * 3u;
                inp[idx+0] = (unsigned short)(1000u + r);
                inp[idx+1] = 2000;
                inp[idx+2] = 3000;
            }
        printf("  cb7c: filled row-ramp input (%u px)\n", px);
    }
    printf("  cb7c size=%u -> %p (n=%d)\n", size, p, ++g_n7c);
    return 0;
}
/* cb4 @ +0x80 : (ptr) -> int  (free) */
static int __cdecl cb80(void *p)
{
    if (g_n80++ < 10) printf("  cb80(%p)\n", p);
    return 0;
}
/* cb5 @ +0x84 : (a, n, n2, &out) -> int, *out = pointer */
static int __cdecl cb84(void *a, unsigned n, unsigned n2, void **out)
{
    /* the DLL passes (base, limit, limit, &out) and then requires *out >= base */
    *out = (void *)(DWORD_PTR)n;
    printf("  cb84(%p,%u,%u) -> echo %p (n=%d)\n", a, n, n2, *out, ++g_n84);
    return 0;
}

int main(void)
{
    HINSTANCE h = LoadLibraryA("C:\\Windows\\twain_32\\Nikon\\NIKONS~1.0\\DRAGNKL1.dll");
    g_base = (unsigned)(DWORD_PTR)h;
    if (!h) { printf("LoadLibrary failed %lu\n", GetLastError()); return 1; }
    f_new  DNew  = (f_new)GetProcAddress(h, "DRAGNew");
    f_init DInit = (f_init)GetProcAddress(h, "DRAGInit");
    f_one  DBeg  = (f_one)GetProcAddress(h, "DRAGBegin");
    f_proc DProc = (f_proc)GetProcAddress(h, "DRAGProcess");
    f_one  DCom  = (f_one)GetProcAddress(h, "DRAGComplete");
    f_def  DDef  = (f_def)GetProcAddress(h, "DRAGUseDefaultParameters");
    f_flt  DFlt  = (f_flt)GetProcAddress(h, "DRAGSetFloatParameter");
    typedef void *(__cdecl *f_get)(void *);
    f_get  DGetIn = (f_get)GetProcAddress(h, "DRAGGetCurrentInputRow");
    f_get  DGetOut = (f_get)GetProcAddress(h, "DRAGGetCurrentOutputRow");
    typedef int (__cdecl *f_setrow)(void *, int, int *);
    f_setrow DSetRow = (f_setrow)GetProcAddress(h, "DRAGSetAvailableInputRow");
    if (!DNew || !DInit) return 1;
    setvbuf(stdout, NULL, _IONBF, 0);

    static unsigned char info[0x11c];
    FILE *f = fopen("info.bin", "rb");
    if (!f) { printf("no info.bin\n"); return 1; }
    fread(info, 1, sizeof info, f);
    fclose(f);
    printf("info.bin: size=%04x ch=%u flag=%u bits=%u dpi=%u\n",
           *(unsigned short *)info, *(unsigned *)(info+4), *(unsigned *)(info+8),
           *(unsigned *)(info+0xc), *(unsigned *)(info+0x10));

    *(unsigned *)(info + 0x20) = (unsigned)(DWORD_PTR)&cb74;
    *(unsigned *)(info + 0x24) = (unsigned)(DWORD_PTR)&cb78;
    *(unsigned *)(info + 0x28) = (unsigned)(DWORD_PTR)&cb7c;
    *(unsigned *)(info + 0x2c) = (unsigned)(DWORD_PTR)&cb80;
    *(unsigned *)(info + 0x30) = (unsigned)(DWORD_PTR)&cb84;

    int obj = DNew(2, 0, 0);
    printf("DRAGNew(2)=%d\n", obj);
    if (!obj) return 1;
    printf("DRAGUseDefaultParameters=%d\n", DDef((void *)obj));

    int a3 = 0, a4 = 0;
    int r = DInit((void *)obj, info, &a3, &a4);
    printf("DRAGInit -> %d (a3=%d a4=%d)\n", r, a3, a4);
    if (r != 0) return 0;

    int b = 0;
    r = DBeg((void *)obj, &b);
    printf("DRAGBegin -> %d (b=%d)\n", r, b);
    if (r != 0) return 0;

    /* query phase: how many input rows should be supplied */
    for (int k = 0; k < 400; k++) {
        int a3 = 0, a4 = 0;
        r = DProc((void *)obj, 100, &a3, &a4);
        if (k < 5 || k % 40 == 0) printf("DRAGProcess #%d -> %d  a3=%d a4=%d\n", k, r, a3, a4);
        if (r != 0) break;
        unsigned ri = (unsigned)(DWORD_PTR)(DGetIn ? DGetIn((void *)obj) : 0);
        unsigned ro = (unsigned)(DWORD_PTR)(DGetOut ? DGetOut((void *)obj) : 0);
        if (k < 5 || k % 40 == 0) printf("   GetInputRow -> %08x   GetOutputRow -> %08x\n", ri, ro);
        if (!a3) break;
        /* DRAGSetAvailableInputRow(this, n, int* out): sets obj+0x1dc = n, *out = 0 */
        int dummy = -1;
        int sr = DSetRow ? DSetRow((void *)obj, 2900, &dummy) : -99;
        if (k < 5) printf("   SetAvailableInputRow(2900) -> %d, dummy=%d\n", sr, dummy);
    }
    printf("complete -> %d\n", DCom ? DCom((void *)obj, 0) : -99);
    {
        HMODULE hm = GetModuleHandleA("DRAGNKL1.dll");
        if (hm) {
            typedef int (__attribute__((thiscall)) *fn_blk)(void *, void *, void *, int);
            fn_blk blk = (fn_blk)((char *)hm + 0x30e0);
            unsigned req[24]; unsigned rng[8];
            memset(req, 0, sizeof req); memset(rng, 0, sizeof rng);
            req[0] = 2275; req[1] = 1469;
            req[4] = 252; req[5] = 1721; req[6] = 350; req[7] = 2625;
            rng[1] = 1469; rng[2] = 2275; rng[3] = 3;
            { int d2=-1; DSetRow((void*)obj, 2275, &d2); }
            g_inblk = 1;
            printf("calling blk ...\n"); fflush(stdout);
            int br = blk((void *)obj, req, rng, 2275);
            printf("blk -> %d (cb74 total %d, cb78 total %d)\n", br, g_n74, g_n78);
        }
    }
    {
        FILE *f = fopen("obj.bin", "wb");
        if (f) { fwrite((void *)obj, 1, 0x2000, f); fclose(f); }
        printf("object dumped\n");
    }
    {
        FILE *f = fopen("arena.bin", "wb");
        if (f) { fwrite(g_arena, 1, g_arena_off, f); fclose(f); }
        printf("arena dumped: %u bytes used\n", g_arena_off);
    }
    return 0;
}
