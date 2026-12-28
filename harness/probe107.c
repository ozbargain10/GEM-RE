/* probe107 - after the measure stage, call the ROC row transform FUN_10016830
 * directly on gem0 tiles for a sweep of SetROCAdjustment values.
 *
 * usage: probe107.exe <v> <srcfile> <outprefix> [mode]
 *   v        SetROCAdjustment value (float)
 *   srcfile  16-bit RGB rows 2275x1469 (src_gem0.bin)
 *   outprefix  files written: <p>_lut{0,1,2}.bin (65536 float), <p>_in.bin,
 *            <p>_out.bin (tiles: 3x256 u16 in, 3x256 float out), <p>_ctx.txt
 *   mode     optional: call InitDRAGCore(mode,..) after Begin (default: none,
 *            the DLL's own mode survives)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int (__cdecl *f_new)(int,int,int);
typedef int (__cdecl *f_init)(void*,void*,void*,void*);
typedef int (__cdecl *f_one)(void*,void*);
typedef int (__cdecl *f_proc)(void*,int,void*,void*);
typedef int (__cdecl *f_def)(void*);
typedef int (__cdecl *f_setrow)(void*,int,int*);
typedef int (__cdecl *f_end)(void*,int*);
typedef void (__cdecl *f_roc)(float);
typedef void (__cdecl *f_coreinit)(short,int,int);
typedef void (__cdecl *f_rowxform)(void*,void*,void*,void*,int);

static unsigned g_base;
static int g_n74,g_n78,g_n7c,g_n80,g_n84;
static unsigned short *g_src; static int g_inblk=1;
static unsigned char *g_arena; static unsigned g_arena_off; static unsigned g_arena_size=160u*1024*1024;
static unsigned g_w=1469, g_h=2275, g_x0=252, g_y0=350;

static int __cdecl cb74(void *a, void *b, int c, void *d){
    g_n74++;
    if (g_inblk && a && b){
        unsigned *w=(unsigned*)a;
        unsigned x1=w[0],x2=w[1],y1=w[2],y2=w[3];
        if (x1>x2){unsigned t=x1;x1=x2;x2=t;}
        if (y1>y2){unsigned t=y1;y1=y2;y2=t;}
        unsigned nrow=y2>y1?y2-y1:0, wid=x2>x1?x2-x1:0;
        if (nrow && wid && g_src){
            unsigned short *dst=(unsigned short*)b;
            for (unsigned r=0;r<nrow;r++){
                unsigned sy=(y1-g_y0)+r;
                if (sy>=g_h) break;
                memcpy(dst+(size_t)r*wid*3, g_src+((size_t)sy*g_w+(x1-g_x0))*3, (size_t)wid*6);
            }
        }
    }
    return 0;
}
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

int main(int argc, char **argv){
    float v = argc>1 ? (float)atof(argv[1]) : 0.0f;
    const char *srcfile = argc>2 ? argv[2] : "src_gem0.bin";
    const char *pref = argc>3 ? argv[3] : "roc";
    int mode = argc>4 ? atoi(argv[4]) : -1;
    HMODULE h=LoadLibraryA("C:\\Windows\\twain_32\\Nikon\\NIKONS~1.0\\DRAGNKL1.dll");
    if(!h){ printf("no dll\n"); return 1; }
    g_base=(unsigned)(DWORD_PTR)h;
    f_new DNew=(f_new)GetProcAddress(h,"DRAGNew");
    f_init DInit=(f_init)GetProcAddress(h,"DRAGInit");
    f_one DBeg=(f_one)GetProcAddress(h,"DRAGBegin");
    f_proc DProc=(f_proc)GetProcAddress(h,"DRAGProcess");
    f_one DCom=(f_one)GetProcAddress(h,"DRAGComplete");
    f_def DDef=(f_def)GetProcAddress(h,"DRAGUseDefaultParameters");
    f_setrow DSetRow=(f_setrow)GetProcAddress(h,"DRAGSetAvailableInputRow");
    f_end DEnd=(f_end)GetProcAddress(h,"DRAGEnd");
    f_roc DROC=(f_roc)GetProcAddress(h,"SetROCAdjustment");
    f_coreinit DCoreInit=(f_coreinit)GetProcAddress(h,"InitDRAGCore");
    f_rowxform XForm=(f_rowxform)(DWORD_PTR)(g_base+0x16830);
    setvbuf(stdout,NULL,_IONBF,0);
    printf("probe107 v=%.9g src=%s prefix=%s mode=%d\n", v, srcfile, pref, mode);
    static unsigned char info[0x11c];
    FILE *f=fopen("info.bin","rb"); if(!f){printf("no info\n");return 1;}
    fread(info,1,sizeof info,f); fclose(f);
    g_x0=*(unsigned*)(info+0x4c); g_y0=*(unsigned*)(info+0x50);
    { unsigned x2=*(unsigned*)(info+0x48), y2=*(unsigned*)(info+0x54);
      g_w=x2-g_x0; g_h=y2-g_y0; }
    printf("info: crop x %u w=%u y %u h=%u\n", g_x0,g_w,g_y0,g_h);
    *(unsigned*)(info+0x20)=(unsigned)(DWORD_PTR)&cb74;
    *(unsigned*)(info+0x24)=(unsigned)(DWORD_PTR)&cb78;
    *(unsigned*)(info+0x28)=(unsigned)(DWORD_PTR)&cb7c;
    *(unsigned*)(info+0x2c)=(unsigned)(DWORD_PTR)&cb80;
    *(unsigned*)(info+0x30)=(unsigned)(DWORD_PTR)&cb84;
    { FILE *fs=fopen(srcfile,"rb");
      if(fs){ g_src=malloc((size_t)g_w*g_h*6);
              if(fread(g_src,1,(size_t)g_w*g_h*6,fs)!=(size_t)g_w*g_h*6) printf("short src read\n");
              fclose(fs);} else { printf("no %s\n",srcfile); return 1; } }
    int obj=DNew(2,0,0); DDef((void*)obj);
    int a3=0,a4=0; int r=DInit((void*)obj,info,&a3,&a4);
    printf("Init=%d mode now %u\n",r,*(unsigned*)(DWORD_PTR)(g_base+0x32ae20)); if(r) return 1;
    int b=0; r=DBeg((void*)obj,&b); printf("Begin=%d\n",r); if(r) return 1;
    if (mode>=0 && DCoreInit){ DCoreInit((short)mode,0,0); printf("InitDRAGCore(%d) -> mode %u\n", mode, *(unsigned*)(DWORD_PTR)(g_base+0x32ae20)); }
    for (int k=0;k<400;k++){
        int p3=0,p4=0;
        r=DProc((void*)obj,100,&p3,&p4);
        if (r) { printf("Process err %d at %d\n", r, k); break; }
        if (k<6){ int d=-1; DSetRow((void*)obj,2900,&d); }
        int cc=DCom?DCom((void*)obj,0):-1;
        if (cc){ printf("measure pass complete at iter %d (a3=%d)\n",k,p3); break; }
    }
    unsigned ctx = g_base + 0x32b360;
    unsigned mb  = g_base + 0x32ae20;
    printf("after measure: mode=%u roc=%.9g ctx44=%.6g ctx48=%.6g ctx4c=%.9g ctx58=%.9g\n",
        *(unsigned*)(DWORD_PTR)mb, *(float*)(DWORD_PTR)(mb+0x24),
        *(float*)(DWORD_PTR)(ctx+0x44), *(float*)(DWORD_PTR)(ctx+0x48),
        *(float*)(DWORD_PTR)(ctx+0x4c), *(float*)(DWORD_PTR)(ctx+0x58));
    printf("coeffs ctx+0x64..0x78:");
    for (int i=0;i<6;i++) printf(" %.9g", *(float*)(DWORD_PTR)(ctx+0x64+4*i));
    printf("\n");
    printf("lut ptrs %08x %08x %08x\n", *(unsigned*)(DWORD_PTR)(ctx+0x2940),
           *(unsigned*)(DWORD_PTR)(ctx+0x2944), *(unsigned*)(DWORD_PTR)(ctx+0x2948));
    /* write the LUTs and ctx snapshot */
    { char nm[512]; sprintf(nm,"%s_lut.bin",pref);
      FILE *g=fopen(nm,"wb");
      if(g){ for(int ch=0;ch<3;ch++){ unsigned p=*(unsigned*)(DWORD_PTR)(ctx+0x2940+ch*4);
                    if(p>0x1000) fwrite((void*)(DWORD_PTR)p,4,65536,g); } fclose(g); }
      sprintf(nm,"%s_ctx.bin",pref); g=fopen(nm,"wb");
      if(g){ fwrite((void*)(DWORD_PTR)ctx,1,0x4000,g); fclose(g); }
    }
    /* ROC gain */
    if (DROC){ DROC(v); printf("SetROCAdjustment(%.9g) -> %.9g\n", v, *(float*)(DWORD_PTR)(mb+0x24)); }
    /* tiles */
    static unsigned short in[3][256]; static float out[3][256];
    char fn1[512], fn2[512]; sprintf(fn1,"%s_in.bin",pref); sprintf(fn2,"%s_out.bin",pref);
    FILE *fi=fopen(fn1,"wb"); FILE *fo=fopen(fn2,"wb");
    int ntx=0;
    int xs[6]={0, 293, 586, 879, 1100, 1300};
    int ys[6]={0, 455, 910, 1365, 1820, 2200};
    int first=1;
    double sin[3]={0},sout[3]={0};
    for (int iy=0; iy<6; iy++) for (int ix=0; ix<6; ix++){
        int tx=xs[ix], ty=ys[iy];
        for (int ch=0; ch<3; ch++) for (int k=0;k<256;k++){
            int rr=k/16, cc=k%16;
            in[ch][k]=g_src[((size_t)(ty+rr)*g_w + (tx+cc))*3 + ch];
        }
        memset(out,0,sizeof out);
        XForm((void*)in, (void*)out, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, first);
        first=0;
        fwrite(in,2,768,fi); fwrite(out,4,768,fo);
        ntx++;
        for (int ch=0; ch<3; ch++) for (int k=0;k<256;k++){ sin[ch]+=in[ch][k]; sout[ch]+=out[ch][k]; }
    }
    fclose(fi); fclose(fo);
    printf("tiles=%d  mean in16: %.2f %.2f %.2f   mean out(VST): %.6g %.6g %.6g\n",
        ntx, sin[0]/ntx/256, sin[1]/ntx/256, sin[2]/ntx/256,
        sout[0]/ntx/256, sout[1]/ntx/256, sout[2]/ntx/256);
    return 0;
}
