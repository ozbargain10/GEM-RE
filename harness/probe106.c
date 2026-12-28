/* probe106 - drive the DLL end to end in a chosen mode (0xb = ROC),
 * set SetROCAdjustment(v) and record what the pipeline computes.
 *
 * usage: probe106.exe <mode> <v> <srcfile> <outfile>
 *   mode    info[0x44]: 6 = GEM family (reference), 11 = 0xb (ROC stage)
 *   v       value for the exported SetROCAdjustment (float), NaN-ish = do not call
 *   srcfile 16-bit RGB rows, 2275 x 1469 (as src.bin), or "-" to skip input
 *   outfile output rows written as raw 16-bit (1469*3*2 = 8814 bytes per call)
 *
 * Reads after the run: DAT_1032ae20 (mode), DAT_1032ae44 (ROC value),
 * ctx+0x64..0x78 (the six leakage coefficients of FUN_100192f0), the ctx
 * clamp/scale floats, the stats block passed to FUN_100192f0 (l0..l2).
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef int (__cdecl *f_new)(int,int,int);
typedef int (__cdecl *f_init)(void*,void*,void*,void*);
typedef int (__cdecl *f_one)(void*,void*);
typedef int (__cdecl *f_proc)(void*,int,void*,void*);
typedef int (__cdecl *f_def)(void*);
typedef int (__cdecl *f_setrow)(void*,int,int*);
typedef int (__cdecl *f_end)(void*,int*);
typedef void (__cdecl *f_roc)(float);
typedef void (__cdecl *f_coreinit)(short,int,int);

static unsigned g_base;
static int g_n74,g_n78,g_n7c,g_n80,g_n84;
static unsigned short *g_src; static int g_inblk=1;
static unsigned char *g_arena; static unsigned g_arena_off; static unsigned g_arena_size=160u*1024*1024;
static FILE *g_out; static int g_outrows;
static unsigned g_w=1469, g_h=2275, g_x0=252, g_y0=350;
static unsigned g_rowbytes;

static int __cdecl cb74(void *a, void *b, int c, void *d){
    g_n74++;
    if (g_inblk && a && b){
        unsigned *w=(unsigned*)a;
        unsigned x1=w[0],x2=w[1],y1=w[2],y2=w[3];
        if (x1>x2){unsigned t=x1;x1=x2;x2=t;}
        if (y1>y2){unsigned t=y1;y1=y2;y2=t;}
        unsigned nrow=y2>y1?y2-y1:0, wid=x2>x1?x2-x1:0;
        if (g_n74<20) printf("cb74[%d] x %u..%u y %u..%u buf=%p\n",g_n74,x1,x2,y1,y2,b);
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
static int __cdecl cb78(void *a, void *b, int c, void *d){
    g_n78++;
    if (g_n78<=3) printf("cb78[%d] a=%p b=%p c=%d d=%p\n",g_n78,a,b,c,d);
    if (g_n78==1 && a) {
        unsigned *q=(unsigned*)a;
        printf("  a[0..7]: %08x %08x %08x %08x %08x %08x %08x %08x\n",
               q[0],q[1],q[2],q[3],q[4],q[5],q[6],q[7]);
    }
    if (g_out && b){ fwrite(b,1,g_rowbytes,g_out); g_outrows++; }
    return 0;
}
static int __cdecl cb7c(void **out, unsigned size){
    unsigned sz = size ? ((size+15u)&~15u):16u;
    if (!g_arena) g_arena=(unsigned char*)VirtualAlloc(NULL,g_arena_size,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    if (g_arena_off+sz>g_arena_size){ printf("arena full\n"); return 1; }
    void *p=g_arena+g_arena_off; g_arena_off+=sz; memset(p,0,sz); *out=p; g_n7c++;
    if (g_n7c<20) printf("cb7c[%d] %u -> %p\n",g_n7c,size,p);
    return 0;
}
static int __cdecl cb80(void *p){ g_n80++; return 0; }
static int __cdecl cb84(void *a, unsigned n, unsigned n2, void **out){ *out=(void*)(DWORD_PTR)n; g_n84++; return 0; }

#define NBPS 8
static struct { unsigned char *addr; unsigned char orig; const char *tag; int hits; } g_bp[NBPS];
static int g_nbp, g_pending=-1;
static unsigned char g_stats[0x200]; static int g_stats_got;
static void add_bp(unsigned addr, const char *tag){
    if (g_nbp>=NBPS) return;
    g_bp[g_nbp].addr=(unsigned char*)(DWORD_PTR)addr; g_bp[g_nbp].tag=tag; g_bp[g_nbp].hits=0;
    DWORD oldp=0; VirtualProtect(g_bp[g_nbp].addr,1,PAGE_EXECUTE_READWRITE,&oldp);
    g_bp[g_nbp].orig=*g_bp[g_nbp].addr; *g_bp[g_nbp].addr=0xCC; g_nbp++;
}
static struct { unsigned ptr; unsigned char bytes[0x40]; int n; } g_uniq[64];
static int g_nuniq;
static int g_seq_n; static unsigned g_seq_ptr[400]; static unsigned char g_seq_op[400];

static LONG CALLBACK onveh(EXCEPTION_POINTERS *ep){
    PCONTEXT c=ep->ContextRecord;
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_BREAKPOINT){
        unsigned eip=(unsigned)c->Eip;
        for (int i=0;i<g_nbp;i++){
            unsigned a=(unsigned)(DWORD_PTR)g_bp[i].addr;
            if (eip==a+1||eip==a){
                g_bp[i].hits++;
                if (i==0){   /* DRAGCore call site: log the opcode sequence */
                    unsigned d3=*(unsigned*)(c->Esp+8);
                    if (g_seq_n<400){ g_seq_ptr[g_seq_n]=d3;
                        g_seq_op[g_seq_n]= d3>0x1000 ? *(unsigned char*)d3 : 0xff;
                        g_seq_n++; }
                    int found=0;
                    for (int k=0;k<g_nuniq;k++) if (g_uniq[k].ptr==d3){ g_uniq[k].n++; found=1; break; }
                    if (!found && g_nuniq<64 && d3>0x1000){
                        g_uniq[g_nuniq].ptr=d3; memcpy(g_uniq[g_nuniq].bytes,(void*)d3,0x40); g_uniq[g_nuniq].n=1; g_nuniq++;
                    }
                }
                if (i==1 && !g_stats_got){  /* FUN_100192f0 entry: param_1 = [esp+4] (cdecl) */
                    unsigned p1=*(unsigned*)(c->Esp+4);
                    if (p1>0x1000){ memcpy(g_stats,(void*)p1,0x200); g_stats_got=p1; }
                }
                *g_bp[i].addr=g_bp[i].orig; c->Eip=a; c->EFlags|=0x100; g_pending=i;
                return EXCEPTION_CONTINUE_EXECUTION;
            }
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_SINGLE_STEP){
        if (g_pending>=0){ *g_bp[g_pending].addr=0xCC; g_pending=-1; }
        c->EFlags&=~0x100; return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION){
        printf("!! AV at %08x %s %08x\n",(unsigned)c->Eip,
            ep->ExceptionRecord->ExceptionInformation[0]?"write":"read",
            (unsigned)ep->ExceptionRecord->ExceptionInformation[1]);
        return EXCEPTION_CONTINUE_SEARCH;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void dumpctx(const char *tag){
    unsigned ctx = g_base + 0x32b360;
    printf("[%s] mode=%u roc@1032ae44=%.9g  ctx44=%.6g ctx48=%.6g ctx4c=%.6g ctx58=%.6g\n",
        tag,
        *(unsigned*)(DWORD_PTR)(g_base+0x32ae20),
        *(float*)(DWORD_PTR)(g_base+0x32ae44),
        *(float*)(DWORD_PTR)(ctx+0x44), *(float*)(DWORD_PTR)(ctx+0x48),
        *(float*)(DWORD_PTR)(ctx+0x4c), *(float*)(DWORD_PTR)(ctx+0x58));
    printf("[%s] ctx+0x60..0x78:", tag);
    for (int i=0;i<8;i++) printf(" %.9g", *(float*)(DWORD_PTR)(ctx+0x60+4*i));
    printf("\n");
}

int main(int argc, char **argv){
    int mode = argc>1 ? atoi(argv[1]) : 11;
    const char *vs = argc>2 ? argv[2] : "0";
    float v = (float)atof(vs);
    int docall = !(vs[0]=='n' || vs[0]=='N');
    const char *srcfile = argc>3 ? argv[3] : "src.bin";
    const char *outfile = argc>4 ? argv[4] : "out.bin";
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
    setvbuf(stdout,NULL,_IONBF,0);
    printf("probe106 mode=%d v=%s docall=%d src=%s out=%s  SetROCAdjustment=%p\n",
           mode, vs, docall, srcfile, outfile, (void*)DROC);
    static unsigned char info[0x11c];
    FILE *f=fopen("info.bin","rb"); if(!f){printf("no info\n");return 1;}
    fread(info,1,sizeof info,f); fclose(f);
    /* geometry from info.bin */
    g_x0=*(unsigned*)(info+0x4c); g_y0=*(unsigned*)(info+0x50);
    { unsigned x2=*(unsigned*)(info+0x48), y2=*(unsigned*)(info+0x54);
      g_w=x2-g_x0; g_h=y2-g_y0; }
    g_rowbytes=g_w*3*2;
    printf("info: crop x %u.. w=%u  y %u.. h=%u  mode in file=%u  rowbytes=%u\n",
           g_x0,g_w,g_y0,g_h,*(unsigned*)(info+0x44),g_rowbytes);
    *(unsigned*)(info+0x44)=mode;
    *(unsigned*)(info+0x20)=(unsigned)(DWORD_PTR)&cb74;
    *(unsigned*)(info+0x24)=(unsigned)(DWORD_PTR)&cb78;
    *(unsigned*)(info+0x28)=(unsigned)(DWORD_PTR)&cb7c;
    *(unsigned*)(info+0x2c)=(unsigned)(DWORD_PTR)&cb80;
    *(unsigned*)(info+0x30)=(unsigned)(DWORD_PTR)&cb84;
    if (strcmp(srcfile,"-")!=0){
        FILE *fs=fopen(srcfile,"rb");
        if(fs){ g_src=malloc((size_t)g_w*g_h*6); if(fread(g_src,1,(size_t)g_w*g_h*6,fs)!=(size_t)g_w*g_h*6) printf("short src read\n"); fclose(fs);}
        else printf("no %s\n",srcfile);
    }
    int obj=DNew(2,0,0); DDef((void*)obj);
    int a3=0,a4=0; int r=DInit((void*)obj,info,&a3,&a4);
    printf("Init=%d\n",r); if(r) return 1;
    dumpctx("after Init");
    if (docall && DROC){ DROC(v); printf("called SetROCAdjustment(%.9g)\n", v); dumpctx("after SetROC(before Begin)"); }
    int b=0; r=DBeg((void*)obj,&b); printf("Begin=%d\n",r); if(r) return 1;
    dumpctx("after Begin");
    if (argc>5 && strcmp(argv[5],"core")==0){
        f_coreinit DCoreInit=(f_coreinit)GetProcAddress(h,"InitDRAGCore");
        unsigned p2=*(unsigned*)(DWORD_PTR)(g_base+0x32ae48), p3=*(unsigned*)(DWORD_PTR)(g_base+0x32ae4c);
        printf("InitDRAGCore=%p  old p2=%08x p3=%08x  mode now %u\n",(void*)DCoreInit,p2,p3,*(unsigned*)(DWORD_PTR)(g_base+0x32ae20));
        if (DCoreInit) DCoreInit((short)mode, (int)p2, (int)p3);
        dumpctx("after InitDRAGCore(mode)");
    }
    if (docall && DROC){ DROC(v); printf("called SetROCAdjustment(%.9g) again\n", v); dumpctx("after SetROC(post-Begin)"); }
    g_out=fopen(outfile,"wb");
    AddVectoredExceptionHandler(1,onveh);
    add_bp(g_base+0x3a53,"core_site");
    add_bp(g_base+0x192f0,"fade_measure");   /* FUN_100192f0 */
    for (int k=0;k<400;k++){
        int p3=0,p4=0;
        r=DProc((void*)obj,100,&p3,&p4);
        if (k<20) printf("Process#%d -> %d a3=%d\n",k,r,p3);
        if (r) break;
        if (k<6){ int d=-1; DSetRow((void*)obj,2900,&d); }
        int cc=DCom?DCom((void*)obj,0):-1;
        if (cc){ printf("complete at %d\n",k); break; }
        if (k==399) printf("no completion in 400 iters\n");
    }
    if (g_out){ fclose(g_out); g_out=NULL; }
    printf("out rows written: %d (rowbytes %u)\n", g_outrows, g_rowbytes);
    { int ec=0; printf("End -> %d err %d\n", DEnd?DEnd((void*)obj,&ec):-1, ec); }
    printf("core calls=%d  unique descriptors=%d  fade_measure hits=%d  stats=%d\n",
           g_bp[0].hits, g_nuniq, g_bp[1].hits, g_stats_got);
    dumpctx("after run");
    printf("--- op sequence (first 60) ---\n");
    for (int i=0;i<g_seq_n && i<60;i++) printf("  %2d op=%02x ptr=%08x\n", i, g_seq_op[i], g_seq_ptr[i]);
    printf("--- unique opcodes: ");
    for (int i=0;i<g_nuniq;i++) printf("%02x(%d) ", g_uniq[i].bytes[0], g_uniq[i].n);
    printf("\n");
    if (g_stats_got){
        int n=64; if (n> (int)(sizeof g_stats/4)) n=sizeof g_stats/4;
        printf("--- stats block @%08x (float[%d]) ---\n", g_stats_got, n);
        for (int i=0;i<n;i++) printf("%2d %.9g\n", i, ((float*)g_stats)[i]);
        FILE *g=fopen("fade_stats.bin","wb"); if(g){ fwrite(g_stats,1,sizeof g_stats,g); fclose(g); }
    }
    return 0;
}
