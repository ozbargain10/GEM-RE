/* attachdbg18.c - live dump of the normalise-statistics reference itself.
 *
 * The missing quantity (Ultron 12:45): the unmixed 352x556x3 float reference
 * that FUN_10016230 reads - the buffer passed as param_1 at base+0x16230.
 *
 * Two breakpoints:
 *   BLD  base+0x16230  FUN_10016230(a1=ref, a2=ctx, a3=modeptr, a4) entry.
 *        On the first hit whose ctx == base+0x32b360 (the main ctx) the
 *        reference buffer a1 is read (3*354*556 floats = 2,361,888 B (stride = width 354, packed)) and
 *        POSTed:
 *          dbg18_ref.txt   dims, pointers, per-channel min/max/mean, first vals
 *          dbg18_ref.bin   the 2,349,696 B buffer
 *          dbg18_bldctx.bin ctx[0..0x200] at entry (pre-build)
 *   LEV  base+0x156a0  FUN_100156a0(buf, ctx, first) first hit with first!=0,
 *        ctx == main ctx, ramp initialised: as attachdbg14 -
 *          dbg18_sum.txt       summary (ramp, six k, gain, LUT table)
 *          dbg18_levellut.bin  3 x 65536 float
 *          dbg18_ctx.bin       ctx[0..0x200]
 *          dbg18_ref_post.bin  the same reference buffer re-read at LEV time
 *        and the number of floats that changed since the entry dump.
 *
 * DELIVERY RULE: POSTs are attempted FIRST (raw winsock, no PowerShell);
 * guest-disk files are written only afterwards.  UI never touched.
 *
 * usage: attachdbg18.exe [pid] [maxhits]
 */
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

#define RVA_LEV  0x156a0
#define RVA_BLD  0x16230
#define RVA_MAINCTX 0x32b360
#define REF_W 354
#define REF_H 556
#define REF_FLOATS (3u*REF_W*REF_H)
#define REF_BYTES  (REF_FLOATS*4u)
#define HOSTIP   "10.0.2.2"
#define HOSTPORT 8123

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
static int    g_hits_bld, g_hits_lev;

static struct { DWORD addr; BYTE orig; int armed; const char *nm; } g_bp[2];
#define BP_BLD 0
#define BP_LEV 1

static char   g_txt[32768];
static int    g_txtlen;

static float *g_ref_copy;      /* entry snapshot for the change count */
static DWORD  g_ref_ptr;
static int    g_ref_dumped;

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
static size_t read_mem_chunked(DWORD addr, void *buf, size_t n) {
    size_t done = 0;
    while (done < n) {
        SIZE_T got = 0, want = (n - done) > 65536 ? 65536 : (n - done);
        if (!ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)(addr + (DWORD)done),
                               (char *)buf + done, want, &got) || got == 0)
            break;
        done += (size_t)got;
    }
    return done;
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

/* ---- HTTP POST over winsock ---- */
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
        {
            fd_set wf; struct timeval tv;
            FD_ZERO(&wf); FD_SET(s, &wf); tv.tv_sec = 4; tv.tv_usec = 0;
            r = select(0, NULL, &wf, NULL, &tv);
            if (r <= 0) { closesocket(s); return -3; }
        }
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
                if (GetModuleFileNameExA(h, mods[i], nm, sizeof nm - 1) &&
                    strstr(nm, "DRAGNKL1")) {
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

/* ---- reference dump at FUN_10016230 entry ---- */
static void dump_ref(DWORD ptr, DWORD ctx, DWORD modeptr, DWORD a4) {
    float *buf;
    size_t n;
    double s[3] = {0, 0, 0};
    float mn[3], mx[3];
    int ok;
    static unsigned char raw[0x200];

    buf = (float *)malloc(REF_BYTES);
    if (!buf) { L("  no mem for ref dump\n"); return; }
    memset(buf, 0, REF_BYTES);
    n = read_mem_chunked(ptr, buf, REF_BYTES);
    for (int c = 0; c < 3; c++) { mn[c] = buf[c * REF_W * REF_H]; mx[c] = mn[c]; }
    for (unsigned i = 0; i < REF_FLOATS; i++) {
        int c = (int)(i / (REF_W * REF_H));
        float v = buf[i];
        if (v < mn[c]) mn[c] = v;
        if (v > mx[c]) mx[c] = v;
        s[c] += v;
    }
    T("=== attachdbg18 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
    T("BLD hit %d: FUN_10016230 entry a1(ref)=%08x ctx=%08x a3(modeptr)=%08x a4=%u\n",
      g_hits_bld, ptr, ctx, modeptr, a4);
    T("ref read %zu of %u bytes\n", n, REF_BYTES);
    for (int c = 0; c < 3; c++)
        T("ref ch%d (n=%u): min=%.9g max=%.9g mean=%.9g\n", c, REF_W * REF_H,
          mn[c], mx[c], s[c] / (REF_W * REF_H));
    T("ref first 12: %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
      buf[0], buf[1], buf[2], buf[3], buf[4], buf[5],
      buf[6], buf[7], buf[8], buf[9], buf[10], buf[11]);

    ok = post_retry("dbg18_ref.txt", g_txt, (unsigned)g_txtlen);
    post_retry("dbg18_ref.bin", buf, (unsigned)n ? (unsigned)n : REF_BYTES);
    if (read_mem(ctx, raw, sizeof raw)) post_retry("dbg18_bldctx.bin", raw, sizeof raw);
    { static unsigned char mb[512];
      if (modeptr && read_mem(modeptr, mb, sizeof mb)) post_retry("dbg18_mode.bin", mb, sizeof mb); }
    L("dump_ref: reads OK=%d, POST rc=%d, n=%zu\n", n == REF_BYTES, ok, n);

    /* guest disk copy + keep snapshot */
    { FILE *g = fopen("c:\\drag\\dbg18_ref.bin", "wb");
      if (g) { fwrite(buf, 1, REF_BYTES, g); fclose(g); L("  wrote c:\\drag\\dbg18_ref.bin\n"); } }
    g_ref_copy = buf;
    g_ref_ptr = ptr;
    g_ref_dumped = 1;
}

/* ---- ctx / ramp / LUT dump at FUN_100156a0 ---- */
static float g_lut[65536];

static void dump_ctx(DWORD ctx) {
    float f[0x40];
    float ramp[8];
    DWORD p[3];
    DWORD mode = 0; float gain = 0, sc[9];

    if (!read_mem(ctx, f, sizeof f)) { T("  ctx unreadable @%08x\n", ctx); return; }
    T("ctx=%08x  ctx+4=%d ctx+8=%d\n", ctx, *(int *)(f + 1), *(int *)(f + 2));
    T("ctx+0x14=%u ctx+0x16=%u ctx+0x18=%u ctx+0x1a=%u\n",
      *(unsigned short *)((char *)f + 0x14), *(unsigned short *)((char *)f + 0x16),
      *(unsigned short *)((char *)f + 0x18), *(unsigned short *)((char *)f + 0x1a));
    T("ctx+0x64..0x78 (six k):");
    for (int i = 0; i < 6; i++) T(" %.9g", f[(0x64 + 4 * i) / 4]);
    T("\n");
    T("ctx+0x7c..0x94:");
    for (int i = 0; i < 7; i++) T(" %.9g", f[(0x7c + 4 * i) / 4]);
    T("\n");
    T("ctx+0x40..0x60:");
    for (int i = 0; i < 9; i++) T(" %.9g", f[(0x40 + 4 * i) / 4]);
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
        if (ramp[3] == ramp[0] && ramp[4] == ramp[1] && ramp[5] == ramp[2])
            T("  (WARNING: ramp min == max - level stage not initialised yet)\n");
    } else T("ctx+0x2950 unreadable\n");
    if (read_mem(ctx + 0x2968, ramp, sizeof ramp)) {
        T("ctx+0x2968..74: %.9g %.9g %.9g %.9g\n", ramp[0], ramp[1], ramp[2], ramp[3]);
    }
    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        T("level LUT ptrs ctx+0x659c/65a0/65a4: %08x %08x %08x\n", p[0], p[1], p[2]);
        static const int at[] = {0, 1, 16, 64, 256, 1024, 4096, 16384, 32768, 65535};
        for (int ch = 0; ch < 3; ch++) {
            if (p[ch] && read_mem(p[ch], g_lut, sizeof g_lut)) {
                T("LUT %c (65536 floats at %08x):", "RGB"[ch], p[ch]);
                for (int k = 0; k < (int)(sizeof at / sizeof at[0]); k++)
                    T(" [%d]=%.6g", at[k], g_lut[at[k]]);
                T("\n");
            } else T("LUT %c unreadable (ptr %08x)\n", "RGB"[ch], p[ch]);
        }
    } else T("ctx+0x659c unreadable\n");
}

static int deliver(DWORD ctx) {
    int rc;
    static unsigned char raw[0x200];
    static float lut3[3 * 65536];
    DWORD p[3];
    int have_lut = 0;

    T("=== attachdbg18 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
    T("LEV hit %d: FUN_100156a0 first!=0\n", g_hits_lev);
    dump_ctx(ctx);

    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        have_lut = 1;
        for (int ch = 0; ch < 3; ch++) {
            if (!p[ch] || !read_mem(p[ch], lut3 + (size_t)ch * 65536, sizeof(float) * 65536))
                memset(lut3 + (size_t)ch * 65536, 0, sizeof(float) * 65536);
        }
    }

    rc = post_retry("dbg18_sum.txt", g_txt, (unsigned)g_txtlen);
    if (have_lut) post_retry("dbg18_levellut.bin", lut3, (unsigned)sizeof lut3);
    if (read_mem(ctx, raw, sizeof raw)) post_retry("dbg18_ctx.bin", raw, sizeof raw);

    /* re-read the reference at LUT time and count changes since entry */
    if (g_ref_ptr) {
        float *now = (float *)malloc(REF_BYTES);
        if (now) {
            size_t n = read_mem_chunked(g_ref_ptr, now, REF_BYTES);
            long diff = 0;
            if (n == REF_BYTES && g_ref_copy) {
                for (unsigned i = 0; i < REF_FLOATS; i++)
                    if (memcmp(&now[i], &g_ref_copy[i], 4)) diff++;
            }
            { char b[200];
              snprintf(b, sizeof b, "ref at LUT time: ptr=%08x read=%zu changed_floats=%ld of %u\n",
                       g_ref_ptr, n, diff, REF_FLOATS);
              L("%s", b);
              post_retry("dbg18_refpost.txt", b, (unsigned)strlen(b));
            }
            post_retry("dbg18_ref_post.bin", now, (unsigned)(n ? n : REF_BYTES));
            { FILE *g = fopen("c:\\drag\\dbg18_ref_post.bin", "wb");
              if (g) { fwrite(now, 1, REF_BYTES, g); fclose(g); } }
            free(now);
        }
    }

    if (have_lut) {
        FILE *g = fopen("c:\\drag\\dbg18_levellut.bin", "wb");
        if (g) { fwrite(lut3, 1, sizeof lut3, g); fclose(g); }
    }
    if (read_mem(ctx, raw, sizeof raw)) {
        FILE *g = fopen("c:\\drag\\dbg18_ctx.bin", "wb");
        if (g) { fwrite(raw, 1, sizeof raw, g); fclose(g); }
    }
    if (g_log) { fwrite(g_txt, 1, g_txtlen, g_log); fflush(g_log); }
    L("deliver rc=%d (0 = summary POST 200)\n", rc);
    return rc;
}

/* ---- breakpoint handling ---- */
static void rearm_step(HANDLE th, CONTEXT *c, int bi) {
    DWORD addr = g_bp[bi].addr;
    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
    c->Eip = addr;
    c->EFlags |= 0x100;
    SetThreadContext(th, c);
    g_ss_tid = 0; /* filled by caller */
    g_ss_addr = addr;
    g_ss_rearm = 1;
}

static DWORD on_bp(int bi, DWORD tid, DWORD addr) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    DWORD stk[8] = {0};
    BOOL sok;
    DWORD target = 0;

    if (!got) {
        L("hit %s tid=%lu GetThreadContext failed err=%lu\n", g_bp[bi].nm, (unsigned long)tid, GetLastError());
        if (th) CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 0;
    }
    sok = read_mem(c.Esp, stk, sizeof stk);

    if (bi == BP_BLD) {
        g_hits_bld++;
        if (sok) {
            L("BLD hit %d tid=%lu a1=%08x ctx=%08x a3=%08x a4=%u\n", g_hits_bld,
              (unsigned long)tid, stk[1], stk[2], stk[3], stk[4]);
            T("BLD hit %d: a1=%08x ctx=%08x a3=%08x a4=%u\n", g_hits_bld, stk[1], stk[2], stk[3], stk[4]);
            if (!g_ref_dumped && stk[2] == g_mainctx && stk[1] > 0x10000) {
                dump_ref(stk[1], stk[2], stk[3], stk[4]);
                target = g_mainctx;
            }
        }
        rearm_step(th, &c, BP_BLD);
        g_ss_tid = tid;
        CloseHandle(th);
        ContinueDebugEvent(g_pid, tid, DBG_CONTINUE);
        return 1;
    } else {
        g_hits_lev++;
        if (sok && stk[3] != 0 && stk[2] == g_mainctx) {
            float ramp[8];
            if (read_mem(stk[2] + 0x2950, ramp, sizeof ramp) && ramp[3] > ramp[0] && !g_stop) {
                deliver(stk[2]);
                /* final: restore byte, rewind EIP, continue, detach */
                WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_bp[bi].orig, 1, NULL);
                c.Eip = addr;
                c.EFlags &= ~0x100;
                SetThreadContext(th, &c);
                CloseHandle(th);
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
    (void)target;
    return 0;
}

int main(int argc, char **argv) {
    g_log = fopen("c:\\drag\\xform17.log", "a");
    L("=== attachdbg18 ===\n");
    if (argc > 1) g_pid = (DWORD)atoi(argv[1]);
    if (argc > 2) g_maxhits = atoi(argv[2]);
    if (!g_pid) {
        if (!find_pid_base(&g_pid, &g_base)) { L("no process with DRAGNKL1 found\n"); return 1; }
    }
    L("pid=%lu base=%08x maxhits=%d\n", (unsigned long)g_pid, g_base, g_maxhits);
    printf("attachdbg18 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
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
    L("main ctx = %08x\n", g_mainctx);
    arm(BP_BLD);
    arm(BP_LEV);
    printf("bp armed BLD @%08x, LEV @%08x\n", g_bp[BP_BLD].addr, g_bp[BP_LEV].addr); fflush(stdout);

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
                if (bi >= 0) {
                    int r = on_bp(bi, de.dwThreadId, addr);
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
                    { BYTE cc = 0xCC;
                      WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_ss_addr, &cc, 1, NULL); }
                    g_ss_tid = 0; g_ss_rearm = 0;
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
            L("process exit code=%lu (bld=%d lev=%d dumped=%d)\n",
              de.u.ExitProcess.dwExitCode, g_hits_bld, g_hits_lev, g_ref_dumped);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            goto out;
        default: break;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
    if (g_stop) {
        L("done: bld=%d lev=%d ref_dumped=%d -- detaching\n", g_hits_bld, g_hits_lev, g_ref_dumped);
        /* arm LEV if it was never armed (ref dumped case arms it below) */
        DebugActiveProcessStop(g_pid);
        L("detached\n");
    }
out:
    if (g_log) fclose(g_log);
    return 0;
}
