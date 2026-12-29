/* attachdbg16.c - breakpoint on one DRAGNKL1 export and log its arguments.
 *
 *   attachdbg16.exe bp <rva-hex> <tag> <secs>
 *
 * Each hit records: hit number, thread, return address, and the first three
 * stack arguments as raw bits and as float.  Used for SetROCAdjustment
 * (rva 0xdaf0) to see whether the host calls it and with what gain.
 * POSTs the text to 10.0.2.2:8123 as dbg16_<tag>.txt, then writes the file.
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

static HANDLE g_proc;
static DWORD  g_base, g_pid;
static char   g_txt[32768];
static int    g_txtlen;
static char   g_tag[64] = "x";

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
    for (int i = 0; i < 6; i++) if (post_http(name, data, len) == 0) return 0;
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
                if (GetModuleFileNameExA(h, mods[i], nm, sizeof nm - 1) && strstr(nm, "DRAGNKL1")) {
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
static void finish(const char *prefix) {
    char name[128], path[256];
    FILE *f;
    _snprintf(name, sizeof name - 1, "%s_%s.txt", prefix, g_tag);
    post_retry(name, g_txt, (unsigned)g_txtlen);
    _snprintf(path, sizeof path - 1, "c:\\drag\\%s", name);
    f = fopen(path, "wb");
    if (f) { fwrite(g_txt, 1, g_txtlen, f); fclose(f); }
    for (int i = 0; i < g_txtlen; i++) putchar(g_txt[i]);
    fflush(stdout);
}

int main(int argc, char **argv) {
    DWORD rva, bpA;
    BYTE oA = 0, cc = 0xCC;
    int armedA = 1, secs, hits = 0;
    DWORD t0, ss_tid = 0, rearm_addr = 0;
    if (argc < 5 || strcmp(argv[1], "bp") != 0) {
        printf("usage: attachdbg16.exe bp <rva-hex> <tag> <secs>\n");
        return 1;
    }
    rva = (DWORD)strtoul(argv[2], NULL, 16);
    strncpy(g_tag, argv[3], sizeof g_tag - 1);
    secs = atoi(argv[4]);
    if (!find_pid_base(&g_pid, &g_base)) { printf("no process with DRAGNKL1\n"); return 1; }
    g_proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, g_pid);
    if (!g_proc) { printf("OpenProcess failed %lu\n", GetLastError()); return 2; }
    bpA = g_base + rva;
    if (!read_mem(bpA, &oA, 1)) { printf("cannot read %08x\n", bpA); return 3; }
    if (oA == 0xCC) { printf("bpA already CC\n"); return 3; }
    if (!WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &cc, 1, NULL)) {
        printf("write failed %lu\n", GetLastError()); return 3;
    }
    if (!DebugActiveProcess(g_pid)) { printf("DebugActiveProcess failed %lu\n", GetLastError()); return 4; }
    DebugSetProcessKillOnExit(FALSE);
    T("attachdbg16 bp tag=%s pid=%lu base=%08x bp=%08x rva=%x (orig %02x) secs=%d\n",
      g_tag, (unsigned long)g_pid, g_base, bpA, rva, oA, secs);
    t0 = GetTickCount();
    for (;;) {
        DEBUG_EVENT de;
        DWORD cont = DBG_CONTINUE;
        if (!WaitForDebugEvent(&de, 500)) {
            if ((GetTickCount() - t0) > (DWORD)secs * 1000) { T("timeout secs=%d hits=%d\n", secs, hits); break; }
            continue;
        }
        if (de.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
            DWORD code = de.u.Exception.ExceptionRecord.ExceptionCode;
            DWORD addr = (DWORD)(DWORD_PTR)de.u.Exception.ExceptionRecord.ExceptionAddress;
            if (code == EXCEPTION_BREAKPOINT && addr == bpA && armedA) {
                HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
                CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_FULL;
                if (th && GetThreadContext(th, &c)) {
                    DWORD stk[4] = {0};
                    if (read_mem(c.Esp, stk, sizeof stk)) {
                        float a1, a2, a3;
                        memcpy(&a1, &stk[1], 4); memcpy(&a2, &stk[2], 4); memcpy(&a3, &stk[3], 4);
                        hits++;
                        T("hit %d t=%lu ms tid=%lu ret=%08x a1=%08x(%.9g) a2=%08x(%.9g) a3=%08x(%.9g)\n",
                          hits, (unsigned long)(GetTickCount() - t0), (unsigned long)de.dwThreadId,
                          stk[0], stk[1], a1, stk[2], a2, stk[3], a3);
                    }
                    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &oA, 1, NULL);
                    c.Eip = bpA; c.EFlags |= 0x100;
                    SetThreadContext(th, &c);
                    ss_tid = de.dwThreadId; rearm_addr = bpA;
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
                        BYTE c2 = 0xCC;
                        WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)rearm_addr, &c2, 1, NULL);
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

            finish("dbg16");
            return 0;
        }
        ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    }
    WriteProcessMemory(g_proc, (LPVOID)(ULONG_PTR)bpA, &oA, 1, NULL);
    DebugActiveProcessStop(g_pid);
    T("detached hits=%d\n", hits);
    finish("dbg16");
    return 0;
}
