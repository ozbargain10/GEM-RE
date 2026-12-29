/* attachdbg14.c - live attach to Nikon Scan, read the ROC level stage.
 *
 * Breakpoint at DRAGNKL1 FUN_100156a0 (base+0x156a0) - the per-block level
 * lookup FUN_100156a0(a1=buf, a2=ctx, a3=first).  The ramp at ctx+0x2950 and
 * the three level LUTs at ctx+0x659c/65a0/65a4 are filled by FUN_10016230 and
 * friends BEFORE the first per-block call, so the first hit with first != 0
 * sees them populated.
 *
 * DELIVERY RULE (2026-12-29): the FIRST thing after the breakpoint hits is an
 * inline HTTP POST to 10.0.2.2:8123 with the summary text, then the binary
 * dumps; only after the POSTs are attempted are any files written, and the UI
 * is never touched.
 *
 *   POST /dbg14_sum.txt      summary text
 *   POST /dbg14_levellut.bin 3 x 65536 float level LUTs
 *   POST /dbg14_ctx.bin      ctx[0..0x200]
 * then (after POST) appends the same text to c:\drag\xform14.log and writes
 * c:\drag\dbg14_*.bin, restores the breakpoint byte, detaches.
 *
 * usage: attachdbg14.exe [pid] [maxhits]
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
#define HOSTIP   "10.0.2.2"
#define HOSTPORT 8123

static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_bp;
static BYTE   g_o_bp;
static int    g_arm;
static DWORD  g_ss_tid;
static int    g_ss_rearm;
static int    g_hits, g_first_hits, g_dumped, g_stop;
static int    g_maxhits = 120;
static DWORD  g_pid;

static char   g_txt[16384];      /* summary accumulated in memory */
static int    g_txtlen;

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
static void arm(DWORD addr, BYTE *orig, int *armed, const char *nm) {
    BYTE b, cc = 0xCC;
    if (!read_mem(addr, &b, 1)) { L("  cannot read %s @%08x\n", nm, addr); return; }
    if (b == 0xCC) { L("  %s already has 0xCC (%08x)\n", nm, addr); return; }
    *orig = b;
    if (!WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &cc, 1, NULL))
        { L("  write failed %s @%08x err=%lu\n", nm, addr, GetLastError()); return; }
    *armed = 1;
    L("  bp armed: %s @%08x (orig %02x)\n", nm, addr, b);
}

/* ---- HTTP POST over winsock, no PowerShell, no file needed ---- */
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
    DWORD tmo = 5000;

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
/* retry a few times: the guest link comes up late after boot */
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

static float g_lut[65536];

static void dump_ctx(DWORD ctx) {
    float f[0x40];
    float ramp[8];
    DWORD p[3];
    DWORD mode = 0; float gain = 0, sc[9];
    int ch;
    static unsigned char raw[0x200];

    if (!read_mem(ctx, f, sizeof f)) { L("  ctx unreadable @%08x\n", ctx); T("  ctx unreadable @%08x\n", ctx); return; }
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

    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        T("level LUT ptrs ctx+0x659c/65a0/65a4: %08x %08x %08x\n", p[0], p[1], p[2]);
        static const int at[] = {0, 1, 16, 64, 256, 1024, 4096, 16384, 32768, 65535};
        for (ch = 0; ch < 3; ch++) {
            if (p[ch] && read_mem(p[ch], g_lut, sizeof g_lut)) {
                T("LUT %c (65635 floats at %08x):", "RGB"[ch], p[ch]);
                for (int k = 0; k < (int)(sizeof at / sizeof at[0]); k++)
                    T(" [%d]=%.6g", at[k], g_lut[at[k]]);
                T("\n");
            } else T("LUT %c unreadable (ptr %08x)\n", "RGB"[ch], p[ch]);
        }
    } else T("ctx+0x659c unreadable\n");

    if (read_mem(ctx, raw, sizeof raw)) {
        /* after the POSTs */
    }
}

/* POST everything, then write files.  Returns 0 if the summary POST got 200. */
static int deliver(DWORD ctx) {
    int rc;
    static unsigned char raw[0x200];
    static float lut3[3 * 65536];
    DWORD p[3];
    int ch, have_lut = 0;

    T("=== attachdbg14 pid=%lu base=%08x hits=%d\n", (unsigned long)g_pid, g_base, g_hits);
    dump_ctx(ctx);

    /* snapshot the LUTs into one buffer for the binary POST */
    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        have_lut = 1;
        for (ch = 0; ch < 3; ch++) {
            if (!p[ch] || !read_mem(p[ch], lut3 + (size_t)ch * 65536, sizeof(float) * 65536))
                memset(lut3 + (size_t)ch * 65536, 0, sizeof(float) * 65536);
        }
    }

    /* --- POST FIRST --- */
    rc = post_retry("dbg14_sum.txt", g_txt, (unsigned)g_txtlen);
    if (have_lut) post_retry("dbg14_levellut.bin", lut3, (unsigned)sizeof lut3);
    if (read_mem(ctx, raw, sizeof raw)) post_retry("dbg14_ctx.bin", raw, (unsigned)sizeof raw);

    /* --- only now: files on the guest disk, and the log --- */
    if (have_lut) {
        FILE *g = fopen("c:\\drag\\dbg14_levellut.bin", "wb");
        if (g) { fwrite(lut3, 1, sizeof lut3, g); fclose(g); L("  wrote c:\\drag\\dbg14_levellut.bin\n"); }
    }
    if (read_mem(ctx, raw, sizeof raw)) {
        FILE *g = fopen("c:\\drag\\dbg14_ctx.bin", "wb");
        if (g) { fwrite(raw, 1, sizeof raw, g); fclose(g); L("  wrote c:\\drag\\dbg14_ctx.bin\n"); }
    }
    if (g_log) { fwrite(g_txt, 1, g_txtlen, g_log); fflush(g_log); }
    L("deliver rc=%d (0 = summary POST 200)\n", rc);
    return rc;
}

static DWORD on_bp(DWORD tid, DWORD addr) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    DWORD stk[8] = {0};
    BOOL sok;
    g_hits++;
    if (!got) {
        L("hit %d tid=%lu GetThreadContext failed err=%lu\n", g_hits, (unsigned long)tid, GetLastError());
        if (th) CloseHandle(th);
        return DBG_CONTINUE;
    }
    sok = read_mem(c.Esp, stk, sizeof stk);
    if (!sok) { L("hit %d stack unreadable @%08x\n", g_hits, c.Esp); }

    /* FUN_100156a0(a1=buf, a2=ctx, a3=first): first = stk[3], ctx = stk[2]
     * Qualify only the ROC stage: mode word base+0x32ae20 must be 0x0b. */
    if (sok && stk[3] != 0 && !g_dumped) {
        DWORD ctx = stk[2];
        float ramp[8];
        DWORD mode0 = 0xffffffff;
        read_mem(g_base + 0x32ae20, &mode0, 4);
        g_first_hits++;
        L("hit %d first!=0: a1=%08x ctx=%08x first=%u mode=%lu\n",
          g_hits, stk[1], stk[2], stk[3], (unsigned long)mode0);
        if (mode0 != 0xb) {
            L("  mode %lu != 0x0b, skip\n", (unsigned long)mode0);
        } else if (read_mem(ctx + 0x2950, ramp, sizeof ramp) && ramp[3] > ramp[0]) {
            T("hit %d tid=%lu\n", g_hits, (unsigned long)tid);
            deliver(ctx);
            g_dumped = 1;
            /* restore the byte, rewind EIP, let it continue, then detach */
            WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_o_bp, 1, NULL);
            c.Eip = addr;
            c.EFlags &= ~0x100;
            SetThreadContext(th, &c);
            CloseHandle(th);
            g_stop = 1;
            return DBG_CONTINUE;
        } else {
            L("  ramp not initialised at this hit (skip)\n");
        }
    }
    if (g_hits >= g_maxhits && !g_dumped) {
        L("maxhits reached without a qualified hit (first_hits=%d)\n", g_first_hits);
    }
    /* restore byte, rewind eip, single step, re-arm */
    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_o_bp, 1, NULL);
    c.Eip = addr;
    c.EFlags |= 0x100;
    if (!SetThreadContext(th, &c)) L("  SetThreadContext failed err=%lu\n", GetLastError());
    g_ss_tid = tid; g_ss_rearm = 1;
    if (th) CloseHandle(th);
    return DBG_CONTINUE;
}

int main(int argc, char **argv) {
    g_log = fopen("c:\\drag\\xform14.log", "a");
    L("=== attachdbg14 %s\n", "");
    if (argc > 1) g_pid = (DWORD)atoi(argv[1]);
    if (argc > 2) g_maxhits = atoi(argv[2]);
    if (!g_pid) {
        if (!find_pid_base(&g_pid, &g_base)) { L("no process with DRAGNKL1 found\n"); return 1; }
    }
    L("pid=%lu base=%08x maxhits=%d\n", (unsigned long)g_pid, g_maxhits);
    printf("attachdbg14 pid=%lu base=%08x\n", (unsigned long)g_pid, g_base);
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
                    L("DRAGNKL1 base=%08x (%s)\n", g_base, nm);
                    break;
                }
            }
        }
    }
    if (!g_base) { L("DRAGNKL1 base not found\n"); DebugActiveProcessStop(g_pid); return 4; }
    g_bp = g_base + RVA_LEV;
    arm(g_bp, &g_o_bp, &g_arm, "LEV");
    printf("bp armed @%08x\n", g_bp); fflush(stdout);

    while (!g_stop) {
        DEBUG_EVENT de;
        DWORD cont = DBG_CONTINUE;
        if (!WaitForDebugEvent(&de, INFINITE)) break;
        switch (de.dwDebugEventCode) {
        case EXCEPTION_DEBUG_EVENT: {
            DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
            DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
            if (code == EXCEPTION_BREAKPOINT) {
                if (addr == g_bp && g_arm) cont = on_bp(de.dwThreadId, addr);
                else if (addr == 0 || addr == (DWORD)(DWORD_PTR)-1) cont = DBG_CONTINUE;
                else { L("  foreign bp @%08x\n", addr); cont = DBG_CONTINUE; }
            } else if (code == EXCEPTION_SINGLE_STEP) {
                if (de.dwThreadId == g_ss_tid) {
                    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                    if (th) {
                        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                        if (GetThreadContext(th, &c)) { c.EFlags &= ~0x100; SetThreadContext(th, &c); }
                        CloseHandle(th);
                    }
                    if (g_ss_rearm == 1) {
                        BYTE cc = 0xCC;
                        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp, &cc, 1, NULL);
                    }
                    g_ss_tid = 0; g_ss_rearm = 0;
                }
                cont = DBG_CONTINUE;
            } else if (code == EXCEPTION_ACCESS_VIOLATION) {
                L("AV at %08x (read/write=%lu addr=%08x)\n", addr,
                  de.u.Exception.ExceptionRecord.ExceptionInformation[0],
                  (unsigned long)de.u.Exception.ExceptionRecord.ExceptionInformation[1]);
                cont = DBG_EXCEPTION_NOT_HANDLED;
            } else {
                L("exception %08lx at %08x\n", (unsigned long)code, addr);
                cont = DBG_EXCEPTION_NOT_HANDLED;
            }
            break;
        }
        case EXIT_PROCESS_DEBUG_EVENT:
            L("process exit code=%lu (hits=%d first_hits=%d dumped=%d)\n",
              de.u.ExitProcess.dwExitCode, g_hits, g_first_hits, g_dumped);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            goto out;
        default: break;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
    if (g_stop) {
        L("done: hits=%d first_hits=%d dumped=%d -- detaching\n", g_hits, g_first_hits, g_dumped);
        DebugActiveProcessStop(g_pid);
        L("detached\n");
    }
out:
    if (g_log) fclose(g_log);
    return 0;
}
