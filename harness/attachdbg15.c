/* attachdbg15.c - ROC gain / k sweep + fade-coefficient (FUN_100192f0) probe.
 *
 *   attachdbg15.exe read <tag>
 *       no debugger: open the Nikon Scan process that has DRAGNKL1 loaded and
 *       ReadProcessMemory gain (base+0x32ae44), the six k (ctx+0x64..0x78,
 *       ctx = base+0x32b360), d-terms (ctx+0x7c..0x94), scaled k
 *       (base+0x7ee30), ramp (ctx+0x2950..0x2964), mode word (base+0x32ae20).
 *       POSTs the text to 10.0.2.2:8123 as rocgain_<tag>.txt FIRST, then
 *       writes c:\drag\rocgain_<tag>.txt.
 *
 *   attachdbg15.exe bp <tag> <secs>
 *       debugger attach, breakpoint at DRAGNKL1 FUN_100192f0 (base+0x192f0,
 *       the k / fade-coefficient writer).  On entry records the arguments
 *       (param_1 floats, *param_3 mode index, ctx before), plants a one-shot
 *       breakpoint at the return address and on the way out reads the six k
 *       ctx+0x64..0x78 that the function actually wrote.  Detaches after
 *       <secs> seconds or on the Nth hit, restores the breakpoint byte.
 *       POSTs the text as dbg15_<tag>.txt FIRST, then writes the guest file.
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

#define HOSTIP   "10.0.2.2"
#define HOSTPORT 8123
#define RVA_FADE 0x192f0

static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_pid;

static char   g_txt[32768];
static int    g_txtlen;
static char   g_tag[64] = "x";

static void T(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if (g_txtlen < (int)sizeof g_txt - 1)
        g_txtlen += vsnprintf(g_txt + g_txtlen, sizeof g_txt - g_txtlen, fmt, ap);
    va_end(ap);
}
static void L(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    if (g_log) { vfprintf(g_log, fmt, ap); fflush(g_log); }
    va_end(ap);
}
static BOOL read_mem(DWORD addr, void *buf, size_t n) {
    SIZE_T got = 0;
    if (!addr) return FALSE;
    if (!ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)addr, buf, n, &got)) return FALSE;
    return got == n;
}

static int g_wsa;
static int post_http(const char *name, const void *data, unsigned len) {
    WSADATA wsa; SOCKET s; struct sockaddr_in a; unsigned long nb = 1;
    char hdr[300]; int hl, r; const char *p = (const char *)data; unsigned sent = 0;
    char rb[256]; int n; DWORD tmo = 5000;
    if (!g_wsa) { WSAStartup(0x0101, &wsa); g_wsa = 1; }
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) return -1;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(HOSTPORT); a.sin_addr.s_addr = inet_addr(HOSTIP);
    ioctlsocket(s, FIONBIO, &nb);
    r = connect(s, (struct sockaddr *)&a, sizeof a);
    if (r != 0) {
        int e = WSAGetLastError();
        if (e != WSAEWOULDBLOCK) { closesocket(s); return -2; }
        { fd_set wf; struct timeval tv; FD_ZERO(&wf); FD_SET(s, &wf);
          tv.tv_sec = 4; tv.tv_usec = 0;
          r = select(0, NULL, &wf, NULL, &tv);
          if (r <= 0) { closesocket(s); return -3; } }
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
        if (r == 0) return 0;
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

/* ---- shared snapshot of the ROC globals (read mode) ---- */
static void snap_globals(void) {
    DWORD ctx = g_base + 0x32b360;
    float k[6] = {0}, d[7] = {0}, sc[6] = {0}, ramp[8] = {0};
    DWORD mode = 0xffffffff, btarget = 0, bcount = 0;
    float gain = -1.0f;
    unsigned char c0 = 0xff, c4 = 0, c8 = 0;

    read_mem(g_base + 0x32ae20, &mode, 4);
    read_mem(g_base + 0x32ae44, &gain, 4);
    read_mem(g_base + 0x32ae2c, &btarget, 4);
    read_mem(g_base + 0x7ed1c, &bcount, 4);
    read_mem(ctx + 0x64, k, sizeof k);
    read_mem(ctx + 0x7c, d, sizeof d);
    read_mem(g_base + 0x7ee30, sc, sizeof sc);
    read_mem(ctx + 0x2950, ramp, sizeof ramp);
    read_mem(ctx, &c0, 1);
    read_mem(ctx + 4, &c4, 1);
    read_mem(ctx + 8, &c8, 1);

    T("tag=%s pid=%lu base=%08x ctx=%08x\n", g_tag, (unsigned long)g_pid, g_base, ctx);
    T("mode word base+32ae20 = %u (0x%x)\n", mode, mode);
    T("gain base+32ae44 = %.9g\n", gain);
    T("ctx[0]=%u ctx+4=%u ctx+8=%u\n", c0, c4, c8);
    T("six k ctx+64..78:");
    for (int i = 0; i < 6; i++) T(" %.9g", k[i]);
    T("\n");
    T("d-terms ctx+7c..94:");
    for (int i = 0; i < 7; i++) T(" %.9g", d[i]);
    T("\n");
    T("scaled k base+7ee30..7ee44:");
    for (int i = 0; i < 6; i++) T(" %.9g", sc[i]);
    T("\n");
    T("ramp min ctx+2950: %.9g %.9g %.9g\n", ramp[0], ramp[1], ramp[2]);
    T("ramp max ctx+295c: %.9g %.9g %.9g\n", ramp[3], ramp[4], ramp[5]);
    T("block count base+7ed1c = %lu of base+32ae2c = %lu\n",
      (unsigned long)bcount, (unsigned long)btarget);
}

static void finish(const char *prefix) {
    char name[128];
    _snprintf(name, sizeof name - 1, "%s_%s.txt", prefix, g_tag);
    post_retry(name, g_txt, (unsigned)g_txtlen);
    {
        char path[256];
        FILE *f;
        _snprintf(path, sizeof path - 1, "c:\\drag\\%s", name);
        f = fopen(path, "wb");
        if (f) { fwrite(g_txt, 1, g_txtlen, f); fclose(f); }
    }
    if (g_log) { fwrite(g_txt, 1, g_txtlen, g_log); fflush(g_log); }
    for (int i = 0; i < g_txtlen; i++) putchar(g_txt[i]);
    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        printf("usage: attachdbg15.exe read <tag> | bp <tag> <secs>\n");
        return 1;
    }
    strncpy(g_tag, argv[2], sizeof g_tag - 1);
    if (!find_pid_base(&g_pid, &g_base)) { printf("no process with DRAGNKL1\n"); return 1; }
    g_proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, g_pid);
    if (!g_proc) { printf("OpenProcess failed %lu\n", GetLastError()); return 2; }
    if (strcmp(argv[1], "read") == 0) {
        snap_globals();
        finish("rocgain");
        return 0;
    }
    if (strcmp(argv[1], "watch") == 0) {
        /* watch <tag> <ms>: poll the ROC globals every 50 ms, record every change */
        DWORD ms = argc > 3 ? (DWORD)atoi(argv[3]) : 60000;
        DWORD t0 = GetTickCount();
        float pg = -12345.0f, pk[6] = {-1,-1,-1,-1,-1,-1};
        DWORD pmode = 0xffffffff;
        int changes = 0, seen_nz = 0;
        DWORD ctx = g_base + 0x32b360;
        T("attachdbg15 watch tag=%s pid=%lu base=%08x ctx=%08x ms=%lu\n",
          g_tag, (unsigned long)g_pid, g_base, ctx, (unsigned long)ms);
        while ((GetTickCount() - t0) < ms) {
            float gain = 0, k[6] = {0}, d[7] = {0}, sc[6] = {0}, ramp[8] = {0};
            DWORD mode = 0;
            int diff = 0;
            read_mem(g_base + 0x32ae44, &gain, 4);
            read_mem(ctx + 0x64, k, sizeof k);
            read_mem(g_base + 0x32ae20, &mode, 4);
            if (gain != pg || mode != pmode) diff = 1;
            for (int i = 0; i < 6; i++) if (k[i] != pk[i]) diff = 1;
            if (diff) {
                read_mem(ctx + 0x7c, d, sizeof d);
                read_mem(g_base + 0x7ee30, sc, sizeof sc);
                read_mem(ctx + 0x2950, ramp, sizeof ramp);
                T("t=%lu ms mode=%lu gain=%.9g k= %.9g %.9g %.9g %.9g %.9g %.9g\n",
                  (unsigned long)(GetTickCount() - t0), (unsigned long)mode, gain,
                  k[0], k[1], k[2], k[3], k[4], k[5]);
                T("   d= %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                  d[0], d[1], d[2], d[3], d[4], d[5], d[6]);
                T("   sc= %.9g %.9g %.9g %.9g %.9g %.9g  ramp= %.6g %.6g %.6g / %.6g %.6g %.6g\n",
                  sc[0], sc[1], sc[2], sc[3], sc[4], sc[5],
                  ramp[0], ramp[1], ramp[2], ramp[3], ramp[4], ramp[5]);
                changes++;
                pg = gain; pmode = mode;
                for (int i = 0; i < 6; i++) pk[i] = k[i];
                if (gain != 0) seen_nz = 1;
            }
            Sleep(50);
        }
        T("end: changes=%d saw_nonzero_gain=%d\n", changes, seen_nz);
        finish("rocwatch");
        return 0;
    }
    if (strcmp(argv[1], "bp") == 0) {
        int secs = argc > 3 ? atoi(argv[3]) : 60;
        DWORD bpA, bpB = 0;
        BYTE oA = 0, oB = 0;
        int armedA = 0, armedB = 0;
        DWORD ss_tid = 0, rearm_addr = 0;
        int hits = 0, retarmed = 0;
        DWORD t0;

        bpA = g_base + RVA_FADE;
        {
            BYTE b = 0, cc = 0xCC;
            if (!read_mem(bpA, &b, 1)) { printf("cannot read %08x\n", bpA); return 3; }
            if (b == 0xCC) { printf("bpA already CC\n"); return 3; }
            oA = b;
            if (!WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &cc, 1, NULL)) {
                printf("write failed %lu\n", GetLastError()); return 3;
            }
            armedA = 1;
        }
        if (!DebugActiveProcess(g_pid)) { printf("DebugActiveProcess failed %lu\n", GetLastError()); return 4; }
        DebugSetProcessKillOnExit(FALSE);
        T("attachdbg15 bp tag=%s pid=%lu base=%08x bpFADE=%08x (orig %02x) secs=%d\n",
          g_tag, (unsigned long)g_pid, g_base, bpA, oA, secs);
        t0 = GetTickCount();
        for (;;) {
            DEBUG_EVENT de;
            DWORD cont = DBG_CONTINUE;
            DWORD waited = WaitForDebugEvent(&de, 500);
            if (!waited) {
                if ((GetTickCount() - t0) > (DWORD)secs * 1000) { T("timeout secs=%d hits=%d\n", secs, hits); break; }
                continue;
            }
            if (de.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
                DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
                DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
                if (code == EXCEPTION_BREAKPOINT && (addr == bpA || (bpB && addr == bpB))) {
                    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                    if (th && GetThreadContext(th, &c)) {
                        if (addr == bpA) {
                            DWORD stk[4] = {0};
                            if (read_mem(c.Esp, stk, sizeof stk)) {
                                float p1[8] = {0};
                                DWORD p1a = stk[1], p2 = stk[2], p3 = stk[3];
                                unsigned short mi = 0;
                                read_mem(p1a, p1, sizeof p1);
                                read_mem(p3, &mi, 2);
                                hits++;
                                T("hit %d ENTRY FUN_100192f0 tid=%lu ret=%08x\n",
                                  hits, (unsigned long)de.dwThreadId, stk[0]);
                                T("  param_1=%08x param_2(ctx)=%08x param_3=%08x *param_3=%u\n",
                                  p1a, p2, p3, mi);
                                T("  param_1 floats +00..+1c: %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                                  p1[0], p1[1], p1[2], p1[3], p1[4], p1[5], p1[6], p1[7]);
                                {
                                    float kb[6];
                                    if (read_mem(p2 + 0x64, kb, sizeof kb))
                                        T("  k BEFORE: %.9g %.9g %.9g %.9g %.9g %.9g\n",
                                          kb[0], kb[1], kb[2], kb[3], kb[4], kb[5]);
                                }
                                {
                                    DWORD cnt = 0, tgt = 0, mode = 0;
                                    read_mem(g_base + 0x7ed1c, &cnt, 4);
                                    read_mem(g_base + 0x32ae2c, &tgt, 4);
                                    read_mem(g_base + 0x32ae20, &mode, 4);
                                    T("  counter base+7ed1c=%lu target=%lu mode=%lu\n",
                                      (unsigned long)cnt, (unsigned long)tgt, (unsigned long)mode);
                                }
                                /* one-shot bp at the return address */
                                if (!armedB && stk[0] && stk[0] != bpA) {
                                    BYTE b = 0, cc = 0xCC;
                                    if (read_mem(stk[0], &b, 1) && b != 0xCC &&
                                        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)stk[0], &cc, 1, NULL)) {
                                        bpB = stk[0]; oB = b; armedB = 1;
                                    }
                                }
                            } else T("hit %d ENTRY but stack unreadable @%08x\n", ++hits, c.Esp);
                            WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &oA, 1, NULL);
                            c.Eip = bpA; c.EFlags |= 0x100;
                            SetThreadContext(th, &c);
                            ss_tid = de.dwThreadId; rearm_addr = bpA;
                        } else {
                            float ka[6] = {0};
                            DWORD p2 = 0;
                            DWORD stk2[4];
                            if (read_mem(c.Esp, stk2, sizeof stk2)) {
                                /* at return, esi/edi? use saved ctx: read the k via the ctx captured */
                            }
                            /* ctx is a global: base+0x32b360 */
                            read_mem(g_base + 0x32b360 + 0x64, ka, sizeof ka);
                            T("  RETURN @%08x: k AFTER: %.9g %.9g %.9g %.9g %.9g %.9g\n",
                              bpB, ka[0], ka[1], ka[2], ka[3], ka[4], ka[5]);
                            retarmed++;
                            WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpB, &oB, 1, NULL);
                            c.Eip = bpB; c.EFlags |= 0x100;
                            SetThreadContext(th, &c);
                            ss_tid = de.dwThreadId; rearm_addr = 0; armedB = 0;
                        }
                    }
                    if (th) CloseHandle(th);
                    cont = DBG_CONTINUE;
                } else if (code == EXCEPTION_SINGLE_STEP) {
                    if (de.dwThreadId == ss_tid) {
                        HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                        if (th) {
                            CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                            if (GetThreadContext(th, &c)) { c.EFlags &= ~0x100; SetThreadContext(th, &c); }
                            CloseHandle(th);
                        }
                        if (rearm_addr) {
                            BYTE cc = 0xCC;
                            WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)rearm_addr, &cc, 1, NULL);
                        }
                        ss_tid = 0; rearm_addr = 0;
                    }
                    cont = DBG_CONTINUE;
                } else if (code == EXCEPTION_ACCESS_VIOLATION) {
                    T("AV at %08x\n", addr);
                    cont = DBG_EXCEPTION_NOT_HANDLED;
                } else {
                    cont = DBG_EXCEPTION_NOT_HANDLED;
                }
            } else if (de.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) {
                T("process exit\n");
                ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
                goto out;
            }
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
        }
        /* detach, restoring any breakpoint byte still in place */
        if (armedA) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &oA, 1, NULL);
        if (armedB) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpB, &oB, 1, NULL);
        DebugActiveProcessStop(g_pid);
        T("detached hits=%d returns=%d\n", hits, retarmed);
out:
        finish("dbg15");
        return 0;
    }
    printf("unknown cmd\n");
    return 1;
}
