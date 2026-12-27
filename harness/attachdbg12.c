/* attachdbg2.c - attach to a running Nikon Scan, break on DRAGNKL1 DRAGInit/Begin/Process
 * usage: attachdbg2.exe <pid>
 * log:   c:\drag\initall.log
 *
 * Fixes vs attachdbg.c:
 *  - the thread that hits a breakpoint is opened by id with OpenThread (no stale handle table)
 *  - GetThreadContext/SetThreadContext return values are checked and logged
 *  - registers (esp/ebp/ecx/edx/eax) are logged with the stack
 *  - CREATE_PROCESS_DEBUG_EVENT registers the main thread handle
 */
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

#define RVA_INIT    0x1140
#define RVA_BEGIN   0x1190
#define RVA_PROCESS 0x11d0
#define RVA_CORE    0x136a0

static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_bp_init, g_bp_begin, g_bp_process, g_bp_core, g_bp_ret;
static BYTE   g_o_ret;
static int    g_arm_ret;
static DWORD  g_core_data;
static BYTE   g_o_init, g_o_begin, g_o_process, g_o_core;
static int    g_arm_init, g_arm_begin, g_arm_process, g_arm_core;
static DWORD  g_ss_tid;
static int    g_ss_rearm;
static int    g_hits_init, g_hits_begin, g_hits_process, g_hits_core;
static int    g_dump_hit = 1000000;
static int    g_every = 97;    /* sample one coring hit in this many */
static int    g_sample_on;
static int    g_sample_hit;
static float  g_a4;
static float  samp_in[1734];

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

static void dump_info(DWORD addr) {
    BYTE b[0x11c];
    if (!read_mem(addr, b, sizeof b)) { L("  (info unreadable @%08x)\n", addr); return; }
    for (int i = 0; i < (int)sizeof b; i += 16) {
        L("  %03x:", i);
        for (int j = 0; j < 16 && i + j < (int)sizeof b; j++) L(" %02x", b[i + j]);
        L("\n");
    }
}

static DWORD on_bp(DWORD tid, DWORD addr, int which) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    L("hit %s tid=%lu th=%p GetThreadContext=%d err=%lu\n",
      which == 0 ? "DRAGInit" : which == 1 ? "DRAGBegin" : which == 2 ? "DRAGProcess" : which == 3 ? "CORING" : "CORING_RET",
      (unsigned long)tid, th, got, got ? 0 : GetLastError());
    if (got) {
        DWORD stk[8] = {0};
        L("  eip=%08x esp=%08x ebp=%08x eax=%08x ecx=%08x edx=%08x\n",
          c.Eip, c.Esp, c.Ebp, c.Eax, c.Ecx, c.Edx);
        if (read_mem(c.Esp, stk, sizeof stk)) {
            L("  stk: %08x %08x %08x %08x %08x %08x\n",
              stk[0], stk[1], stk[2], stk[3], stk[4], stk[5]);
            if (which == 0) {
                g_hits_init++;
                L("  DRAGInit args: this=%08x info=%08x a3=%08x a4=%08x ret=%08x (ecx=%08x)\n",
                  stk[1], stk[2], stk[3], stk[4], stk[0], c.Ecx);
                if (stk[2]) { DWORD v=0; dump_info(stk[2]); if (read_mem(stk[2]+0x104, &v, 4)) L("  info+0x104 dword = %08x\n", v); if (read_mem(stk[2]+0x108, &v, 4)) L("  info+0x108 dword = %08x  (residue -> %d)\n", v, 100-(int)v); }
            } else if (which == 1) {
                g_hits_begin++;
                L("  DRAGBegin this=%08x a2=%08x a3=%08x (ecx=%08x)\n", stk[1], stk[2], stk[3], c.Ecx);
            } else if (which == 2) {
                g_hits_process++;
                L("  DRAGProcess this=%08x a2=%08x a3=%08x a4=%08x (ecx=%08x)\n",
                  stk[1], stk[2], stk[3], stk[4], c.Ecx);
            } else if (which == 3) {
                g_hits_core++;
                if (g_every > 0 && (g_hits_core % g_every) == 0) {
                    /* sampled hit: keep the input block, arm the return bp */
                    DWORD a4d = stk[4];
                    memcpy(&g_a4, &a4d, 4);
                    if (read_mem(stk[1], samp_in, sizeof samp_in)) {
                        g_core_data = stk[1];
                        g_sample_hit = g_hits_core;
                        g_bp_ret = stk[0];
                        arm(g_bp_ret, &g_o_ret, &g_arm_ret, "CORING_RET");
                        g_sample_on = 1;
                    }
                }
                if (g_hits_core <= 6 || g_hits_core == g_dump_hit) {
                    float fa[24];
                    L("  CORING a1=%08x a2=%08x a3=%08x a4=%08x a5=%08x\n",
                      stk[1], stk[2], stk[3], stk[4], stk[5]);
                    if (read_mem(stk[1], fa, sizeof fa)) {
                        L("  data:");
                        for (int i = 0; i < 24; i++) L(" %.5g", fa[i]);
                        L("\n");
                    }
                    if (g_hits_core == g_dump_hit) {
                        static float blk[1734];
                        g_core_data = stk[1];
                        if (read_mem(stk[1], blk, sizeof blk)) {
                            FILE *f = fopen("c:\\drag\\core_in11.bin", "wb");
                            if (f) { fwrite(blk, sizeof blk, 1, f); fclose(f); }
                            L("  wrote core_in11.bin (%u bytes), return=%08x\n",
                              (unsigned)sizeof blk, stk[0]);
                            g_bp_ret = stk[0];
                            arm(g_bp_ret, &g_o_ret, &g_arm_ret, "CORING_RET");
                        }
                    }
                }
            } else {
                /* CORING_RET: post-call dump of the same block */
                static float blk[1734];
                if (g_sample_on && read_mem(g_core_data, blk, sizeof blk)) {
                    double si=0, so=0; int n=0; double gmin=9, gmax=0, gsum=0;
                    for (int c = 0; c < 3; c++) {
                        float *bi = samp_in + c*578, *bo = blk + c*578;
                        for (int k = 0; k < 153; k++) {
                            double ai = bi[2*k]*bi[2*k] + bi[2*k+1]*bi[2*k+1];
                            double ao = bo[2*k]*bo[2*k] + bo[2*k+1]*bo[2*k+1];
                            ai = ai > 0 ? sqrt(ai) : 0; ao = ao > 0 ? sqrt(ao) : 0;
                            si += ai; so += ao; n++;
                            if (ai > 1e-7) {
                                double g = ao/ai;
                                gsum += g; if (g < gmin) gmin = g; if (g > gmax) gmax = g;
                            }
                        }
                    }
                    L("S hit=%d a4=%.3g |F|in=%.4g |F|out=%.4g gain=%.3f gmin=%.3f gmax=%.3f n=%d\n",
                      g_sample_hit, g_a4, si/n, so/n, gsum/n, gmin, gmax, n);
                    g_sample_on = 0;
                }
                g_hits_core++;
                BYTE *o = &g_o_ret;
                WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, o, 1, NULL);
                c.Eip = addr;
                SetThreadContext(th, &c);
                g_arm_ret = 0;
                if (th) CloseHandle(th);
                return DBG_CONTINUE;
            }
        } else L("  stack unreadable @%08x\n", c.Esp);

        /* the coring is called once per block (tens of thousands of times):
           after the first few hits disarm it permanently */
        if (which == 3 && g_hits_core > g_dump_hit + 2) {
            BYTE *o = &g_o_core;
            WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, o, 1, NULL);
            c.Eip = addr;
            SetThreadContext(th, &c);
            g_arm_core = 0;
            if (th) CloseHandle(th);
            return DBG_CONTINUE;
        }
        /* restore the original byte, rewind eip, set TF for a single step */
        BYTE *orig = which == 0 ? &g_o_init : which == 1 ? &g_o_begin : which == 2 ? &g_o_process : &g_o_core;
        if (!WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, orig, 1, NULL))
            L("  restore byte failed err=%lu\n", GetLastError());
        c.Eip = addr;
        c.EFlags |= 0x100;
        if (!SetThreadContext(th, &c)) L("  SetThreadContext failed err=%lu\n", GetLastError());
        g_ss_tid = tid; g_ss_rearm = which + 1;
    } else {
        /* could not read context: just continue (bp will re-trigger) */
        BYTE *orig = which == 0 ? &g_o_init : which == 1 ? &g_o_begin : which == 2 ? &g_o_process : &g_o_core;
        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, orig, 1, NULL);
    }
    if (th) CloseHandle(th);
    return DBG_CONTINUE;
}

static int module_loaded(void) {
    HMODULE mods[1024]; DWORD need = 0;
    if (!EnumProcessModules(g_proc, mods, sizeof mods, &need)) return 0;
    for (DWORD i = 0; i < need / sizeof(HMODULE); i++) {
        char nm[MAX_PATH] = {0};
        if (GetModuleFileNameExA(g_proc, mods[i], nm, sizeof nm - 1)) {
            if (strstr(nm, "DRAGNKL1")) {
                g_base = (DWORD)(DWORD_PTR)mods[i];
                L("DRAGNKL1 already loaded base=%08x (%s)\n", g_base, nm);
                g_bp_init = g_base + RVA_INIT; g_bp_begin = g_base + RVA_BEGIN;
                g_bp_process = g_base + RVA_PROCESS;
                arm(g_bp_init, &g_o_init, &g_arm_init, "DRAGInit");
                arm(g_bp_begin, &g_o_begin, &g_arm_begin, "DRAGBegin");
                arm(g_bp_process, &g_o_process, &g_arm_process, "DRAGProcess");
                g_bp_core = g_base + RVA_CORE;
                arm(g_bp_core, &g_o_core, &g_arm_core, "CORING");
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: attachdbg2 <pid>\n"); return 1; }
    DWORD pid = (DWORD)atoi(argv[1]);
    if (argc > 2) g_every = atoi(argv[2]);
    g_log = fopen("c:\\drag\\initall.log", "a");
    L("=== attachdbg2 pid=%lu\n", pid);
    g_proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!g_proc) { L("OpenProcess failed %lu\n", GetLastError()); return 2; }
    if (!DebugActiveProcess(pid)) { L("DebugActiveProcess failed %lu\n", GetLastError()); return 3; }
    DebugSetProcessKillOnExit(FALSE);
    module_loaded();
    for (;;) {
        DEBUG_EVENT de;
        if (!WaitForDebugEvent(&de, INFINITE)) break;
        DWORD cont = DBG_CONTINUE;
        switch (de.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT:
            L("CREATE_PROCESS tid=%lu hThread=%p\n",
              (unsigned long)de.dwThreadId, de.u.CreateProcessInfo.hThread);
            break;
        case LOAD_DLL_DEBUG_EVENT: {
            char nm[260] = {0}; BOOL got = FALSE;
            if (de.u.LoadDll.lpImageName) {
                DWORD_PTR p = 0; SIZE_T rd = 0;
                if (ReadProcessMemory(g_proc, de.u.LoadDll.lpImageName, &p, sizeof(p), &rd) && p) {
                    wchar_t w[260]; SIZE_T rr = 0;
                    if (ReadProcessMemory(g_proc, (LPVOID)p, w, sizeof(w) - 2, &rr)) {
                        wcstombs(nm, w, sizeof nm - 1); got = TRUE;
                    }
                }
            }
            if (got && strstr(nm, "DRAGNKL1")) {
                g_base = (DWORD)(DWORD_PTR)de.u.LoadDll.lpBaseOfDll;
                L("DRAGNKL1 loaded base=%08x\n", g_base);
                g_bp_init = g_base + RVA_INIT; g_bp_begin = g_base + RVA_BEGIN;
                g_bp_process = g_base + RVA_PROCESS;
                arm(g_bp_init, &g_o_init, &g_arm_init, "DRAGInit");
                arm(g_bp_begin, &g_o_begin, &g_arm_begin, "DRAGBegin");
                arm(g_bp_process, &g_o_process, &g_arm_process, "DRAGProcess");
                g_bp_core = g_base + RVA_CORE;
                arm(g_bp_core, &g_o_core, &g_arm_core, "CORING");
            }
            break;
        }
        case EXCEPTION_DEBUG_EVENT: {
            DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
            DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
            if (code == EXCEPTION_BREAKPOINT) {
                if (addr == g_bp_init && g_arm_init)   cont = on_bp(de.dwThreadId, addr, 0);
                else if (addr == g_bp_begin && g_arm_begin)   cont = on_bp(de.dwThreadId, addr, 1);
                else if (addr == g_bp_process && g_arm_process) cont = on_bp(de.dwThreadId, addr, 2);
                else if (addr == g_bp_core && g_arm_core)   cont = on_bp(de.dwThreadId, addr, 3);
                else if (addr == g_bp_ret && g_arm_ret)     cont = on_bp(de.dwThreadId, addr, 4);
                else if (addr == 0 || addr == (DWORD)(DWORD_PTR)-1) { cont = DBG_CONTINUE; }
                else { L("  foreign bp @%08x\n", addr); cont = DBG_CONTINUE; }
            } else if (code == EXCEPTION_SINGLE_STEP) {
                L("  single-step tid=%lu (ss_tid=%lu rearm=%d)\n",
                  (unsigned long)de.dwThreadId, (unsigned long)g_ss_tid, g_ss_rearm);
                if (de.dwThreadId == g_ss_tid) {
                    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                    if (th) {
                        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                        if (GetThreadContext(th, &c)) { c.EFlags &= ~0x100; SetThreadContext(th, &c); }
                        CloseHandle(th);
                    }
                    BYTE cc = 0xCC;
                    if (g_ss_rearm == 1) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp_init, &cc, 1, NULL);
                    else if (g_ss_rearm == 2) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp_begin, &cc, 1, NULL);
                    else if (g_ss_rearm == 3) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp_process, &cc, 1, NULL);
                    else if (g_ss_rearm == 4) WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)g_bp_core, &cc, 1, NULL);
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
            L("process exit code=%lu\n", de.u.ExitProcess.dwExitCode);
            L("hits: init=%d begin=%d process=%d core=%d\n", g_hits_init, g_hits_begin, g_hits_process, g_hits_core);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            goto out;
        default: break;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
out:
    return 0;
}
