/* probe64 - log the per-block DRAGCore instruction stream during a full DRAGProcess run */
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

static unsigned g_base;
static int g_n74,g_n78,g_n7c,g_n80,g_n84;
static unsigned short *g_src; static int g_inblk=1;
static unsigned char *g_arena; static unsigned g_arena_off; static unsigned g_arena_size=160u*1024*1024;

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
                unsigned sy=(y1-350)+r;
                if (sy>=(unsigned)2275) break;
                memcpy(dst+(size_t)r*wid*3, g_src+((size_t)sy*1469+(x1-252))*3, (size_t)wid*6);
            }
        }
    }
    return 0;
}
static int __cdecl cb78(void *a, void *b, int c, void *d){ g_n78++; if (g_n78<20) printf("cb78[%d] a=%p b=%p c=%d d=%p\n",g_n78,a,b,c,d); return 0; }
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
static void add_bp(unsigned addr, const char *tag){
    if (g_nbp>=NBPS) return;
    g_bp[g_nbp].addr=(unsigned char*)(DWORD_PTR)addr; g_bp[g_nbp].tag=tag; g_bp[g_nbp].hits=0;
    DWORD oldp=0; VirtualProtect(g_bp[g_nbp].addr,1,PAGE_EXECUTE_READWRITE,&oldp);
    g_bp[g_nbp].orig=*g_bp[g_nbp].addr; *g_bp[g_nbp].addr=0xCC; g_nbp++;
}
/* unique descriptor table */
#define MAXU 64
static struct { unsigned ptr; unsigned char bytes[0x40]; int n; } g_uniq[MAXU];
static int g_nuniq;
static int g_seq_n; static unsigned g_seq_ptr[200]; static unsigned char g_seq_op[200]; static unsigned g_seq_misc[200][4];

static LONG CALLBACK onveh(EXCEPTION_POINTERS *ep){
    PCONTEXT c=ep->ContextRecord;
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_BREAKPOINT){
        unsigned eip=(unsigned)c->Eip;
        for (int i=0;i<g_nbp;i++){
            unsigned a=(unsigned)(DWORD_PTR)g_bp[i].addr;
            if (eip==a+1||eip==a){
                g_bp[i].hits++;
                if (i==0){ /* the DRAGCore call site */
                    unsigned d3=*(unsigned*)(c->Esp+8);
                    unsigned d4=*(unsigned*)(c->Esp+0xc);
                    unsigned a1=*(unsigned*)(c->Esp), a2=*(unsigned*)(c->Esp+4);
                    if (g_seq_n<200){ g_seq_ptr[g_seq_n]=d3; g_seq_op[g_seq_n]= d3>0x1000 ? *(unsigned char*)d3 : 0xff;
                        g_seq_misc[g_seq_n][0]=d4; g_seq_misc[g_seq_n][1]=a1; g_seq_misc[g_seq_n][2]=a2; g_seq_misc[g_seq_n][3]=0; g_seq_n++; }
                    int found=0;
                    for (int k=0;k<g_nuniq;k++) if (g_uniq[k].ptr==d3){ g_uniq[k].n++; found=1; break; }
                    if (!found && g_nuniq<MAXU && d3>0x1000){
                        g_uniq[g_nuniq].ptr=d3; memcpy(g_uniq[g_nuniq].bytes,(void*)d3,0x40); g_uniq[g_nuniq].n=1; g_nuniq++;
                    }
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

static int g_stage=0;
int main(void){
    HMODULE h=LoadLibraryA("C:\\Windows\\twain_32\\Nikon\\NIKONS~1.0\\DRAGNKL1.dll");
    g_base=(unsigned)(DWORD_PTR)h;
    f_new DNew=(f_new)GetProcAddress(h,"DRAGNew");
    f_init DInit=(f_init)GetProcAddress(h,"DRAGInit");
    f_one DBeg=(f_one)GetProcAddress(h,"DRAGBegin");
    f_proc DProc=(f_proc)GetProcAddress(h,"DRAGProcess");
    f_one DCom=(f_one)GetProcAddress(h,"DRAGComplete");
    f_def DDef=(f_def)GetProcAddress(h,"DRAGUseDefaultParameters");
    f_setrow DSetRow=(f_setrow)GetProcAddress(h,"DRAGSetAvailableInputRow");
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
    { FILE *fs=fopen("src.bin","rb"); if(fs){ g_src=malloc(20051850); fread(g_src,1,20051850,fs); fclose(fs);} else printf("no src.bin\n"); }
    int b=0; r=DBeg((void*)obj,&b); printf("Begin=%d\n",r); if(r) return 1;
    AddVectoredExceptionHandler(1,onveh);
    add_bp(g_base+0x3a53,"core_site");
    for (int k=0;k<400;k++){
        int p3=0,p4=0;
        r=DProc((void*)obj,100,&p3,&p4);
        if (k<12) printf("Process#%d -> %d a3=%d\n",k,r,p3);
        if (r) break;
        if (k<6){ int d=-1; DSetRow((void*)obj,2900,&d); }
        int cc=DCom?DCom((void*)obj,0):-1;
        if (cc){
            printf("stage0 complete at %d\n",k);
            if (g_stage==0){
              int ec0=0; printf("DEnd -> %d (err %d)\n", DEnd?DEnd((void*)obj,&ec0):-1, ec0);
              int a3b=0,a4b=0;
              int rr=DInit((void*)obj,info,&a3b,&a4b);
              printf("DInit again -> %d a3=%d a4=%d\n", rr,a3b,a4b);
              { FILE *fw=fopen("win2.bin","wb"); if(fw){ fwrite((void*)(DWORD_PTR)(g_base+0x32a220),4,1024,fw); fclose(fw);
                  float *wf=(float*)(DWORD_PTR)(g_base+0x32a220); float mn=wf[0],mx=wf[0],sm=0;
                  for(int q=0;q<1024;q++){ if(wf[q]<mn)mn=wf[q]; if(wf[q]>mx)mx=wf[q]; sm+=wf[q]; }
                  printf("win table min %.4f max %.4f mean %.4f\n", mn,mx,sm/1024.0f); } }
              int bb2=0; int rb=DBeg((void*)obj,&bb2);
              printf("DBeg again -> %d b=%d\n", rb,bb2);
              { void (*f_gpi)(int,void*) = (void(*)(int,void*))(DWORD_PTR)(g_base+0x114c0);
                f_gpi(3,(void*)(DWORD_PTR)(g_base+0x7119c));
                { unsigned *o=(unsigned*)obj; int hits=0;
                  for (int q=0;q<0xC00/4;q++){ unsigned v=o[q];
                    if (v>=g_base && v<g_base+0x120000) { printf("obj[%03x]=%08x\n", q*4, v); hits++; if(hits>40) break; } } }
                printf("loaded stage3 AFTER init: count byte=%u ops:", *(unsigned char*)(DWORD_PTR)(g_base+0x7119c));
                for(int i2=0;i2<12;i2++) printf(" %02x", *(unsigned char*)(DWORD_PTR)(g_base+0x7119c+i2*0xd4));
                printf("\n");
                FILE *fd=fopen("desc3.bin","wb"); if(fd){fwrite((void*)(DWORD_PTR)(g_base+0x7119c),1,0x1160,fd); fclose(fd);} }
              g_stage=1; continue;
            }
            break;
        }
        if (k==399) printf("no completion in 400 iters\n");
    }
    { int ec=0; printf("End -> %d err %d\n", DEnd?DEnd((void*)obj,&ec):-1, ec); }
    printf("core calls=%d  unique descriptors=%d\n", g_bp[0].hits, g_nuniq);
    printf("--- unique descriptors (ptr, op, count, first 0x30 bytes) ---\n");
    for (int i=0;i<g_nuniq;i++){
        printf("U%02d ptr=%08x op=%02x n=%d : ", i, g_uniq[i].ptr, g_uniq[i].bytes[0], g_uniq[i].n);
        for (int j=0;j<0x38;j++) printf("%02x", g_uniq[i].bytes[j]);
        printf("\n");
    }
    { FILE *f=fopen("desc70.bin","wb"); if(f){ fwrite((void*)(DWORD_PTR)(g_base+0x7119c),1,0x1160,f); fclose(f);} }
    /* --- context weights: ctx at base+0x32b360 --- */
    {
      unsigned ctx = g_base + 0x32b360;
      *(unsigned short*)(DWORD_PTR)(ctx+0x12) = *(unsigned short*)(DWORD_PTR)(ctx+0x10);
      { void (*f185f0)(void*,void*) = (void(*)(void*,void*))(DWORD_PTR)(g_base+0x185f0);
        void (*f186c0)(void*) = (void(*)(void*))(DWORD_PTR)(g_base+0x186c0);
        f185f0((void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)(g_base+0x32ae20));
        f186c0((void*)(DWORD_PTR)ctx);
        printf("called 185f0/186c0 with ratio=1\n"); }
      printf("mode=%u nchan=%u s10=%u s12=%u\n",
             *(unsigned*)(DWORD_PTR)(g_base+0x32ae20), *(unsigned char*)(DWORD_PTR)ctx,
             *(unsigned short*)(DWORD_PTR)(ctx+0x10), *(unsigned short*)(DWORD_PTR)(ctx+0x12));
      FILE *f=fopen("ctx_w.bin","wb");
      if(f){ fwrite((void*)(DWORD_PTR)(ctx+0xe28),4,289*3,f); fclose(f); }
      f=fopen("ctx_noise.bin","wb");
      if(f){ fwrite((void*)(DWORD_PTR)(ctx+0x9c),4,289*3,f); fclose(f); }
      f=fopen("ctx_floor.bin","wb");
      if(f){ fwrite((void*)(DWORD_PTR)(ctx+0x51c),4,289*3,f); fclose(f); }
      f=fopen("ctx_invw.bin","wb");
      if(f){ fwrite((void*)(DWORD_PTR)(ctx+0x1bb4),4,289*3,f); fclose(f); }
      printf("ctx dumps written\n");
    }

    /* --- the input LUT and its noise table --- */
    {
      unsigned ctx = g_base + 0x32b360;
      { FILE *g=fopen("noisetab.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)(g_base+0x327860),4,256*3,g); fclose(g);} }
      printf("ctx44=%.6g ctx48=%.6g ctx40=%.6g\n",
             *(float*)(DWORD_PTR)(ctx+0x44), *(float*)(DWORD_PTR)(ctx+0x48),
             *(float*)(DWORD_PTR)(ctx+0x40));
      for (int ch=0; ch<3; ch++){
        unsigned p = *(unsigned*)(DWORD_PTR)(ctx+0x2940+ch*4);
        printf("ch%d lut ptr=%08x  ctx4c=%.6g ctx58=%.6g\n", ch, p,
               *(float*)(DWORD_PTR)(ctx+0x4c+ch*4), *(float*)(DWORD_PTR)(ctx+0x58+ch*4));
        if (p > 0x1000){
          char nm[32]; sprintf(nm,"lut_%d.bin", ch);
          FILE *g=fopen(nm,"wb"); if(g){ fwrite((void*)(DWORD_PTR)p,4,65536,g); fclose(g);}
        }
      }
  { FILE *g=fopen("ctxlo.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)(ctx+0x40),4,8,g); fclose(g);} }
    }

    printf("--- first %d calls: idx op d3 arg4 a1 a2 ---\n", g_seq_n);
    for (int i=0;i<g_seq_n;i++)
        printf("  %3d op=%02x ptr=%08x arg4=%u a1=%08x a2=%08x\n", i, g_seq_op[i], g_seq_ptr[i], g_seq_misc[i][0], g_seq_misc[i][1], g_seq_misc[i][2]);
    return 0;
}
