/* probe108 - the level LUT (ctx+0x659c/65a0/65a4) and the per-channel ramp
 * (ctx+0x2950 min[3], ctx+0x295c max[3]) that FUN_100156a0 (opcode 0x0b,
 * the ROC stage) applies after the unmix.
 *
 * Static finding (see roc-re/ROC.md, 2026-12-29): DRAGCore case 0x0b calls
 *   FUN_10016e20(setup)
 *   FUN_10016230(*(float**)(packet+0x40+nch*4), ctx, &mode, 0)   <- builds both
 * and FUN_10016230 writes the ramp and then calls FUN_10015cc0 three times to
 * fill the three 65536-float level LUTs.  FUN_100156a0 reads them.
 *
 * This probe:
 *   1. does the measure pass in mode 11 (as probe107),
 *   2. prints the ctx header, the ramp, the three level-LUT pointers and the
 *      first/last entries (the ramp is still zero here - 0x16230 has not run),
 *   3. with "build": builds a reference block from the source image (dims from
 *      ctx+0x14/0x16, values = ctx+0x2940 VST LUT of the source), calls
 *      FUN_10016230 on it, prints the ramp and dumps the three LUTs to
 *      <pref>_lvllut.bin (3 x 65536 float),
 *   4. runs the 36 gem0 tiles through FUN_10016830 then FUN_100156a0 (as the
 *      DLL does in case 0x0b) and writes <pref>_in.bin / <pref>_out.bin,
 *   5. prints one packet dump per unique opcode seen at the DRAGCore call site
 *      (3rd arg = packet): bytes 0..0x5f, with the u32 fields at 0x40..0x5c.
 *
 * usage: probe108.exe <v> <srcfile> <prefix> [mode] [build]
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
typedef void (__cdecl *f_rowxform)(void*,void*,void*,void*,int);
typedef void (__cdecl *f_build)(void*,void*,void*,int);
typedef void (__cdecl *f_level)(void*,void*,int);
typedef void (__cdecl *f_unmix)(void*,void*,void*,void*);

static unsigned g_base;
static int g_n74,g_n78,g_n7c,g_n80,g_n84;
static unsigned short *g_src; static int g_inblk=1;
static unsigned char *g_arena; static unsigned g_arena_off; static unsigned g_arena_size=160u*1024*1024;
static unsigned g_w=1469, g_h=2275, g_x0=252, g_y0=350;
/* probe118: the block fetch rects, in the order the DLL asks for them */
static unsigned g_rect[40000][4]; static int g_nrect=0;
/* probe118: the op-00 row-pointer arrays and the block pixels they point at */
static unsigned g_arg1[400][48]; static unsigned short g_blkraw[400][768]; static int g_narg1=0;

static int __cdecl cb74(void *a, void *b, int c, void *d){
    g_n74++;
    if (g_inblk && a && b){
        unsigned *w=(unsigned*)a;
        unsigned x1=w[0],x2=w[1],y1=w[2],y2=w[3];
        if (g_nrect<40000){ g_rect[g_nrect][0]=w[0]; g_rect[g_nrect][1]=w[1]; g_rect[g_nrect][2]=w[2]; g_rect[g_nrect][3]=w[3]; g_nrect++; }
        if (x1>x2){unsigned t=x1;x1=x2;x2=t;}
        if (y1>y2){unsigned t=y1;y1=y2;y2=t;}
        unsigned nrow=y2>y1?y2-y1:0, wid=x2>x1?x2-x1:0;
        if (nrow && wid && g_src){
            /* probe119: PLANAR fill - [channel][row][wid] */
            unsigned short *dst=(unsigned short*)b;
            for (unsigned c=0;c<3;c++)
              for (unsigned r=0;r<nrow;r++){
                unsigned sy=(y1-g_y0)+r;
                if (sy>=g_h) break;
                unsigned short *drow = dst + ((size_t)c*nrow + r)*wid;
                unsigned short *srow = g_src + ((size_t)sy*g_w+(x1-g_x0))*3 + c;
                for (unsigned x=0;x<wid;x++) drow[x]=srow[x*3];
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

/* packet capture at the DRAGCore call site (breakpoint on the call) */
#define NPK 256
static struct { unsigned ptr; unsigned char b[0x60]; int n; } g_pk[NPK];
static int g_npk;
static struct { unsigned char *addr; unsigned char orig; } g_bp1;
static unsigned char *g_bpaddr;
static int g_pending; static int g_bphits;

static LONG CALLBACK onveh(EXCEPTION_POINTERS *ep){
    PCONTEXT c=ep->ContextRecord;
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_BREAKPOINT){
        unsigned eip=(unsigned)c->Eip;
        if (g_bpaddr && (eip==(unsigned)(DWORD_PTR)g_bpaddr+1 || eip==(unsigned)(DWORD_PTR)g_bpaddr)){
            /* at EIP = the call instruction the stack holds arg1 at [esp] */
            unsigned pkt = *(unsigned*)(c->Esp+8);   /* 3rd arg of DRAGCore */
            g_bphits++;
            if (pkt>0x1000 && *(unsigned char*)pkt==0x00 && g_narg1<400){
                unsigned a1=*(unsigned*)(c->Esp);
                if (a1>0x1000){
                    for (int i=0;i<48;i++){
                        unsigned rp=*(unsigned*)(a1+4*i);
                        g_arg1[g_narg1][i]=rp;
                        if (rp>0x1000) memcpy(g_blkraw[g_narg1]+i*16, (void*)(DWORD_PTR)rp, 32);
                    }
                    g_narg1++;
                }
            }
            if (g_bphits<=5) printf("  bp hit eip=%08x esp=%08x a1=%08x a2=%08x a3=%08x a4=%08x\n", eip, (unsigned)c->Esp,
                *(unsigned*)(c->Esp), *(unsigned*)(c->Esp+4), pkt, *(unsigned*)(c->Esp+12));
            if (pkt>0x1000){
                int found=0;
                for (int k=0;k<g_npk;k++) if (g_pk[k].ptr==pkt){ g_pk[k].n++; found=1; break; }
                if (!found && g_npk<NPK){
                    g_pk[g_npk].ptr=pkt; g_pk[g_npk].n=1;
                    memcpy(g_pk[g_npk].b, (void*)pkt, 0x60);
                    g_npk++;
                }
            }
            *g_bpaddr=g_bp1.orig; c->Eip=(unsigned)(DWORD_PTR)g_bpaddr; c->EFlags|=0x100; g_pending=1;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (ep->ExceptionRecord->ExceptionCode==EXCEPTION_SINGLE_STEP){
        if (g_pending){ *g_bpaddr=0xCC; g_pending=0; }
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

static void fstats(const char *tag, float *p, size_t n){
    float mn=p[0], mx=p[0]; double s=0;
    for (size_t i=0;i<n;i++){ if (p[i]<mn) mn=p[i]; if (p[i]>mx) mx=p[i]; s+=p[i]; }
    printf("[%s] n=%zu  min=%.6g max=%.6g mean=%.6g  first: %.5g %.5g %.5g %.5g %.5g %.5g\n",
        tag, n, mn, mx, s/n, p[0],p[1],p[2],p[3],p[4],p[5]);
}

static void dump_ramp(const char *tag, unsigned ctx){
    printf("[%s] ramp min(0x2950)=%.9g %.9g %.9g  max(0x295c)=%.9g %.9g %.9g\n", tag,
        *(float*)(DWORD_PTR)(ctx+0x2950), *(float*)(DWORD_PTR)(ctx+0x2954), *(float*)(DWORD_PTR)(ctx+0x2958),
        *(float*)(DWORD_PTR)(ctx+0x295c), *(float*)(DWORD_PTR)(ctx+0x2960), *(float*)(DWORD_PTR)(ctx+0x2964));
    printf("[%s] q+2968..: %.9g %.9g %.9g %.9g\n", tag,
        *(float*)(DWORD_PTR)(ctx+0x2968), *(float*)(DWORD_PTR)(ctx+0x296c),
        *(float*)(DWORD_PTR)(ctx+0x2970), *(float*)(DWORD_PTR)(ctx+0x2974));
    for (int ch=0; ch<3; ch++){
        unsigned p = *(unsigned*)(DWORD_PTR)(ctx+0x659c+4*ch);
        if (p>0x1000){
            float *f=(float*)(DWORD_PTR)p;
            printf("[%s] lvl LUT[%d] @%08x: 0=%.6g 1=%.6g 100=%.6g 32768=%.6g 65534=%.6g 65535=%.6g\n",
                tag, ch, p, f[0], f[1], f[100], f[32768], f[65534], f[65535]);
        } else printf("[%s] lvl LUT[%d] ptr=%08x\n", tag, ch, p);
    }
}

int main(int argc, char **argv){
    float v = argc>1 ? (float)atof(argv[1]) : 0.0f;
    const char *srcfile = argc>2 ? argv[2] : "src_gem0.bin";
    const char *pref = argc>3 ? argv[3] : "p108";
    int mode = argc>4 ? atoi(argv[4]) : -1;
    int build = 0;
    if (argc>5) { if (strcmp(argv[5],"build")==0) build=1; else if (strcmp(argv[5],"build2")==0) build=2; else if (strcmp(argv[5],"build3")==0) build=3; else if (strcmp(argv[5],"build4")==0) build=4; else if (strcmp(argv[5],"live")==0) build=5; }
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
    f_roc DROC=(f_roc)GetProcAddress(h,"SetROCAdjustment");
    f_coreinit DCoreInit=(f_coreinit)GetProcAddress(h,"InitDRAGCore");
    f_rowxform XForm=(f_rowxform)(DWORD_PTR)(g_base+0x16830);
    f_build Build=(f_build)(DWORD_PTR)(g_base+0x16230);
    f_level Level=(f_level)(DWORD_PTR)(g_base+0x156a0);
    f_unmix Unmix=(f_unmix)(DWORD_PTR)(g_base+0x16e20);
    f_build Build2=(f_build)(DWORD_PTR)(g_base+0x16230);
    setvbuf(stdout,NULL,_IONBF,0);
    printf("probe119 v=%.9g src=%s prefix=%s mode=%d build=%d\n", v, srcfile, pref, mode, build);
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

    /* breakpoint on the DRAGCore call site to capture the opcode packets */
    AddVectoredExceptionHandler(1,onveh);
    g_bpaddr=(unsigned char*)(DWORD_PTR)(g_base+0x3a53);
    { DWORD oldp=0; VirtualProtect(g_bpaddr,1,PAGE_EXECUTE_READWRITE,&oldp); g_bp1.orig=*g_bpaddr; *g_bpaddr=0xCC; }

    for (int k=0;k<400;k++){
        int p3=0,p4=0;
        r=DProc((void*)obj,100,&p3,&p4);
        if (r) { printf("Process err %d at %d\n", r, k); break; }
        if (k<6){ int d=-1; DSetRow((void*)obj,2900,&d); }
        int cc=DCom?DCom((void*)obj,0):-1;
        if (cc){ printf("measure pass complete at iter %d (a3=%d)\n",k,p3); break; }
    }
    /* probe117: the record array as it stood when FUN_100199e0 ran (end of
       the measure pass, before the apply pass can overwrite it). */
    {
      unsigned ctx1 = g_base + 0x32b360;
      unsigned nb = *(unsigned*)(DWORD_PTR)(g_base+0x32ae2c);
      unsigned rp = *(unsigned*)(DWORD_PTR)(g_base+0x725ec);
      unsigned nch = *(unsigned char*)(DWORD_PTR)ctx1;
      printf("probe117 MEASURE nblocks=%u recptr=%08x nch=%u ctx38=%.9g ctx3c=%.9g ctx40=%.9g ctx44=%.9g ctx48=%.9g\n",
             nb, rp, nch,
             *(float*)(DWORD_PTR)(ctx1+0x38), *(float*)(DWORD_PTR)(ctx1+0x3c),
             *(float*)(DWORD_PTR)(ctx1+0x40), *(float*)(DWORD_PTR)(ctx1+0x44),
             *(float*)(DWORD_PTR)(ctx1+0x48));
      if (rp>0x1000 && nb>0 && nb<2000000){
        FILE *g=fopen("records_measure.bin","wb");
        if(g){ fwrite((void*)(DWORD_PTR)rp,1,(size_t)nch*nb*0x18,g); fclose(g); }
      }
      { FILE *g=fopen("n2d_measure.bin","wb");
        if(g){ fwrite((void*)(DWORD_PTR)(g_base+0xc02c0),4,3*65536,g); fclose(g); } }
    }
    /* probe118: the level relation rec[1] = DAT_1007cac8[ch] + DAT_1007ca48[ch],
       the two arrays it is built from, the pre-weight tables and the packed
       coefficient arrays (FUN_1001b620 output), plus the block fetch order. */
    {
      unsigned c1 = g_base + 0x7cac8, c2 = g_base + 0x7ca48, c3 = g_base + 0x7a2ec;
      unsigned w1 = g_base + 0x32a620, w2 = g_base + 0x32aa20, w3 = g_base + 0x32a220;
      unsigned cf = g_base + 0x7cf00, pk = g_base + 0x7af28, blk = g_base + 0x7e718;
      printf("probe118 level arrays: cac8=%.9g %.9g %.9g  ca48=%.9g %.9g %.9g  a2ec=%.9g %.9g %.9g\n",
             *(float*)(DWORD_PTR)c1, *(float*)(DWORD_PTR)(c1+4), *(float*)(DWORD_PTR)(c1+8),
             *(float*)(DWORD_PTR)c2, *(float*)(DWORD_PTR)(c2+4), *(float*)(DWORD_PTR)(c2+8),
             *(float*)(DWORD_PTR)c3, *(float*)(DWORD_PTR)(c3+4), *(float*)(DWORD_PTR)(c3+8));
      printf("probe118 preweights: w1[0,1,2,8,16,17,64,128,255]=%.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
             ((float*)(DWORD_PTR)w1)[0], ((float*)(DWORD_PTR)w1)[1], ((float*)(DWORD_PTR)w1)[2],
             ((float*)(DWORD_PTR)w1)[8], ((float*)(DWORD_PTR)w1)[16], ((float*)(DWORD_PTR)w1)[17],
             ((float*)(DWORD_PTR)w1)[64], ((float*)(DWORD_PTR)w1)[128], ((float*)(DWORD_PTR)w1)[255]);
      printf("probe118 w3[0,1,16,17]=%.9g %.9g %.9g %.9g  w2[0,1]=%.9g %.9g\n",
             ((float*)(DWORD_PTR)w3)[0], ((float*)(DWORD_PTR)w3)[1], ((float*)(DWORD_PTR)w3)[16], ((float*)(DWORD_PTR)w3)[17],
             ((float*)(DWORD_PTR)w2)[0], ((float*)(DWORD_PTR)w2)[1]);
      printf("probe118 nrect=%d  first rects:", g_nrect);
      for (int i=0;i<8 && i<g_nrect;i++) printf(" (%u,%u,%u,%u)", g_rect[i][0],g_rect[i][1],g_rect[i][2],g_rect[i][3]);
      printf("\n");
      { FILE *g=fopen("p118_w1.bin","wb");   if(g){ fwrite((void*)(DWORD_PTR)w1,4,256,g); fclose(g); } }
      { FILE *g=fopen("p118_w2.bin","wb");   if(g){ fwrite((void*)(DWORD_PTR)w2,4,256,g); fclose(g); } }
      { FILE *g=fopen("p118_w3.bin","wb");   if(g){ fwrite((void*)(DWORD_PTR)w3,4,256,g); fclose(g); } }
      { FILE *g=fopen("p118_cf00.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)cf,4,3*256,g); fclose(g); } }
      { FILE *g=fopen("p118_packed.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)pk,1,3*0x908,g); fclose(g); } }
      { FILE *g=fopen("p118_blk.bin","wb");  if(g){ fwrite((void*)(DWORD_PTR)blk,1,0x2000,g); fclose(g); } }
      { FILE *g=fopen("p118_rects.bin","wb"); if(g){ fwrite(g_rect,4,(size_t)g_nrect*4,g); fclose(g); } }
      { FILE *g=fopen("p118_lvl.bin","wb");  if(g){ float t[9]; memcpy(t,(void*)(DWORD_PTR)c1,12); memcpy(t+3,(void*)(DWORD_PTR)c2,12); memcpy(t+6,(void*)(DWORD_PTR)c3,12); fwrite(t,4,9,g); fclose(g); } }
      { FILE *g=fopen("p118_rowptr.bin","wb"); if(g){ fwrite(g_arg1,4,(size_t)g_narg1*48,g); fclose(g); } }
      { FILE *g=fopen("p118_blocks.bin","wb"); if(g){ fwrite(g_blkraw,2,(size_t)g_narg1*768,g); fclose(g); } }
      printf("probe118 rowptrs: narg1=%d  first row ptrs %08x %08x %08x  stride %d\n",
             g_narg1, g_arg1[0][0], g_arg1[0][1], g_arg1[0][2],
             g_narg1? (int)(g_arg1[0][1]-g_arg1[0][0]) : 0);
      printf("probe118 dumps written (w1,w2,w3,cf00,packed,blk,rects,lvl,rowptr,blocks)\n");
    }
    /* keep going: see whether the apply pass (opcodes incl. 0x0b) starts */
    { int k2;
      for (k2=0;k2<40;k2++){
        int p3=0,p4=0;
        r=DProc((void*)obj,100,&p3,&p4);
        if (r) { printf("phase2 Process err %d at %d\n", r, k2); break; }
        { int d=-1; DSetRow((void*)obj,2900,&d); }
        int cc=DCom?DCom((void*)obj,0):-1;
        printf("phase2 iter %d: a3=%d cc=%d mode=%u ramp=%.6g %.6g %.6g / %.6g %.6g %.6g lvl=%08x\n", k2, p3, cc,
            *(unsigned*)(DWORD_PTR)(g_base+0x32ae20),
            *(float*)(DWORD_PTR)(g_base+0x32b360+0x2950), *(float*)(DWORD_PTR)(g_base+0x32b360+0x2954), *(float*)(DWORD_PTR)(g_base+0x32b360+0x2958),
            *(float*)(DWORD_PTR)(g_base+0x32b360+0x295c), *(float*)(DWORD_PTR)(g_base+0x32b360+0x2960), *(float*)(DWORD_PTR)(g_base+0x32b360+0x2964),
            *(unsigned*)(DWORD_PTR)(g_base+0x32b360+0x659c));
        if (cc) { printf("phase2 complete at %d\n", k2); break; }
      }
    }
    { DWORD oldp=0; VirtualProtect(g_bpaddr,1,PAGE_EXECUTE_READWRITE,&oldp); *g_bpaddr=g_bp1.orig; }

    unsigned ctx = g_base + 0x32b360;
    unsigned mb  = g_base + 0x32ae20;
    printf("ctx hdr: ch=%u  u32@8=%u  u16@0x14=%u 0x16=%u 0x18=%u 0x1a=%u  u32@0x1c=%u\n",
        *(unsigned char*)(DWORD_PTR)ctx, *(unsigned*)(DWORD_PTR)(ctx+8),
        *(unsigned short*)(DWORD_PTR)(ctx+0x14), *(unsigned short*)(DWORD_PTR)(ctx+0x16),
        *(unsigned short*)(DWORD_PTR)(ctx+0x18), *(unsigned short*)(DWORD_PTR)(ctx+0x1a),
        *(unsigned*)(DWORD_PTR)(ctx+0x1c));
    printf("after measure: mode=%u roc=%.9g\n", *(unsigned*)(DWORD_PTR)mb, *(float*)(DWORD_PTR)(mb+0x24));
    dump_ramp("after measure", ctx);
    /* probe116: the input LUT ctx+0x2940 builder.  Static 14:15: the builder is
       FUN_100183a0 (not 100184c0, which fills the 289-bin noise table ctx+0x9c),
       reading the 256/channel noise table at base+0x327860 through
       FUN_100176b0 + the ctx scalars 0x2c/0x40.  Dump its inputs, dump the
       256x256 per-channel statistic at base+0xc02c0 that FUN_10017140 turned
       into the noise table, then call FUN_100183a0 again and compare. */
    {
      static float nt[3*256]; static float il0[3*65536]; static float il1[3*65536];
      memcpy(nt, (void*)(DWORD_PTR)(g_base+0x327860), sizeof nt);
      { FILE *g=fopen("noisetab2.bin","wb"); if(g){ fwrite(nt,4,3*256,g); fclose(g);} }
      printf("probe116 noisetab: ch0[0,1,2,8,64,128,192,255]=%.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g | ch1[128]=%.9g ch2[128]=%.9g\n",
             nt[0],nt[1],nt[2],nt[8],nt[64],nt[128],nt[192],nt[255], nt[256+128], nt[512+128]);
      printf("probe116 ctx scalars: 0x2c=%.9g 0x40=%.9g 0x44=%.9g 0x48=%.9g | k: 0x4c=%.9g 0x50=%.9g 0x54=%.9g | inv: 0x58=%.9g 0x5c=%.9g 0x60=%.9g\n",
             *(float*)(DWORD_PTR)(ctx+0x2c), *(float*)(DWORD_PTR)(ctx+0x40),
             *(float*)(DWORD_PTR)(ctx+0x44), *(float*)(DWORD_PTR)(ctx+0x48),
             *(float*)(DWORD_PTR)(ctx+0x4c), *(float*)(DWORD_PTR)(ctx+0x50), *(float*)(DWORD_PTR)(ctx+0x54),
             *(float*)(DWORD_PTR)(ctx+0x58), *(float*)(DWORD_PTR)(ctx+0x5c), *(float*)(DWORD_PTR)(ctx+0x60));
      { FILE *g=fopen("n2d.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)(g_base+0xc02c0),4,3*65536,g); fclose(g);} }
      { FILE *g=fopen("ctxhead.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)ctx,1,0x100,g); fclose(g);} }
      for (int ch=0; ch<3; ch++){
        unsigned p = *(unsigned*)(DWORD_PTR)(ctx+0x2940+4*ch);
        if (p>0x1000) memcpy(il0+(size_t)ch*65536,(void*)(DWORD_PTR)p,sizeof(float)*65536);
      }
      { void (*buildlut)(void*) = (void(*)(void*))(DWORD_PTR)(g_base+0x183a0);
        buildlut((void*)(DWORD_PTR)ctx); }
      for (int ch=0; ch<3; ch++){
        unsigned p = *(unsigned*)(DWORD_PTR)(ctx+0x2940+4*ch);
        if (p>0x1000) memcpy(il1+(size_t)ch*65536,(void*)(DWORD_PTR)p,sizeof(float)*65536);
      }
      { double mx=0, sa=0; long nd=0;
        for (int i=0;i<3*65536;i++){ double d=(double)il1[i]-(double)il0[i]; if(d<0)d=-d; if(d>mx)mx=d; sa+=d; if(d>0)nd++; }
        printf("probe116 FUN_100183a0 re-run vs ctx+0x2940: max|diff|=%.9g mean=%.9g n_diff=%ld\n", mx, sa/(3*65536.0), nd);
        printf("probe116 rebuilt: R[4080]=%.9g R[65535]=%.9g G[65535]=%.9g B[65535]=%.9g\n",
               il1[4080], il1[65535], il1[65536+65535], il1[2*65536+65535]);
      }
      { FILE *g=fopen("invst_rebuilt.bin","wb"); if(g){ fwrite(il1,4,3*65536,g); fclose(g);} }
    }
    /* probe117: dump the per-block records (DAT_100725ec) and the raster the
       DLL actually saw (g_src, g_w x g_h), plus the ctx+0x38..0x48 scalars. */
    {
      unsigned nb = *(unsigned*)(DWORD_PTR)(g_base+0x32ae2c);
      unsigned rp = *(unsigned*)(DWORD_PTR)(g_base+0x725ec);
      unsigned nch = *(unsigned char*)(DWORD_PTR)ctx;
      printf("probe117 nblocks=%u recptr=%08x nch=%u total=%u\n", nb, rp, nch, nch*nb);
      printf("probe117 ctx 0x38=%.9g 0x3c=%.9g 0x40=%.9g 0x44=%.9g 0x48=%.9g g_w=%u g_h=%u\n",
             *(float*)(DWORD_PTR)(ctx+0x38), *(float*)(DWORD_PTR)(ctx+0x3c),
             *(float*)(DWORD_PTR)(ctx+0x40), *(float*)(DWORD_PTR)(ctx+0x44),
             *(float*)(DWORD_PTR)(ctx+0x48), g_w, g_h);
      if (rp>0x1000 && nb>0 && nb<2000000){
        size_t bytes = (size_t)nch*nb*0x18;
        FILE *g=fopen("records.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)rp,1,bytes,g); fclose(g); }
        printf("probe117 records.bin %zu bytes\n", bytes);
      }
      if (g_src){
        FILE *g=fopen("src_seen.bin","wb");
        if(g){ fwrite(g_src,6,(size_t)g_w*g_h,g); fclose(g); }
        printf("probe117 src_seen.bin %ux%u\n", g_w, g_h);
      }
    }

    /* probe111: override the six ROC leakage coefficients (ctx+0x64..0x78)
       from kvals.txt so the chain uses the live-measured k (gain still scales) */
    { FILE *kf=fopen("kvals.txt","r");
      if (kf){ float kk[6]; int got=0;
        while (got<6 && fscanf(kf,"%f",&kk[got])==1) got++;
        fclose(kf);
        if (got==6){
          for (int i=0;i<6;i++) *(float*)(DWORD_PTR)(ctx+0x64+4*i)=kk[i];
          printf("k override from kvals.txt: %.9g %.9g %.9g %.9g %.9g %.9g\n",
                 kk[0],kk[1],kk[2],kk[3],kk[4],kk[5]);
        } else printf("kvals.txt short (%d)\n", got);
      } else printf("no kvals.txt - k left as measured\n");
    }

    printf("--- packets seen at DRAGCore call site: %d unique (%d bp hits) ---\n", g_npk, g_bphits);
    for (int i=0;i<g_npk && i<60;i++){
        printf(" pkt %08x n=%-6d op=%02x  u32[0x10..0x5c]:", g_pk[i].ptr, g_pk[i].n, g_pk[i].b[0]);
        for (int o=0x10;o<0x60;o+=4) printf(" %08x", *(unsigned*)(g_pk[i].b+o));
        printf("\n");
    }

    int ob6=-1;
    for (int i=0;i<g_npk;i++) if (g_pk[i].b[0]==0x06) ob6=i;
    if (ob6>=0){
        unsigned s1=*(unsigned*)(g_pk[ob6].b+0x18), s2=*(unsigned*)(g_pk[ob6].b+0x1c);
        unsigned q1=*(unsigned*)(g_pk[ob6].b+0x40), q2=*(unsigned*)(g_pk[ob6].b+0x44);
        printf("op06 packet: sizes %u %u  ptrs %08x %08x\n", s1, s2, q1, q2);
        if (q1>0x1000) fstats("op06 ptr0 (first 3x?)", (float*)(DWORD_PTR)q1, 4096);
        if (q2>0x1000) fstats("op06 ptr1", (float*)(DWORD_PTR)q2, 4096);
        if (q1>0x1000 && s1>0){ fstats("op06 ptr0 whole", (float*)(DWORD_PTR)q1, s1/4); }
        if (q2>0x1000 && s2>0){ fstats("op06 ptr1 whole", (float*)(DWORD_PTR)q2, s2/4); }
        { unsigned Wu=*(unsigned short*)(DWORD_PTR)(ctx+0x14), Hu=*(unsigned short*)(DWORD_PTR)(ctx+0x16);
          size_t n=(size_t)Wu*Hu;
          if (q1>0x1000) for (int ch=0; ch<3; ch++){ char t[64]; sprintf(t,"ptr0 slice ch%d (n=%zu)", ch, n);
              fstats(t, (float*)(DWORD_PTR)q1 + (size_t)ch*n, n); }
          if (q1>0x1000){ FILE *g=fopen("op06_ptr0.bin","wb"); if(g){ fwrite((void*)(DWORD_PTR)q1,4,665760,g); fclose(g);} }
        }
    }

    { /* probe115: dump the harness input LUTs ctx+0x2940 and the ctx six k */
      unsigned p[3]; static float il[3*65536];
      { memcpy(p, (void*)(DWORD_PTR)(ctx+0x2940), sizeof p);
        printf("probe115 invst ptrs: %08x %08x %08x\n", p[0],p[1],p[2]);
        for (int ch=0;ch<3;ch++){
          if (p[ch]>0x10000) memcpy(il+(size_t)ch*65536, (void*)(DWORD_PTR)p[ch], sizeof(float)*65536);
          else memset(il+(size_t)ch*65536, 0, sizeof(float)*65536);
        }
        FILE *g=fopen("invst.bin","wb"); if(g){ fwrite(il,4,3*65536,g); fclose(g); }
        printf("probe115 invst: R[4080]=%.9g R[65535]=%.9g G[4080]=%.9g G[65535]=%.9g B[4080]=%.9g B[65535]=%.9g\n",
               il[0*65536+4080], il[0*65536+65535], il[1*65536+4080], il[1*65536+65535], il[2*65536+4080], il[2*65536+65535]);
      }
    }
    if (DROC){ DROC(v); printf("pre-build SetROCAdjustment(%.9g) -> %.9g\n", v, *(float*)(DWORD_PTR)(mb+0x24)); }
    if (build){
        unsigned Wu = *(unsigned short*)(DWORD_PTR)(ctx+0x14);
        unsigned Hu = *(unsigned short*)(DWORD_PTR)(ctx+0x16);
        printf("building reference block %u x %u per channel (build=%d)\n", Wu, Hu, build);
        /* in this harness run the DLL has not allocated the three level-LUT
           buffers (ctx+0x659c is 0 after the measure pass): give it three */
        for (int ch=0; ch<3; ch++){
            unsigned p = *(unsigned*)(DWORD_PTR)(ctx+0x659c+4*ch);
            if (p<=0x1000){ float *b=(float*)HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,65536*4);
                *(unsigned*)(DWORD_PTR)(ctx+0x659c+4*ch)=(unsigned)(DWORD_PTR)b;
                printf("  allocated lvl LUT %d @%08x\n", ch, (unsigned)(DWORD_PTR)b); }
        }
        if (build==5){
            /* probe114: FUN_10016230 on the LIVE reference dumped by attachdbg17
               (dbg17_ref.bin, dims from livedims.txt: 354 556 366 568), then a
               LUT-to-LUT compare with dbg17_levellut.bin */
            unsigned lw=354, lh=556, lwp=366, lhp=568;
            { FILE *df=fopen("livedims.txt","r");
              if (df){ if (fscanf(df,"%u %u %u %u",&lw,&lh,&lwp,&lhp)!=4) printf("livedims.txt short\n"); fclose(df); } }
            *(unsigned short*)(DWORD_PTR)(ctx+0x14)=(unsigned short)lw;
            *(unsigned short*)(DWORD_PTR)(ctx+0x16)=(unsigned short)lh;
            *(unsigned short*)(DWORD_PTR)(ctx+0x18)=(unsigned short)lwp;
            *(unsigned short*)(DWORD_PTR)(ctx+0x1a)=(unsigned short)lhp;
            size_t n5=(size_t)lw*lh;
            float *ref5=(float*)calloc(n5*3,sizeof(float));
            if (!ref5){ printf("no mem\n"); return 1; }
            { FILE *rf=fopen("dbg17_ref.bin","rb");
              if (!rf){ printf("no dbg17_ref.bin\n"); return 1; }
              size_t got=fread(ref5,4,n5*3,rf); fclose(rf);
              printf("probe114: live ref read %zu of %zu floats (%u x %u)\n", got, n5*3, lw, lh);
              if (got<n5*3){
                  /* probe114: the dump (3*352*556 floats) is SHORT of the real
                     3*354*556 plane layout by 3336 floats (9.4 rows of ch2);
                     fill by repeating the last rows cyclically instead of a constant */
                  size_t miss=n5*3-got;
                  for (size_t i=got;i<n5*3;i++) ref5[i]=ref5[i-miss];
                  printf("probe114: tail %zu floats (%zu rows of %u) filled by row-repeat\n",
                         miss, miss/lw, lw);
              } }
            printf("probe114: calling FUN_10016230(live ref, ctx dims %u x %u / %u x %u, mode=%u)\n", lw,lh,lwp,lhp, *(unsigned*)(DWORD_PTR)mb);
            Build(ref5, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, 0);
            free(ref5);
        } else if (build==4){
            unsigned Wu4=*(unsigned short*)(DWORD_PTR)(ctx+0x14), Hu4=*(unsigned short*)(DWORD_PTR)(ctx+0x16);
            /* probe112: optional full-frame source for the reference downsample
               (src_full.bin, 5959x3946x3 uint16); the chain still uses g_src */
            static unsigned short *g_full=NULL; static unsigned g_fw=0, g_fh=0;
            if (!g_full){ FILE *ff=fopen("src_full.bin","rb");
                if (ff){ fseek(ff,0,SEEK_END); long sz=ftell(ff); fseek(ff,0,SEEK_SET);
                    size_t n=(size_t)sz/6; g_fw=5959; g_fh=(unsigned)(n/g_fw);
                    if ((size_t)g_fw*g_fh*6==(size_t)sz){
                        g_full=(unsigned short*)malloc((size_t)sz);
                        if (fread(g_full,1,(size_t)sz,ff)!=(size_t)sz) g_full=NULL;
                    }
                    fclose(ff);
                    if (g_full) printf("probe112: reference source src_full.bin %ux%u\n", g_fw, g_fh);
                    else printf("probe112: src_full.bin unusable\n");
                } else printf("probe112: no src_full.bin - reference from the crop\n");
            }
            unsigned Wp4=*(unsigned short*)(DWORD_PTR)(ctx+0x18), Hp4=*(unsigned short*)(DWORD_PTR)(ctx+0x1a);
            size_t hdr=(size_t)(Wp4*3+3)*8;
            size_t psz=(size_t)Wp4*Hp4;
            size_t n4=(size_t)Wu4*Hu4;
            unsigned char *frame=(unsigned char*)calloc(1, hdr+3*psz*4);
            float *ref=(float*)calloc(n4*3,sizeof(float));
            if (!frame||!ref){ printf("no mem\n"); return 1; }
            for (int ch=0; ch<3; ch++){
                float *lut=(float*)(DWORD_PTR)(*(unsigned*)(DWORD_PTR)(ctx+0x2940+4*ch));
                float *plane=(float*)(frame+hdr)+(size_t)ch*psz;
                for (unsigned y=0;y<Hu4;y++){
                    unsigned sy=(unsigned)((unsigned long long)y*g_h/Hu4);
                    unsigned syf = g_full ? (unsigned)((unsigned long long)y*g_fh/Hu4) : sy;
                    for (unsigned x=0;x<Wu4;x++){
                        unsigned sx=(unsigned)((unsigned long long)x*g_w/Wu4);
                        unsigned short v16 = g_full
                            ? g_full[((size_t)syf*g_fw + (unsigned)((unsigned long long)x*g_fw/Wu4))*3+ch]
                            : g_src[((size_t)sy*g_w+sx)*3+ch];
                        plane[(size_t)y*Wp4+x]=lut[v16];
                    }
                }
            }
            printf("build4: frame hdr=%zu planes %ux%u active %ux%u -> FUN_10016e20 -> FUN_10016230\n", hdr, Wp4,Hp4,Wu4,Hu4);
            Unmix(frame, ref, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb);
            fstats("ref post-unmix ch0", ref, n4);
            fstats("ref post-unmix ch1", ref+n4, n4);
            fstats("ref post-unmix ch2", ref+2*n4, n4);
            Build2(ref, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, 0);
            { char nm[512]; sprintf(nm,"%s_ref.bin",pref); FILE *g=fopen(nm,"wb");
              if(g){ fwrite(ref,4,n4*3,g); fclose(g); } }
            free(frame); free(ref);
        } else if (build==3){
            size_t n=(size_t)Wu*Hu;
            float *ref=(float*)malloc(n*3*sizeof(float));
            for (size_t i=0;i<n;i++){ ref[i]=1.0f; ref[n+i]=2.0f; ref[2*n+i]=3.0f; }
            Build(ref, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, 0);
            printf("build3: synthetic ref ch0=1 ch1=2 ch2=3\n");
            free(ref);
        } else if (build==2 && ob6>=0){
            unsigned q1=*(unsigned*)(g_pk[ob6].b+0x40);
            printf("test: calling FUN_10016230 with op06 ptr %08x\n", q1);
            Build((void*)(DWORD_PTR)q1, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, 0);
        } else {
            size_t n = (size_t)Wu*Hu;
            float *ref=(float*)calloc(n*3,sizeof(float));
            if (!ref){ printf("no mem\n"); return 1; }
            for (int ch=0; ch<3; ch++){
                float *lut=(float*)(DWORD_PTR)(*(unsigned*)(DWORD_PTR)(ctx+0x2940+4*ch));
                for (unsigned y=0;y<Hu;y++){
                    unsigned sy=(unsigned)((unsigned long long)y*g_h/Hu);
                    for (unsigned x=0;x<Wu;x++){
                        unsigned sx=(unsigned)((unsigned long long)x*g_w/Wu);
                        unsigned short v16=g_src[((size_t)sy*g_w+sx)*3+ch];
                        ref[(size_t)ch*n + (size_t)y*Wu + x] = lut[v16];
                    }
                }
            }
            unsigned m = *(unsigned*)(DWORD_PTR)mb;
            printf("calling FUN_10016230(ref, ctx, &mode(%u), 0)\n", m);
            Build(ref, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, 0);
            { char nm[512]; sprintf(nm,"%s_ref.bin",pref); FILE *g=fopen(nm,"wb");
              if(g){ fwrite(ref,4,n, (FILE*)g); fclose(g); } }
            free(ref);
        }
        dump_ramp("after Build", ctx);
        { char nm[512]; sprintf(nm,"%s_lvllut.bin",pref); FILE *g=fopen(nm,"wb");
          if(g){ for(int ch=0;ch<3;ch++){ unsigned p=*(unsigned*)(DWORD_PTR)(ctx+0x659c+4*ch);
                        if(p>0x1000) fwrite((void*)(DWORD_PTR)p,4,65536,g); } fclose(g); } }
        if (build==5){
            static float live[3*65536];
            FILE *lf=fopen("dbg17_levellut.bin","rb");
            if (lf){
                size_t got=fread(live,4,3*65536,lf); fclose(lf);
                printf("probe114: live LUT file %zu floats\n", got);
                if (got==3*65536){
                    static const int at[]={0,1,16,64,256,1024,4096,8192,16384,24576,32768,49152,65534,65535};
                    for (int ch=0; ch<3; ch++){
                        unsigned p=*(unsigned*)(DWORD_PTR)(ctx+0x659c+4*ch);
                        if (p<=0x1000){ printf("  ch%d: no harness LUT\n", ch); continue; }
                        float *h=(float*)(DWORD_PTR)p, *L=live+ch*65536;
                        double sd=0, sa=0, mx=0; long ngt1=0, ngt100=0;
                        int iat=0;
                        for (int i=0;i<65536;i++){
                            double d=(double)h[i]-(double)L[i]; if(d<0)d=-d;
                            sd+=d*d; sa+=d; if(d>mx)mx=d; if(d>1.0)ngt1++; if(d>100.0)ngt100++;
                        }
                        printf("  ch%d harness vs live: max=%.4f mean=%.4f rms=%.4f  >1: %ld  >100: %ld\n",
                               ch, mx, sa/65536.0, sqrt(sd/65536.0), ngt1, ngt100);
                        printf("    samples [idx h/live]:");
                        iat=0;
                        for (int i=0;i<65536;i++){ if (iat<(int)(sizeof at/sizeof at[0]) && i==at[iat]){ printf(" %d:%.1f/%.1f", i, h[i], L[i]); iat++; } }
                        printf("\n");
                    }
                }
            } else printf("probe114: no dbg17_levellut.bin\n");
        }
    }

    if (DROC){ DROC(v); printf("SetROCAdjustment(%.9g) -> %.9g\n", v, *(float*)(DWORD_PTR)(mb+0x24)); }

    /* tiles through 0x16830 then 0x156a0, as case 0x0b does */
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
        if (Level) Level(out, (void*)(DWORD_PTR)ctx, first);
        first=0;
        fwrite(in,2,768,fi); fwrite(out,4,768,fo);
        ntx++;
        for (int ch=0; ch<3; ch++) for (int k=0;k<256;k++){ sin[ch]+=in[ch][k]; sout[ch]+=out[ch][k]; }
    }
    fclose(fi); fclose(fo);
    printf("tiles=%d  mean in16: %.2f %.2f %.2f   mean out(after 156a0): %.6g %.6g %.6g\n",
        ntx, sin[0]/ntx/256, sin[1]/ntx/256, sin[2]/ntx/256,
        sout[0]/ntx/256, sout[1]/ntx/256, sout[2]/ntx/256);
    if (argc>6 && strcmp(argv[6],"full")==0){
        char fn3[512]; sprintf(fn3,"%s_full.bin",pref);
        FILE *ff=fopen(fn3,"wb");
        if (!ff){ printf("cannot write %s\n", fn3); return 1; }
        int nbx=g_w/16, nby=g_h/16;
        int firstf=1; double sf[3]={0}; long cnt=0;
        for (int by=0; by<nby; by++) for (int bx=0; bx<nbx; bx++){
            int tx=bx*16, ty=by*16;
            for (int ch=0; ch<3; ch++) for (int k=0;k<256;k++){
                int rr=k/16, cc=k%16;
                in[ch][k]=g_src[((size_t)(ty+rr)*g_w + (tx+cc))*3 + ch];
            }
            memset(out,0,sizeof out);
            XForm((void*)in, (void*)out, (void*)(DWORD_PTR)ctx, (void*)(DWORD_PTR)mb, firstf);
            Level(out, (void*)(DWORD_PTR)ctx, firstf);
            firstf=0;
            fwrite(out,4,768,ff);
            for (int ch=0; ch<3; ch++) for (int k=0;k<256;k++) sf[ch]+=out[ch][k];
            cnt+=256;
        }
        fclose(ff);
        printf("FULL blocks %dx%d = %d  pixels %ld  mean out16: %.4f %.4f %.4f  (8bit /257: %.3f %.3f %.3f)\n",
            nbx,nby,nbx*nby,cnt, sf[0]/cnt, sf[1]/cnt, sf[2]/cnt,
            sf[0]/cnt/257.0, sf[1]/cnt/257.0, sf[2]/cnt/257.0);
        printf("FULL written %s\n", fn3);
    }
    return 0;
}
