/* attachdbg5.c - attach to running Nikon Scan; breakpoints on DRAGNKL1 exports and on the
 * five host callbacks the DLL calls; dump the memory the callback arguments point at.
 *
 * usage: attachdbg5.exe <pid>
 * logs : c:\drag\dbg6.log
 * dumps: c:\drag\d_<tag>.bin
 */
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static BOOL read_mem(DWORD addr, void *buf, size_t n);

struct bpd { DWORD rva; DWORD addr; BYTE orig; int armed; int hits; const char *nm; };
static struct bpd BP[] = {
    {0x1140, 0, 0, 0, 0, "DRAGInit"},
    {0x1190, 0, 0, 0, 0, "DRAGBegin"},
    {0x11d0, 0, 0, 0, 0, "DRAGProcess"},
    {0x1200, 0, 0, 0, 0, "DRAGComplete"},
    {0x25c0, 0, 0, 0, 0, "CB_alloc_7c"},
    {0x25c3, 0, 0, 0, 0, "CB_alloc_7c_ret"},
    {0x2619, 0, 0, 0, 0, "CB_read_74"},
    {0x261c, 0, 0, 0, 0, "CB_read_74_ret"},
    {0x33ad, 0, 0, 0, 0, "CB_78_call1"},
    {0x33b0, 0, 0, 0, 0, "CB_78_call1_ret"},
    {0x3e29, 0, 0, 0, 0, "CB_78_call2"},
    {0x3e2c, 0, 0, 0, 0, "CB_78_call2_ret"},
};
#define NBP ((int)(sizeof BP / sizeof BP[0]))

#define DUMP_BYTES 0x20000   /* 128 KiB per pointer */

static FILE *g_log;
static HANDLE g_proc;
static DWORD  g_base;
static DWORD  g_ss_tid;
static int    g_ss_idx = -1;
static DWORD  s_a1, s_a2, s_a3;      /* saved args of the last callback call */
static int    g_dumpn;

static void L(const char *fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fflush(g_log);
}

static BOOL read_mem(DWORD addr, void *buf, size_t n) {
    SIZE_T got = 0;
    if (!addr) return FALSE;
    return ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)addr, buf, n, &got) && got == n;
}

static void dumpmem(const char *tag, DWORD ptr) {
    static BYTE b[65536];
    char path[128];
    if (!ptr) return;
    snprintf(path, sizeof path, "c:\\drag\\d_%s.bin", tag);
    FILE *f = fopen(path, "ab");
    if (!f) return;
    DWORD rem = DUMP_BYTES, off = 0, ok = 0;
    while (rem) {
        DWORD chunk = rem > sizeof b ? sizeof b : rem;
        if (!read_mem(ptr + off, b, chunk)) break;
        fwrite(b, 1, chunk, f);
        off += chunk; rem -= chunk; ok += chunk;
    }
    fclose(f);
    L("  dumped %s @%08x %lu bytes\n", tag, ptr, (unsigned long)ok);
    g_dumpn++;
}

static int find_bp(DWORD addr) {
    for (int i = 0; i < NBP; i++) if (BP[i].addr == addr) return i;
    return -1;
}

static void arm_idx(int i) {
    BYTE cur = 0;
    if (!ReadProcessMemory(g_proc, (LPVOID)(ULONG_PTR)BP[i].addr, &cur, 1, NULL)) return;
    BP[i].orig = cur;
    BYTE cc = 0xCC;
    if (WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)BP[i].addr, &cc, 1, NULL))
        BP[i].armed = 1;
}

static void arm_all(void) {
    for (int i = 0; i < NBP; i++) {
        BP[i].addr = g_base + BP[i].rva;
        arm_idx(i);
        L("  bp armed: %s @%08x\n", BP[i].nm, BP[i].addr);
    }
}

static DWORD on_bp(DWORD tid, int idx) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, tid);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
    BOOL got = th ? GetThreadContext(th, &c) : FALSE;
    DWORD addr = BP[idx].addr;
    BP[idx].hits++;
    if (got) {
        DWORD stk[8] = {0};
        read_mem(c.Esp, stk, sizeof stk);
        int n = BP[idx].hits;
        const char *nm = BP[idx].nm;

        if (!strcmp(nm, "CB_read_74") || !strcmp(nm, "CB_78_call1") || !strcmp(nm, "CB_78_call2")) {
            s_a1 = stk[1]; s_a2 = stk[2]; s_a3 = stk[3];
            L("  %s n=%d args %08x %08x %08x %08x\n", nm, n, stk[1], stk[2], stk[3], stk[4]);
        } else if (!strcmp(nm, "CB_read_74_ret")) {
            dumpmem("cb74a", s_a1); dumpmem("cb74b", s_a2);
        } else if (!strcmp(nm, "CB_78_call1_ret")) {
            dumpmem("cb78_1a", s_a1); dumpmem("cb78_1b", s_a2);
        } else if (!strcmp(nm, "CB_78_call2_ret")) {
            dumpmem("cb78_2a", s_a1); dumpmem("cb78_2b", s_a2);
        } else if (!strcmp(nm, "CB_alloc_7c") || !strcmp(nm, "CB_alloc_7c_ret")) {
            if (n <= 6) L("  %s n=%d args %08x %08x %08x\n", nm, n, stk[1], stk[2], stk[3]);
        } else if (!strcmp(nm, "DRAGProcess")) {
            if (n <= 8) L("  PROCESS n=%d this=%08x a2=%08x a3=%08x a4=%08x\n", n, stk[1], stk[2], stk[3], stk[4]);
        } else {
            if (n <= 8) L("  %s n=%d this=%08x a2=%08x a3=%08x a4=%08x\n", nm, n, stk[1], stk[2], stk[3], stk[4]);
        }

        /* restore and single-step */
        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &BP[idx].orig, 1, NULL);
        c.Eip = addr;
        c.EFlags |= 0x100;
        if (!SetThreadContext(th, &c)) L("  SetThreadContext failed err=%lu\n", GetLastError());
        g_ss_tid = tid; g_ss_idx = idx;
    } else {
        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)addr, &BP[idx].orig, 1, NULL);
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
                arm_all();
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { printf("usage: attachdbg5 <pid>\n"); return 1; }
    DWORD pid = (DWORD)atoi(argv[1]);
    g_log = fopen("c:\\drag\\dbg6.log", "a");
    L("=== attachdbg5 pid=%lu\n", pid);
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
        case EXCEPTION_DEBUG_EVENT: {
            DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
            DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
            if (code == EXCEPTION_BREAKPOINT) {
                int idx = find_bp(addr);
                if (idx >= 0 && BP[idx].armed) cont = on_bp(de.dwThreadId, idx);
                else { L("  foreign bp @%08x\n", addr); cont = DBG_CONTINUE; }
            } else if (code == EXCEPTION_SINGLE_STEP) {
                if (g_ss_idx >= 0 && de.dwThreadId == g_ss_tid) {
                    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                    if (th) {
                        CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                        if (GetThreadContext(th, &c)) { c.EFlags &= ~0x100; SetThreadContext(th, &c); }
                        CloseHandle(th);
                    }
                    BYTE cc = 0xCC;
                    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)BP[g_ss_idx].addr, &cc, 1, NULL);
                    g_ss_idx = -1;
                }
                cont = DBG_CONTINUE;
            } else if (code == EXCEPTION_ACCESS_VIOLATION) {
                L("AV at %08x\n", addr);
                cont = DBG_EXCEPTION_NOT_HANDLED;
            } else {
                L("exception %08lx at %08x\n", (unsigned long)code, addr);
                cont = DBG_EXCEPTION_NOT_HANDLED;
            }
            break;
        }
        case EXIT_PROCESS_DEBUG_EVENT:
            L("process exit code=%lu\n", de.u.ExitProcess.dwExitCode);
            for (int i = 0; i < NBP; i++) L("hits %s = %d\n", BP[i].nm, BP[i].hits);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            goto out;
        default: break;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
out:
    L("dumps=%d\n", g_dumpn);
    if (g_log) fclose(g_log);
    return 0;
}
