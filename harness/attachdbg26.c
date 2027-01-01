#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#define RVA_LEV   0x156a0
#define RVA_BLD   0x16230
#define RVA_UNMIX 0x16830
#define RVA_MEAS  0x17140   /* FUN_10017140 entry: measure end, stat 0xc02c0 -> noise 0x327860 */
#define RVA_INLUT 0x183a0   /* FUN_100183a0 entry: noise -> ctx+0x2940 inlut */
#define RVA_MAINCTX 0x32b360
#define RVA_DRAG  0xe4f0   /* DRAGCore entry: (param_1=ptr to array of per-channel block ptrs, param_2, ctx, flag) */
#define HOSTIP   "10.0.2.2"
#define HOSTPORT 8123

/* -------- Global variables (all defined in this TU so no extern needed) ---------- */
static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_mainctx;
static DWORD  g_pid;
static int    g_maxhits = 4000;
static int    g_stop;
static DWORD  g_ss_tid;
static DWORD  g_ss_addr;
static int    g_ss_rearm;
static int    g_hits_bld, g_hits_lev, g_hits_unmix;
static int    g_hits_meas, g_hits_inlut;
static int    g_meas_dumped, g_noise_dumped, g_inlut_dumped;
static int    g_ss_noarm;
static int    g_ret_kind;      /* 0 = meas noise table, 1 = inlut */
static int    g_hits_drag;     /* NEW: DRAG hit counter */
static int    g_in_dumped, g_lev_done;     /* match attachdbg23 */
static int    g_out_dumped;    /* NEW: for deliver, match attachdbg23 */
static const int g_want_hits[] = {1, 500, 2500, 10000, 30000, 60000, 90000};
static int    g_nwant = 7;

/* g_bp array - 7 entries: BP_BLD..BP_DRAG */
static struct { DWORD addr; BYTE orig; int armed; const char *nm; } g_bp[7];
#define BP_BLD 0
#define BP_LEV 1
#define BP_UNMIX 2
#define BP_MEAS 3
#define BP_INLUT 4
#define BP_RET 5
#define BP_DRAG 6

static char   g_txt[32768];
static int    g_txtlen;

/* -------- Minimal support functions (same patterns as attachdbg23) -------- */

static void L(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if (g_log) { vfprintf(g_log, fmt, ap); fflush(g_log); }
    va_end(ap);
}
static void T(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if (g_txtlen < (int)sizeof g_txt - 1)
        g_txtlen += vsnprintf(g_txt + g_txtlen, sizeof g_txt - g_txtlen, fmt, ap);
    va_end(ap);
}
static BOOL read_mem(DWORD addr, void *buf, size_t n) {
    SIZE_T got = 0;
    if (!addr) return FALSE;
    if (!ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)addr, buf, n, &got)) return FALSE;
    return got == n;
}
static int arm(int bi) {
    BYTE b, cc = 0xCC;
    DWORD addr = g_bp[bi].addr;
    if (!read_mem(addr, &b, 1)) { L("  cannot read %s @%08x\n", g_bp[bi].nm, addr); return 0; }
    if (b == 0xCC) { L("  %s already 0xCC (%08x)\n", g_bp[bi].nm, addr); return 0; }
    g_bp[bi].orig = b;
    if (!WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &cc, 1, NULL))
        { L("  write failed %s @%08x err=%lu\n", g_bp[bi].nm, addr, GetLastError()); return 0; }
    g_bp[bi].armed = 1;
    L("  bp armed: %s @%08x (orig %02x)\n", g_bp[bi].nm, addr, b);
    return 1;
}
static int arm_at(int bi, DWORD addr, const char *nm) {
    g_bp[bi].addr = addr; g_bp[bi].nm = nm; g_bp[bi].armed = 0;
    return arm(bi);
}

/* -------- HTTP POST over winsock (same as attachdbg23) -------- */
static int g_wsa;
static int post_http(const char *name, const void *data, unsigned len) {
    WSADATA wsa;
    SOCKET s;
    struct sockaddr_in a;
    unsigned long nb = 1;
    char hdr[300];
    int hl, r;
    const char *p = (const char *)data;
    unsigned sent = 0;
    char rb[256];
    int n;
    DWORD tmo = 15000;

    if (!g_wsa) { WSAStartup(0x0101, &wsa); g_wsa = 1; }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(HOSTPORT);
    a.sin_addr.s_addr = inet_addr(HOSTIP);
    ioctlsocket(s, FIONBIO, &nb);
    r = connect(s, (struct sockaddr *)&a, sizeof a);
    if (r != 0) {
        int e = WSAGetLastError();
        if (e != WSAEWOULDBLOCK) { closesocket(s); return -2; }
        { fd_set wf; struct timeval tv; FD_ZERO(&wf); FD_SET(s, &wf); tv.tv_sec = 4; tv.tv_usec = 0;
          r = select(0, NULL, &wf, NULL, &tv); if (r <= 0) { closesocket(s); return -3; } }
    }
    nb = 0; ioctlsocket(s, FIONBIO, &nb);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tmo, sizeof tmo);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof tmo);

    hl = _snprintf(hdr, sizeof hdr - 1,
        "POST /%s HTTP/1.0\r\nHost: %s\r\nContent-Type: application/octet-stream\r\n"
        "Content-Length: %u\r\nConnection: close\r\n\r\n", name, HOSTIP, len);
    if (hl < 0) { closesocket(s); return -4; }
    if (send(s, hdr, hl, 0) != hl) { closesocket(s); return -5; }
    while (sent < len) {
        unsigned chunk = (len - sent) > 32768 ? 32768 : (len - sent);
        n = send(s, p + sent, chunk, 0);
        if (n <= 0) break;
        sent += (unsigned)n;
    }
    n = recv(s, rb, sizeof rb - 1, 0);
    closesocket(s);
    if (sent != len) return -6;
    if (n >= 12 && rb[9] == '2' && rb[10] == '0' && rb[11] == '0') return 0;
    return -7;
}
static int post_retry(const char *name, const void *data, unsigned len) {
    for (int i = 0; i < 6; i++) {
        int r = post_http(name, data, len);
        if (r == 0) { L("  POST /%s (%u bytes) -> 200 (try %d)\n", name, len, i + 1); return 0; }
        L("  POST /%s try %d failed r=%d\n", name, i + 1, r);
        Sleep(700);
    }
    return -1;
}

/* -------- Process finding -------- */
static int find_pid_base(DWORD *pid, DWORD *base) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32 pe; pe.dwSize = sizeof pe;
    int found = 0;
    for (BOOL ok = Process32First(snap, &pe); ok && !found; ok = Process32Next(snap, &pe)) {
        if (pe.th32ProcessID == 0 || pe.th32ProcessID == 4) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pe.th32ProcessID);
        if (!h) continue;
        HMODULE mods[512]; DWORD need = 0;
        if (EnumProcessModules(h, mods, sizeof mods, &need)) {
            for (DWORD i = 0; i < need / sizeof(HMODULE); i++) {
                char nm[MAX_PATH] = {0};
                if (GetModuleFileNameExA(h, mods[i], nm, sizeof nm - 1) && strstr(nm, "DRAGNKL1")) {
                    *pid = pe.th32ProcessID;
                    *base = (DWORD)(DWORD_PTR)mods[i];
                    L("found pid=%lu exe=%s base=%08x module=%s\n",
                      (unsigned long)*pid, pe.szExeFile, *base, nm);
                    found = 1;
                    break;
                }
            }
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

/* -------- rearm_step -------- */
static void rearm_step(HANDLE th, CONTEXT *c, int bi) {
    DWORD addr = g_bp[bi].addr;
    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
    c->Eip = addr;
    c->EFlags |= 0x100;
    SetThreadContext(th, c);
    g_ss_addr = addr;
    g_ss_rearm = 1;
}

/* -------- dump_in: input block at FUN_10016830 entry -------- */
static unsigned char g_big_dumpin[786432]; /* reused for float tables */

static void dump_in(DWORD in, DWORD out, DWORD ctx, DWORD modeptr, DWORD first) {
    unsigned short ib[3 * 256];
    static float inlut[3 * 65536];
    DWORD p[3] = {0, 0, 0};
    int ok;

    if (!read_mem(in, ib, sizeof ib)) { T("UNMIX: in_block unreadable @%08x\n", in); return; }
    T("=== attachdbg25 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
    T("UNMIX hit %d: FUN_10016830 entry in=%08x out=%08x ctx=%08x modeptr=%08x first=%u\n",
      g_hits_unmix, in, out, ctx, modeptr, first);
    for (int c = 0; c < 3; c++) {
        unsigned mn = 65536, mx = 0; double s = 0;
        for (int k = 0; k < 256; k++) {
            unsigned v = ib[c * 256 + k];
            if (v < mn) mn = v;
            if (v > mx) mx = v;
            s += v;
        }
        T("in ch%d (256 u16): min=%u max=%u mean=%.3f  first8: %u %u %u %u %u %u %u %u\n",
          c, mn, mx, s / 256.0,
          ib[c * 256 + 0], ib[c * 256 + 1], ib[c * 256 + 2], ib[c * 256 + 3],
          ib[c * 256 + 4], ib[c * 256 + 5], ib[c * 256 + 6], ib[c * 256 + 7]);
    }
    ok = post_retry("dbg25_in.txt", g_txt, (unsigned)g_txtlen);
    post_retry("dbg25_in0.bin", ib, (unsigned)sizeof ib);

    /* the ctx input LUTs (uint16 -> VST float), ctx+0x2940/44/48 */
    if (read_mem(ctx + 0x2940, p, sizeof p)) {
        int have = 0;
        for (int c = 0; c < 3; c++) {
            if (p[c] > 0x10000 && read_mem(p[c], inlut + (size_t)c * 65536, sizeof(float) * 65536))
                have = 1;
            else memset(inlut + (size_t)c * 65536, 0, sizeof(float) * 65536);
        }
        { char b[256];
          snprintf(b, sizeof b, "inlut ptrs ctx+0x2940: %08x %08x %08x have=%d\n", p[0], p[1], p[2], have);
          L("%s", b); post_retry("dbg25_inlut.txt", b, (unsigned)strlen(b)); }
        if (have) post_retry("dbg25_inlut.bin", inlut, (unsigned)sizeof inlut);
        /* VST float stats of the live in_block through the live input LUT */
        for (int c = 0; c < 3; c++) {
            double s = 0; float mn = 1e30f, mx = -1e30f;
            for (int k = 0; k < 256; k++) {
                float v = inlut[(size_t)c * 65536 + ib[c * 256 + k]];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                s += v;
            }
            { char b[256];
              snprintf(b, sizeof b, "live VST ch%d: min=%.9g max=%.9g mean=%.9g\n", c, mn, mx, s / 256.0);
              L("%s", b); post_retry("dbg25_vst.txt", b, (unsigned)strlen(b)); }
        }
    } else T("ctx+0x2940 unreadable\n");

    { FILE *g = fopen("c:\\\\drag\\\\dbg25_in0.bin", "wb");
      if (g) { fwrite(ib, 1, sizeof ib, g); fclose(g); } }
    g_in_dumped = 1;
    (void)ok;
}

/* -------- dump_ctx: ctx dump (same as attachdbg23) -------- */
static float g_lut_dumpctx[65536];

static void dump_ctx(DWORD ctx) {
    float f[0x40];
    float ramp[8];
    DWORD p[3];
    DWORD mode = 0; float gain = 0, sc[9];

    if (!read_mem(ctx, f, sizeof f)) { T("  ctx unreadable @%08x\n", ctx); return; }
    T("ctx=%08x ctx+4=%d ctx+8=%d\n", ctx, *(int *)(f + 1), *(int *)(f + 2));
    T("ctx+0x14=%u ctx+0x16=%u ctx+0x18=%u ctx+0x1a=%u\n",
      *(unsigned short *)((char *)f + 0x14), *(unsigned short *)((char *)f + 0x16),
      *(unsigned short *)((char *)f + 0x18), *(unsigned short *)((char *)f + 0x1a));
    T("ctx+0x64..0x78 (six k):");
    for (int i = 0; i < 6; i++) T(" %.9g", f[(0x64 + 4 * i) / 4]);
    T("\n");
    T("ctx+0x7c..0x94:");
    for (int i = 0; i < 7; i++) T(" %.9g", f[(0x7c + 4 * i) / 4]);
    T("\n");
    if (read_mem(g_base + 0x32ae20, &mode, 4)) T("mode word @base+32ae20 = %u (0x%x)\n", mode, mode);
    if (read_mem(g_base + 0x32ae44, &gain, 4)) T("gain @base+32ae44 = %.9g\n", gain);
    if (read_mem(g_base + 0x7ee30, sc, sizeof sc)) {
        T("scaled k (base+7ee30..7ee44):");
        for (int i = 0; i < 6; i++) T(" %.9g", sc[i]);
        T("\n");
    }
    if (read_mem(ctx + 0x2950, ramp, sizeof ramp)) {
        T("ramp ctx+0x2950 min[3]: %.9g %.9g %.9g\n", ramp[0], ramp[1], ramp[2]);
        T("ramp ctx+0x295c max[3]: %.9g %.9g %.9g\n", ramp[3], ramp[4], ramp[5]);
    } else T("ctx+0x2950 unreadable\n");
    if (read_mem(ctx + 0x2968, ramp, sizeof ramp)) {
        T("ctx+0x2968..74: %.9g %.9g %.9g %.9g\n", ramp[0], ramp[1], ramp[2], ramp[3]);
    }
    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        T("level LUT ptrs ctx+0x659c/65a0/65a4: %08x %08x %08x\n", p[0], p[1], p[2]);
        static const int at[] = {0, 1, 16, 64, 256, 1024, 4096, 16384, 32768, 65535};
        for (int ch = 0; ch < 3; ch++) {
            if (p[ch] && read_mem(p[ch], g_lut_dumpctx, sizeof g_lut_dumpctx)) {
                T("LUT %c (65536 floats at %08x):", "RGB"[ch], p[ch]);
                for (int k = 0; k < (int)(sizeof at / sizeof at[0]); k++)
                    T(" [%d]=%.6g", at[k], g_lut_dumpctx[at[k]]);
                T("\n");
            } else T("LUT %c unreadable (ptr %08x)\n", "RGB"[ch], p[ch]);
        }
    } else T("ctx+0x659c unreadable\n");
}

/* -------- deliver: LEV deliver (same as attachdbg23) -------- */
static unsigned char g_big_deliver[786432];

static int deliver(DWORD ctx, DWORD buf) {
    int rc;
    static unsigned char raw[0x200];
    static float lut3[3 * 65536];
    static float ob[3 * 256];
    DWORD p[3];
    int have_lut = 0;

    T("=== attachdbg25 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
    T("LEV hit %d: FUN_100156a0 first!=0 buf(out_block)=%08x ctx=%08x\n", g_hits_lev, buf, ctx);
    if (read_mem(buf, ob, sizeof ob)) {
        for (int c = 0; c < 3; c++) {
            double s = 0; float mn = 1e30f, mx = -1e30f;
            for (int k = 0; k < 256; k++) {
                float v = ob[c * 256 + k];
                if (v < mn) mn = v;
                if (v > mx) mx = v;
                s += v;
            }
            T("out ch%d (256 f32): min=%.9g max=%.9g mean=%.9g  first8: %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
              c, mn, mx, s / 256.0,
              ob[c * 256 + 0], ob[c * 256 + 1], ob[c * 256 + 2], ob[c * 256 + 3],
              ob[c * 256 + 4], ob[c * 256 + 5], ob[c * 256 + 6], ob[c * 256 + 7]);
        }
    } else T("out_block unreadable @%08x\n", buf);
    dump_ctx(ctx);

    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        have_lut = 1;
        for (int ch = 0; ch < 3; ch++) {
            if (!p[ch] || !read_mem(p[ch], lut3 + (size_t)ch * 65536, sizeof(float) * 65536))
                memset(lut3 + (size_t)ch * 65536, 0, sizeof(float) * 65536);
        }
    }

    rc = post_retry("dbg25_sum.txt", g_txt, (unsigned)g_txtlen);
    post_retry("dbg25_out.bin", ob, (unsigned)sizeof ob);
    if (have_lut) post_retry("dbg25_levellut.bin", lut3, (unsigned)sizeof lut3);
    if (read_mem(ctx, raw, sizeof raw)) post_retry("dbg25_ctx.bin", raw, sizeof raw);

    if (have_lut) {
        FILE *g = fopen("c:\\\\drag\\\\dbg25_levellut.bin", "wb");
        if (g) { fwrite(lut3, 1, sizeof lut3, g); fclose(g); }
    }
    { FILE *g = fopen("c:\\\\drag\\\\dbg25_out.bin", "wb");
      if (g) { fwrite(ob, 1, sizeof ob, g); fclose(g); } }
    if (g_log) { fwrite(g_txt, 1, g_txtlen, g_log); fflush(g_log); }
    L("deliver rc=%d (0 = summary POST 200)\n", rc);
    g_out_dumped = 1;
    return rc;
}

/* -------- attachdbg23: the live measure-end dumps -------- */
static unsigned char g_big_meas[786432];      /* the 3 x 65536 float tables */

static void dump_meas(DWORD ctx) {
    int c, n;
    float *pf = (float *)g_big_meas;
    if (read_mem(g_base + 0xc02c0, g_big_meas, sizeof g_big_meas)) {
        g_txtlen = 0;
        T("=== attachdbg25 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
        T("MEAS hit %d: FUN_10017140 entry ctx=%08x\n", g_hits_meas, ctx);
        for (c = 0; c < 3; c++) {
            float mx = 0; double tot = 0; n = 0;
            for (int i = 0; i < 65536; i++) {
                float v = pf[(size_t)c * 65536 + i];
                if (v != 0) n++;
                if (v > mx) mx = v;
                tot += v;
            }
            T("stat ch%d: nonzero %d max %.9g total %.9g\n", c, n, mx, tot);
        }
        T("stat file: base+0xc02c0 (3 x 65536 f32)\n");
        { char b[256]; snprintf(b, sizeof b, "stat posted\n"); L("%s", b); }
        post_retry("dbg25_stat.txt", g_txt, (unsigned)g_txtlen);
        post_retry("dbg25_stat.bin", g_big_meas, (unsigned)sizeof g_big_meas);
    } else T("stat unreadable @%08x\n", g_base + 0xc02c0);
    if (read_mem(ctx, g_big_meas, 0x100)) post_retry("dbg25_ctxhead.bin", g_big_meas, 0x100);
    g_txtlen = 0;
    T("=== attachdbg25 MEAS ctx head (FUN_10017140 entry) pid=%lu base=%08x\n",
      (unsigned long)g_pid, g_base);
    dump_ctx(ctx);
    post_retry("dbg25_meas.txt", g_txt, (unsigned)g_txtlen);
    g_meas_dumped = 1;
}

/* -------- dump_noise -------- */
static float nz_noise[768];

static void dump_noise(void) {
    int c, i;
    if (!read_mem(g_base + 0x327860, nz_noise, sizeof nz_noise)) { L("noise unreadable\n"); return; }
    g_txtlen = 0;
    T("=== attachdbg25 noise table after FUN_10017140 (base+0x327860, 3 x 256 f32)\n");
    for (c = 0; c < 3; c++) {
        T("noise ch%d:", c);
        for (i = 0; i < 256; i++) T(" %.9g", nz_noise[c * 256 + i]);
        T("\n");
    }
    post_retry("dbg25_noise.bin", nz_noise, (unsigned)sizeof nz_noise);
    post_retry("dbg25_noise.txt", g_txt, (unsigned)g_txtlen);
    g_noise_dumped = 1;
}

/* -------- dump_inlut -------- */
static void dump_inlut(DWORD ctx) {
    DWORD p[3] = {0,0,0};
    int c, have = 0;
    float *pf = (float *)g_big_meas;
    if (!read_mem(ctx + 0x2940, p, sizeof p)) { L("ctx+0x2940 unreadable\n"); return; }
    for (c = 0; c < 3; c++) {
        if (p[c] > 0x10000 && read_mem(p[c], pf + (size_t)c * 65536, sizeof(float) * 65536)) have = 1;
        else memset(pf + (size_t)c * 65536, 0, sizeof(float) * 65536);
    }
    g_txtlen = 0;
    T("=== attachdbg25 inlut after FUN_100183a0 (ctx+0x2940) ptrs %08x %08x %08x have=%d\n",
      p[0], p[1], p[2], have);
    for (c = 0; c < 3; c++) {
        T("inlut ch%d: [0]=%.9g [1]=%.9g [16]=%.9g [256]=%.9g [4080]=%.9g [65535]=%.9g\n", c,
          pf[(size_t)c*65536+0], pf[(size_t)c*65536+1], pf[(size_t)c*65536+16],
          pf[(size_t)c*65536+256], pf[(size_t)c*65536+4080], pf[(size_t)c*65536+65535]);
    }
    { float k2[3];
      if (read_mem(ctx + 0x58, k2, sizeof k2))
          T("ctx+0x58 (49150/LUT[65535]): %.9g %.9g %.9g\n", k2[0], k2[1], k2[2]);
      if (read_mem(ctx + 0x4c, k2, sizeof k2))
          T("ctx+0x4c (1/that):            %.9g %.9g %.9g\n", k2[0], k2[1], k2[2]);
    }
    { float fv[4];
      if (read_mem(ctx + 0x2c, &fv[0], 4) && read_mem(ctx + 0x40, &fv[1], 4) &&
          read_mem(ctx + 0x44, &fv[2], 4) && read_mem(ctx + 0x48, &fv[3], 4))
          T("ctx+0x2c=%.9g ctx+0x40=%.9g ctx+0x44=%.9g ctx+0x48=%.9g\n",
            fv[0], fv[1], fv[2], fv[3]);
    }
    if (have) post_retry("dbg25_inlut.bin", g_big_meas, (unsigned)sizeof g_big_meas);
    post_retry("dbg25_inlut.txt", g_txt, (unsigned)g_txtlen);
    g_inlut_dumped = 1;
}

/* -------- breakpoint handling -------- */
static void rearm_step_H(HANDLE th, CONTEXT *c, int bi) {  /* NB: overloaded name - real rearm_step below */
    DWORD addr = g_bp[bi].addr;
    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
    c->Eip = addr;
    c->EFlags |= 0x100;
    SetThreadContext(th, c);
    g_ss_addr = addr;
    g_ss_rearm = 1;
}

/* -------- on_bp: breakpoint dispatcher -------- */
static DWORD on_bp(int bi, DWORD tid, DWORD addr) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    DWORD stk[8] = {0};
    BOOL sok;

    if (!got) {
        L("hit %s tid=%lu GetThreadContext failed err=%lu\n", g_bp[bi].nm, (unsigned long)tid, GetLastError());
        if (th) CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 0;
    }
    sok = read_mem(c.Esp, stk, sizeof stk);

    /* BP_BLD */
    if (bi == BP_BLD) {
        g_hits_bld++;
        if (sok && g_hits_bld < 8)
            L("BLD hit %d a1=%08x ctx=%08x a3=%08x a4=%u\n", g_hits_bld, stk[1], stk[2], stk[3], stk[4]);
        rearm_step(th, &c, BP_BLD);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* BP_UNMIX */
    else if (bi == BP_UNMIX) {
        g_hits_unmix++;
        if (sok && g_hits_unmix < 8)
            L("UNMIX hit %d in=%08x out=%08x ctx=%08x mb=%08x first=%u\n", g_hits_unmix,
              stk[1], stk[2], stk[3], stk[4], stk[5]);
        if (sok && !g_in_dumped && stk[5] != 0 && stk[3] == g_mainctx && stk[1] > 0x10000) {
            g_txtlen = 0;
            dump_in(stk[1], stk[2], stk[3], stk[4], stk[5]);
        }
        if (sok && stk[3] == g_mainctx && stk[1] > 0x10000) {
            for (int w = 0; w < g_nwant; w++) {
                if (g_hits_unmix == g_want_hits[w]) {
                    unsigned short ib[3*256]; char nm[64];
                    if (read_mem(stk[1], ib, sizeof ib)) {
                        snprintf(nm, sizeof nm, "dbg25_in_%d.bin", g_hits_unmix);
                        post_retry(nm, ib, (unsigned)sizeof ib);
                        L("dumped %s\n", nm);
                    }
                    break;
                }
            }
            if (g_hits_unmix >= g_want_hits[g_nwant-1]) {
                WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
                c.Eip = addr; c.EFlags &= ~0x100; SetThreadContext(th, &c);
                CloseHandle(th); g_stop = 1;
                ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
                return 2;
            }
        }
        rearm_step(th, &c, BP_UNMIX);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* BP_MEAS */
    else if (bi == BP_MEAS) {
        g_hits_meas++;
        L("MEAS hit %d at %08x\n", g_hits_meas, addr);
        if (sok && !g_meas_dumped) {
            L("MEAS: stk[0]=%08x stk[1]=%08x\n", stk[0], stk[1]);
            dump_meas(stk[1]); g_ret_kind = 0; arm_at(BP_RET, stk[0], "RET_meas");
        }
        rearm_step(th, &c, BP_MEAS);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* BP_INLUT */
    else if (bi == BP_INLUT) {
        g_hits_inlut++;
        L("INLUT hit %d at %08x\n", g_hits_inlut, addr);
        if (sok && !g_inlut_dumped) {
            L("INLUT: stk[0]=%08x stk[1]=%08x\n", stk[0], stk[1]);
            g_ret_kind = 1; arm_at(BP_RET, stk[0], "RET_inlut");
        }
        rearm_step(th, &c, BP_INLUT);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* BP_DRAG - DRAGCore entry: param_1 = 48 row pointers (3 ch x 16 rows). */
    else if (bi == BP_DRAG) {
        g_hits_drag++;
        if (sok && g_hits_drag <= 2) {
            DWORD rows[48];
            if (read_mem(stk[1], rows, sizeof rows)) {
                for (int c = 0; c < 3; c++) {
                    unsigned char blk[512]; int ok = 1;
                    for (int r = 0; r < 16 && ok; r++) {
                        DWORD pa = rows[c * 16 + r];
                        if (pa < 0x10000) { ok = 0; break; }
                        if (!read_mem(pa, blk + r * 32, 32)) ok = 0;
                    }
                    if (ok) {
                        char nm[64];
                        snprintf(nm, sizeof nm, "dbg26_blk_%d_%d.bin", g_hits_drag, c);
                        post_retry(nm, blk, 512);
                        unsigned short *ws = (unsigned short *)blk;
                        L("  h%d ch%d row0[0..7]=%u %u %u %u %u %u %u %u\n", g_hits_drag, c,
                          ws[0], ws[1], ws[2], ws[3], ws[4], ws[5], ws[6], ws[7]);
                    }
                }
                if (g_hits_drag == 1) {
                    char b[1200]; int n = 0;
                    for (int i = 0; i < 48; i++)
                        n += snprintf(b + n, sizeof b - n, "%d:%08x ", i, rows[i]);
                    T("rows h1: %s\n", b);
                    /* also a 64-sample strip from ch0 row 0 to see the wider row */
                    unsigned char st[128];
                    if (rows[0] > 0x10000 && read_mem(rows[0], st, 128)) {
                        post_retry("dbg26_strip_0.bin", st, 128);
                    }
                }
                if (g_hits_drag == 2) {
                    post_retry("dbg26_drag.txt", g_txt, (unsigned)g_txtlen);
                    g_txtlen = 0;
                }
            }
        }
        rearm_step(th, &c, BP_DRAG);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* BP_RET */
    else if (bi == BP_RET) {
        L("RET hit at %08x kind=%d\n", addr, g_ret_kind);
        if (g_ret_kind == 0) dump_noise();
        else dump_inlut(g_mainctx);
        /* one-shot: restore the byte for good, rewind, single-step without re-arm */
        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
        g_bp[bi].armed = 0;
        c.Eip = addr; c.EFlags |= 0x100; SetThreadContext(th, &c);
        g_ss_addr = addr; g_ss_rearm = 1; g_ss_noarm = 1; g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
    /* Final else: BP_LEV (the original last branch) */
    else {
        g_hits_lev++;
        if (sok && !g_lev_done && stk[3] != 0 && stk[2] == g_mainctx) {
            float ramp[8];
            if (read_mem(stk[2] + 0x2950, ramp, sizeof ramp) && ramp[3] > ramp[0] && !g_stop) {
                g_txtlen = 0;
                deliver(stk[2], stk[1]); g_lev_done = 1;
                if (!g_inlut_dumped) {
                    L("LEV deliver done but inlut not dumped - keep running\n");
                    rearm_step(th, &c, BP_LEV);
                    g_ss_tid = tid;
                    CloseHandle(th);
                    ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
                    return 1;
                }
                /* clean detach: restore every armed byte, rewind EIP, clear TF */
                for (int k = 0; k < 7; k++) {  /* was 6, now 7 entries */
                    if (k != bi && g_bp[k].armed) {
                        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp[k].addr,
                                           &g_bp[k].orig, 1, NULL);
                        g_bp[k].armed = 0;
                    }
                }
                WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
                g_bp[bi].armed = 0;
                c.Eip = addr; c.EFlags &= ~0x100; SetThreadContext(th, &c);
                g_stop = 1;
                ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
                return 2;
            }
        }
        rearm_step(th, &c, BP_LEV);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    }
}

/* -------- main -------- */
int main(int argc, char **argv) {
    g_log = fopen("c:\\\\drag\\\\xform25.log", "a");
    L("=== attachdbg25 ===\n");
    if (argc > 1) g_pid = (DWORD)atoi(argv[1]);
    if (argc > 2) g_maxhits = atoi(argv[2]);
    if (!g_pid) {
        if (!find_pid_base(&g_pid, &g_base)) { L("no process with DRAGNKL1 found\n"); return 1; }
    }
    L("pid=%lu base=%08x maxhits=%d\n", (unsigned long)g_pid, g_base, g_maxhits);
    printf("attachdbg25 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base); fflush(stdout);
    g_proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, g_pid);
    if (!g_proc) { L("OpenProcess failed %lu\n", GetLastError()); return 2; }
    if (!DebugActiveProcess(g_pid)) { L("DebugActiveProcess failed %lu\n", GetLastError()); return 3; }
    DebugSetProcessKillOnExit(FALSE);
    if (!g_base) {
        HMODULE mods[512]; DWORD need = 0;
        if (EnumProcessModules(g_proc, mods, sizeof mods, &need)) {
            for (DWORD i = 0; i < need / sizeof(HMODULE); i++) {
                char nm[MAX_PATH] = {0};
                if (GetModuleFileNameExA(g_proc, mods[i], nm, sizeof nm - 1) && strstr(nm, "DRAGNKL1")) {
                    g_base = (DWORD)(DWORD_PTR)mods[i];
                    break;
                }
            }
        }
    }
    if (!g_base) { L("DRAGNKL1 base not found\n"); DebugActiveProcessStop(g_pid); return 4; }
    g_mainctx = g_base + RVA_MAINCTX;
    g_bp[BP_BLD].addr = g_base + RVA_BLD; g_bp[BP_BLD].nm = "BLD";
    g_bp[BP_LEV].addr = g_base + RVA_LEV; g_bp[BP_LEV].nm = "LEV";
    g_bp[BP_UNMIX].addr = g_base + RVA_UNMIX; g_bp[BP_UNMIX].nm = "UNMIX";
    g_bp[BP_MEAS].addr = g_base + RVA_MEAS; g_bp[BP_MEAS].nm = "MEAS";
    g_bp[BP_INLUT].addr = g_base + RVA_INLUT; g_bp[BP_INLUT].nm = "INLUT";
    g_bp[BP_DRAG].addr = g_base + RVA_DRAG; g_bp[BP_DRAG].nm = "DRAG";
    L("main ctx = %08x\n", g_mainctx);
    arm(BP_BLD); arm(BP_LEV); arm(BP_UNMIX); arm(BP_MEAS); arm(BP_INLUT); arm(BP_DRAG);
    printf("bp armed UNMIX @%08x, LEV @%08x, MEAS @%08x, INLUT @%08x, DRAG @%08x\n",
           g_bp[BP_UNMIX].addr, g_bp[BP_LEV].addr, g_bp[BP_MEAS].addr, g_bp[BP_INLUT].addr, g_bp[BP_DRAG].addr);
    fflush(stdout);

    while (!g_stop) {
        DEBUG_EVENT de;
        DWORD cont = DBG_CONTINUE;
        if (!WaitForDebugEvent(&de, INFINITE)) break;
        switch (de.dwDebugEventCode) {
        case EXCEPTION_DEBUG_EVENT: {
            DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
            DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
            if (code == EXCEPTION_BREAKPOINT) {
                int bi = -1;
                if (g_bp[BP_BLD].armed && addr == g_bp[BP_BLD].addr) bi = BP_BLD;
                else if (g_bp[BP_LEV].armed && addr == g_bp[BP_LEV].addr) bi = BP_LEV;
                else if (g_bp[BP_UNMIX].armed && addr == g_bp[BP_UNMIX].addr) bi = BP_UNMIX;
                else if (g_bp[BP_MEAS].armed && addr == g_bp[BP_MEAS].addr) bi = BP_MEAS;
                else if (g_bp[BP_INLUT].armed && addr == g_bp[BP_INLUT].addr) bi = BP_INLUT;
                else if (g_bp[BP_DRAG].armed && addr == g_bp[BP_DRAG].addr) bi = BP_DRAG;
                else if (g_bp[BP_RET].armed && addr == g_bp[BP_RET].addr) bi = BP_RET;
                if (bi >= 0) {
                    on_bp(bi, de.dwThreadId, addr);
                    continue;   /* on_bp already continued the event */
                }
                cont = DBG_CONTINUE;
            } else if (code == EXCEPTION_SINGLE_STEP) {
                if (de.dwThreadId == g_ss_tid && g_ss_rearm) {
                    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                    if (th) {
                        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                        if (GetThreadContext(th, &c)) { c.EFlags &= ~0x100; SetThreadContext(th, &c); }
                        CloseHandle(th);
                    }
                    if (!g_ss_noarm) { BYTE cc = 0xCC; WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_ss_addr, &cc, 1, NULL); }
                    g_ss_tid = 0; g_ss_rearm = 0; g_ss_noarm = 0;
                }
                cont = DBG_CONTINUE;
            } else if (code == EXCEPTION_ACCESS_VIOLATION) {
                L("AV at %08x (read/write=%lu addr=%08x)\n", addr,
                  de.u.Exception.ExceptionRecord.ExceptionInformation[0],
                  (unsigned long)de.u.Exception.ExceptionRecord.ExceptionInformation[1]);
                cont = DBG_EXCEPTION_NOT_HANDLED;
            } else {
                cont = DBG_EXCEPTION_NOT_HANDLED;
            }
            break;
        }
        case EXIT_PROCESS_DEBUG_EVENT:
            L("process exit code=%lu (bld=%d lev=%d unmix=%d in=%d out=%d)\n",
              de.u.ExitProcess.dwExitCode, g_hits_bld, g_hits_lev, g_hits_unmix, g_in_dumped, g_out_dumped);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            goto out;
        default: break;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
    if (g_stop) {
        L("done: bld=%d lev=%d unmix=%d in=%d out=%d -- detaching\n",
          g_hits_bld, g_hits_lev, g_hits_unmix, g_in_dumped, g_out_dumped);
        DebugActiveProcessStop(g_pid);
        L("detached\n");
    }
out:
    if (g_log) fclose(g_log);
    return 0;
}