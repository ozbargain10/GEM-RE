/* probe84 - call FUN_100136a0 (GEM coring) directly on a synthetic buffer
 * and dump tables + output for a block-for-block comparison with the Python port. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef int (__cdecl *f_new)(int,int,int);
typedef int (__cdecl *f_init)(void*,void*,void*,void*);
typedef int (__cdecl *f_one)(void*,void*);
typedef int (__cdecl *f_def)(void*);
typedef int (__cdecl *f_end)(void*,int*);
typedef void (__cdecl *f_table)(void*);
typedef void (__cdecl *f_core)(void*, short, unsigned short, float, int);

static unsigned g_base;
static int g_n74,g_n78,g_n7c,g_n80,g_n84;
static unsigned short *g_src;
static unsigned char *g_arena; static unsigned g_arena_off; static unsigned g_arena_size=160u*1024*1024;

static int __cdecl cb74(void *a, void *b, int c, void *d){ g_n74++; return 0; }
static int __cdecl cb78(void *a, void *b, int c, void *d){ g_n78++; return 0; }
static int __cdecl cb7c(void **out, unsigned size){
    unsigned sz = size ? ((size+15u)&~15u):16u;
    if (!g_arena) g_arena=(unsigned char*)VirtualAlloc(NULL,g_arena_size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if (g_arena_off+sz>g_arena_size){ printf("arena full\n"); return 1; }
    void *p=g_arena+g_arena_off; g_arena_off+=sz; memset(p,0,sz); *out=p; g_n7c++;
    return 0;
}
static int __cdecl cb80(void *p){ g_n80++; return 0; }
static int __cdecl cb84(void *a, unsigned n, unsigned n2, void **out){ *out=(void*)(DWORD_PTR)n; g_n84++; return 0; }

static unsigned rnd_state=12345u;
static float rndf(void){ rnd_state = rnd_state*1664525u + 1013904223u; return ((float)((rnd_state>>8)&0xffff)/65536.0f)*400.0f - 200.0f; }

int main(void){
    HMODULE h=LoadLibraryA("C:\\Windows\\twain_32\\Nikon\\NIKONS~1.0\\DRAGNKL1.dll");
    if(!h){ printf("no dll\n"); return 1; }
    g_base=(unsigned)(DWORD_PTR)h;
    f_new DNew=(f_new)GetProcAddress(h,"DRAGNew");
    f_init DInit=(f_init)GetProcAddress(h,"DRAGInit");
    f_one DBeg=(f_one)GetProcAddress(h,"DRAGBegin");
    f_def DDef=(f_def)GetProcAddress(h,"DRAGUseDefaultParameters");
    f_end DEnd=(f_end)GetProcAddress(h,"DRAGEnd");
    setvbuf(stdout,NULL,_IONBF,0);
    static unsigned char info[0x11c];
    FILE *f=fopen("info.bin","rb"); if(!f){printf("no info\n");return 1;}
    fread(info,1,sizeof info,f); fclose(f);
    *(unsigned*)(info+0x20)=(unsigned)(DWORD_PTR)&cb74;
    *(unsigned*)(info+0x24)=(unsigned)(DWORD_PTR)&cb78;
    *(unsigned*)(info+0x28)=(unsigned)(DWORD_PTR)&cb7c;
    *(unsigned*)(info+0x2c)=(unsigned)(DWORD_PTR)&cb80;
    *(unsigned*)(info+0x30)=(unsigned)(DWORD_PTR)&cb84;
    int obj=DNew(2,0,0); DDef((void*)obj);
    int a3=0,a4=0; int r=DInit((void*)obj,info,&a3,&a4);
    printf("Init=%d\n",r); if(r) return 1;
    int b=0; r=DBeg((void*)obj,&b); printf("Begin=%d\n",r);

    unsigned mode_struct = g_base + 0x32ae20;
    printf("mode word before = %u\n", *(unsigned short*)(DWORD_PTR)mode_struct);
    *(unsigned short*)(DWORD_PTR)mode_struct = 8;   /* GEM */
    f_table FTable = (f_table)(DWORD_PTR)(g_base + 0x12c10);
    FTable((void*)(DWORD_PTR)mode_struct);
    printf("tables built for mode 8\n");

    /* the three tables FUN_100136a0 reads */
    { FILE *g=fopen("tab_w.bin","wb");   if(g){ fwrite((void*)(DWORD_PTR)(g_base+0x328fa0),4,153,g); fclose(g);} }
    { FILE *g=fopen("tab_t1.bin","wb");  if(g){ fwrite((void*)(DWORD_PTR)(g_base+0x328660),4,153,g); fclose(g);} }
    { FILE *g=fopen("tab_t2.bin","wb");  if(g){ fwrite((void*)(DWORD_PTR)(g_base+0x329d80),4,153,g); fclose(g);} }
    printf("scale=%.9g\n", *(float*)(DWORD_PTR)(g_base+0x3298c4));

    f_core FCore = (f_core)(DWORD_PTR)(g_base + 0x136a0);
    /* synthetic 3 x 289 complex buffer, scaled to the magnitudes that occur
       in a real scan's VST domain (median |bin| 0.2 .. 3.2). */
    static float base[3][289][2];
    for (int c=0;c<3;c++) for (int k=0;k<289;k++){ base[c][k][0]=rndf(); base[c][k][1]=rndf(); }
    /* median |bin| of base */
    { static float m[867]; int n=0;
      for (int c=0;c<3;c++) for (int k=0;k<289;k++) m[n++]= (float)sqrt((double)base[c][k][0]*base[c][k][0]+(double)base[c][k][1]*base[c][k][1]);
      /* crude median: sort */
      for (int i=1;i<n;i++){ float v=m[i]; int j=i-1; while(j>=0&&m[j]>v){m[j+1]=m[j];j--;} m[j+1]=v; }
      printf("base median |bin| = %.4f\n", m[n/2]);
      double targets[4] = {0.2, 0.44, 1.0, 3.2};
      float strengths[3] = {0.05f, 0.2f, 0.6f};
      for (int t=0;t<4;t++){
        double sc = targets[t]/m[n/2];
        static float buf[3][289][2];
        for (int c=0;c<3;c++) for (int k=0;k<289;k++){ buf[c][k][0]=(float)(base[c][k][0]*sc); buf[c][k][1]=(float)(base[c][k][1]*sc); }
        char nm[64]; sprintf(nm,"m_in_%d.bin", t);
        { FILE *g=fopen(nm,"wb"); if(g){ fwrite(buf,1,sizeof buf,g); fclose(g);} }
        for (int s=0;s<3;s++){
          static float copy[3][289][2];
          memcpy(copy, buf, sizeof buf);
          FCore((void*)copy, 8, 3, strengths[s], 1);
          sprintf(nm,"m_out_%d_%d.bin", t, s);
          { FILE *g=fopen(nm,"wb"); if(g){ fwrite(copy,1,sizeof copy,g); fclose(g);} }
          printf("target %.2f strength %.2f -> %s\n", targets[t], strengths[s], nm);
        }
      }
    }
    DEnd?DEnd((void*)obj,&b):-1;
    return 0;
}
