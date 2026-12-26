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
static int __cdecl cb74(void *a, void *b, int c, void *d)
{
    if (g_n74++ < 3) printf("  cb74(%p,%p,%d,%p)\n", a, b, c, d);
    return 0;
}
/* cb2 @ +0x78 : (buf, buf2, 0, this) -> int */
static int __cdecl cb78(void *a, void *b, int c, void *d)
{
    if (g_n78++ < 6) printf("  cb78(%p,%p,%d,%p)\n", a, b, c, d);
    return 0;
}
/* cb3 @ +0x7c : (size, &out) -> int, *out = pointer */
static int __cdecl cb7c(void **out, unsigned size)
{
    void *p = malloc(size ? size : 16);
    memset(p, 0, size ? size : 16);
    *out = p;
    g_last7c = p;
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
    for (int k = 0; k < 4; k++) {
        int a3 = 0, a4 = 0;
        r = DProc((void *)obj, 100, &a3, &a4);
        printf("DRAGProcess #%d -> %d  a3=%d a4=%d\n", k, r, a3, a4);
        if (r != 0) break;
        unsigned ri = (unsigned)(DWORD_PTR)(DGetIn ? DGetIn((void *)obj) : 0);
        unsigned ro = (unsigned)(DWORD_PTR)(DGetOut ? DGetOut((void *)obj) : 0);
        printf("   GetInputRow -> %08x   GetOutputRow -> %08x\n", ri, ro);
        if (!a3) break;
        /* DRAGSetAvailableInputRow(this, n, int* out): sets obj+0x1dc = n, *out = 0 */
        int dummy = -1;
        int sr = DSetRow ? DSetRow((void *)obj, a3, &dummy) : -99;
        printf("   SetAvailableInputRow(%d) -> %d, dummy=%d\n", a3, sr, dummy);
    }
    return 0;
}
