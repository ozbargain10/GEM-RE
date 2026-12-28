/* attachdbg13.c - attach to a running Nikon Scan and read the ROC unmix inputs.
 *
 * Breakpoint on DRAGNKL1 FUN_10016830 (base+0x16830), the opcode-0x0b row
 * transform (out = unmix(LUT[in]) with k = ctx[0x64..] * gain).  On the first
 * hit with `first` (arg5, stk[5]) != 0 it reads and logs:
 *   base+0x32ae20  mode word
 *   base+0x32ae44  SetROCAdjustment gain (float)
 *   base+0x7ee30..0x7ee4c  the six scaled k and the three normalisers
 *   ctx+0x64..0x78  the six coefficients as FUN_100192f0 left them
 *   ctx+0x7c..0x94, ctx+4, ctx+8
 *   ctx+0x2950..    the per-channel min/max ramp (6 floats)
 *   ctx+0x2940/44/48 -> 3 x 65536 float VST LUT     -> c:\drag\live_vstlut.bin
 *   ctx+0x659c/a0/a4 -> 3 x 65536 float level LUT   -> c:\drag\live_levellut.bin
 *   ctx[0..0x200]                                   -> c:\drag\live_ctx.bin
 * then keeps logging hit index / first for a while and detaches.
 *
 * usage: attachdbg13.exe [pid] [maxhits]
 * log:   c:\drag\xform13.log (append)
 */
#include <windows.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define RVA_XFORM 0x16830
#define MAXHITS 400

static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_bp;
static BYTE   g_o_bp;
static int    g_arm;
static DWORD  g_ss_tid;
static int    g_ss_rearm;
static int    g_hits, g_first_hits, g_dumped;
static int    g_maxhits = 120;
static DWORD  g_pid;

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

static void dump_ctx(DWORD ctx) {
    float f[0x40];
    if (!read_mem(ctx, f, sizeof f)) { L("  ctx unreadable @%08x\n", ctx); return; }
    L("  ctx=%08x  +4=%d +8=%d\n", ctx, *(int *)(f + 1), *(int *)(f + 2));
    L("  ctx+0x64..0x78:");
    for (int i = 0; i < 6; i++) L(" %.9g", f[(0x64 + 4 * i) / 4]);
    L("\n");
    L("  ctx+0x7c..0x94:");
    for (int i = 0; i < 7; i++) L(" %.9g", f[(0x7c + 4 * i) / 4]);
    L("\n");
    L("  ctx+0x40..0x60:");
    for (int i = 0; i < 9; i++) L(" %.9g", f[(0x40 + 4 * i) / 4]);
    L("\n");

    float ramp[8];
    if (read_mem(ctx + 0x2950, ramp, sizeof ramp)) {
        L("  ctx+0x2950 ramp (min/max per ch):");
        for (int i = 0; i < 6; i++) L(" %.9g", ramp[i]);
        L("\n");
    } else L("  ctx+0x2950 unreadable\n");

    DWORD p[3];
    if (read_mem(ctx + 0x2940, p, sizeof p)) {
        L("  VST LUT ptrs %08x %08x %08x\n", p[0], p[1], p[2]);
        FILE *g = fopen("c:\\drag\\live_vstlut.bin", "wb");
        if (g) {
            static float lut[65536];
            for (int c = 0; c < 3; c++) {
                if (p[c] && read_mem(p[c], lut, sizeof lut)) fwrite(lut, sizeof lut, 1, g);
                else L("  VST LUT ch%d unreadable\n", c);
            }
            fclose(g);
            L("  wrote c:\\drag\\live_vstlut.bin\n");
        }
    } else L("  ctx+0x2940 unreadable\n");

    if (read_mem(ctx + 0x659c, p, sizeof p)) {
        L("  level LUT ptrs %08x %08x %08x\n", p[0], p[1], p[2]);
        FILE *g = fopen("c:\\drag\\live_levellut.bin", "wb");
        if (g) {
            static float lut[65536];
            for (int c = 0; c < 3; c++) {
                if (p[c] && read_mem(p[c], lut, sizeof lut)) fwrite(lut, sizeof lut, 1, g);
                else { L("  level LUT ch%d unreadable\n", c); memset(lut, 0, sizeof lut); fwrite(lut, sizeof lut, 1, g); }
            }
            fclose(g);
            L("  wrote c:\\drag\\live_levellut.bin\n");
        }
    } else L("  ctx+0x659c unreadable\n");

    static unsigned char raw[0x200];
    if (read_mem(ctx, raw, sizeof raw)) {
        FILE *g = fopen("c:\\drag\\live_ctx.bin", "wb");
        if (g) { fwrite(raw, 1, sizeof raw, g); fclose(g); L("  wrote c:\\drag\\live_ctx.bin\n"); }
    }
}

static DWORD on_bp(DWORD tid, DWORD addr) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    g_hits++;
    if (!got) {
        L("hit %d tid=%lu GetThreadContext failed err=%lu\n", g_hits, (unsigned long)tid, GetLastError());
        if (th) CloseHandle(th);
        return DBG_CONTINUE;
    }
    DWORD stk[8] = {0};
    BOOL sok = read_mem(c.Esp, stk, sizeof stk);
    if (g_hits <= 3 || (sok && stk[5] != 0 && g_first_hits < 3)) {
        L("hit %d tid=%lu eip=%08x esp=%08x\n", g_hits, (unsigned long)tid, c.Eip, c.Esp);
        if (sok) {
            L("  stk: ret=%08x a1=%08x a2=%08x a3=%08x a4=%08x a5=%08x\n",
              stk[0], stk[1], stk[2], stk[3], stk[4], stk[5]);
            L("  first=%u\n", stk[5]);
        } else L("  stack unreadable @%08x\n", c.Esp);
    }
    if (sok && stk[5] != 0) {
        g_first_hits++;
        DWORD mode = 0; float gain = 0, sc[9];
        L("--- first!=0 hit %d: args a1=%08x a2=%08x ctx=%08x modeblock=%08x\n",
          g_hits, stk[1], stk[2], stk[3], stk[4]);
        if (read_mem(g_base + 0x32ae20, &mode, 4)) L("  mode word @base+32ae20 = %u (0x%x)\n", mode, mode);
        if (read_mem(g_base + 0x32ae44, &gain, 4)) L("  gain @base+32ae44 = %.9g\n", gain);
        if (read_mem(g_base + 0x7ee30, sc, sizeof sc)) {
            L("  scaled k (base+7ee30..7ee44):");
            for (int i = 0; i < 6; i++) L(" %.9g", sc[i]);
            L("\n  normalisers (7ee48 R, 7ee0c G, 7ee4c B): %d %.9g %.9g %.9g\n", 0, sc[6], sc[7], sc[8]);
        }
        dump_ctx(stk[3]);
        g_dumped = 1;
    }
    /* did we want to stop? */
    if (g_hits >= g_maxhits && g_dumped) {
        /* disarm and detach */
        if (th) CloseHandle(th);
        L("done: hits=%d first_hits=%d dumped=%d -- detaching\n", g_hits, g_first_hits, g_dumped);
        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &g_o_bp, 1, NULL);
        /* fix eip so the restored instruction runs */
        { HANDLE t2 = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
          if (t2) { CONTEXT c2; memset(&c2, 0, sizeof c2); c2.ContextFlags = CONTEXT_FULL;
                    if (GetThreadContext(t2, &c2)) { c2.Eip = addr; SetThreadContext(t2, &c2); }
                    CloseHandle(t2); } }
        g_arm = 0;
        DebugActiveProcessStop(g_pid);
        L("detached\n");
        fclose(g_log); g_log = NULL;
        ExitProcess(0);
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
    g_log = fopen("c:\\drag\\xform13.log", "a");
    L("=== attachdbg13 %s\n", "");
    if (argc > 1) g_pid = (DWORD)atoi(argv[1]);
    if (argc > 2) g_maxhits = atoi(argv[2]);
    if (!g_pid) {
        if (!find_pid_base(&g_pid, &g_base)) { L("no process with DRAGNKL1 found\n"); return 1; }
    }
    L("pid=%lu base=%08x maxhits=%d\n", (unsigned long)g_pid, g_base, g_maxhits);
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
    g_bp = g_base + RVA_XFORM;
    arm(g_bp, &g_o_bp, &g_arm, "XFORM");

    for (;;) {
        DEBUG_EVENT de;
        if (!WaitForDebugEvent(&de, INFINITE)) break;
        DWORD cont = DBG_CONTINUE;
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
out:
    L("debug loop ended hits=%d first_hits=%d dumped=%d\n", g_hits, g_first_hits, g_dumped);
    return 0;
}
