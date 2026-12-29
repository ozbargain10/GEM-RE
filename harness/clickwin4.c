/* clickwin.c - find a child window of the Nikon Scan main frame whose text
 * matches the given string, print its screen rect, and left-click its centre.
 * usage: clickwin.exe Preview      (also: clickwin.exe list)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void dump_menu(HMENU m, int depth) {
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n; i++) {
        char s[256] = {0};
        UINT id = GetMenuItemID(m, i);
        GetMenuStringA(m, i, s, sizeof s - 1, MF_BYPOSITION);
        printf("%*s[%u] id=%u %s\n", depth * 2, "", i, id, s);
        HMENU sub = GetSubMenu(m, i);
        if (sub) dump_menu(sub, depth + 1);
    }
}
static BOOL CALLBACK cb_frame(HWND h, LPARAM lp) {
    char cls[128] = {0};
    GetClassNameA(h, cls, sizeof cls - 1);
    if (strcmp(cls, "NikonScan4") == 0) { *(HWND *)lp = h; return FALSE; }
    return TRUE;
}

static int g_found = 0;
static const char *g_want;

static int g_send = 0;
static int g_btn = 0;
static int g_press = 0;
static int g_chk = 0;
static int g_clickc = 0;
static BOOL CALLBACK cb(HWND h, LPARAM lp) {
    char t[256] = {0};
    GetWindowTextA(h, t, sizeof t - 1);
    if (g_want && _stricmp(t, g_want) == 0) {
        if (g_clickc) {
            RECT r; GetWindowRect(h, &r);
            int lx = 10, ly = (r.bottom - r.top) / 2;
            LPARAM lp = MAKELPARAM(lx, ly);
            LRESULT before = SendMessageA(h, BM_GETCHECK, 0, 0);
            SendMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, lp);
            Sleep(80);
            SendMessageA(h, WM_LBUTTONUP, 0, lp);
            Sleep(300);
            printf("clickc %p '%s' rect=[%ld,%ld-%ld,%ld] at(%d,%d) check %ld -> %ld vis=%d parvis=%d\n",
                   h, t, r.left, r.top, r.right, r.bottom, lx, ly,
                   (long)before, (long)SendMessageA(h, BM_GETCHECK, 0, 0),
                   IsWindowVisible(h), GetParent(h) ? IsWindowVisible(GetParent(h)) : 0);
            g_found = 1;
            return FALSE;
        }
        if (g_chk) {
            RECT r; GetWindowRect(h, &r);
            HWND par = GetParent(h); char pcls[128] = {0};
            if (par) GetClassNameA(par, pcls, sizeof pcls - 1);
            printf("chk %p '%s' check=%ld vis=%d par=%p %s parvis=%d rect=[%ld,%ld-%ld,%ld]\n",
                   h, t, (long)SendMessageA(h, BM_GETCHECK, 0, 0), IsWindowVisible(h),
                   par, pcls, par ? IsWindowVisible(par) : 0,
                   r.left, r.top, r.right, r.bottom);
            g_found = 1;
            return FALSE;
        }
        if (g_press) {
            HWND par = GetParent(h);
            RECT r;
            char pcls[128] = {0};
            GetClassNameA(par, pcls, sizeof pcls - 1);
            printf("found %p parent %p %s\n", h, par, pcls);
            printf("check before=%ld vis=%d\n", (long)SendMessageA(h, BM_GETCHECK, 0, 0), IsWindowVisible(h));
            ShowWindow(par, SW_SHOW);
            Sleep(500);
            printf("after show: vis(h)=%d vis(par)=%d\n", IsWindowVisible(h), IsWindowVisible(par));
            GetWindowRect(h, &r);
            {
                int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
                SetForegroundWindow(par);
                Sleep(200);
                SetCursorPos(cx, cy); Sleep(200);
                mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0); Sleep(120);
                mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
                Sleep(400);
                printf("clicked %d,%d check after=%ld\n", cx, cy,
                       (long)SendMessageA(h, BM_GETCHECK, 0, 0));
            }
            g_found = 1;
            return FALSE;
        }
        if (g_btn) {
            HWND b = GetWindow(h, GW_HWNDNEXT);
            char bcls[128] = {0}, bt[128] = {0};
            if (b) { GetClassNameA(b, bcls, sizeof bcls - 1); GetWindowTextA(b, bt, sizeof bt - 1); }
            printf("static %p next %p cls=%s text='%s'\n", h, b, bcls, bt);
            if (b && strcmp(bcls, "Button") == 0) {
                LRESULT r = SendMessageA(b, BM_CLICK, 0, 0);
                printf("BM_CLICK -> %ld\n", (long)r);
                g_found = 1;
                return FALSE;
            }
        }
        if (g_send) {
            RECT r; HWND par = GetParent(h);
            char pcls[128] = {0}, tcls[128] = {0};
            GetClassNameA(h, tcls, sizeof tcls - 1);
            if (par) GetClassNameA(par, pcls, sizeof pcls - 1);
            GetWindowRect(h, &r);
            printf("send to %p cls=%s style=%08lx parent=%p %s\n",
                   h, tcls, (unsigned long)GetWindowLongA(h, GWL_STYLE), par, pcls);
            {
                POINT p;
                p.x = (r.right - r.left) / 2; p.y = (r.bottom - r.top) / 2;
                if (par) {
                    POINT sp;
                    sp.x = r.left + p.x; sp.y = r.top + p.y;
                    ScreenToClient(par, &sp);
                    p = sp;
                }
                {
                    LPARAM m = MAKELPARAM(p.x, p.y);
                    LRESULT a = SendMessageA(par, WM_LBUTTONDOWN, MK_LBUTTON, m);
                    Sleep(80);
                    LRESULT b = SendMessageA(par, WM_LBUTTONUP, 0, m);
                    printf("sent to parent %p at %ld,%ld -> %ld %ld\n", par, p.x, p.y, (long)a, (long)b);
                }
            }
            g_found = 1;
            return FALSE;
        }
        RECT r;
        if (GetWindowRect(h, &r)) {
            int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
            char cls[128] = {0};
            GetClassNameA(h, cls, sizeof cls - 1);
            printf("hwnd=%p class=%s rect=%ld,%ld-%ld,%ld centre=%d,%d\n",
                   h, cls, r.left, r.top, r.right, r.bottom, cx, cy);
            g_found = 1;
            if (lp) {
                HWND fg;
                SetForegroundWindow(GetParent(h));
                BringWindowToTop(GetParent(h));
                Sleep(300);
                fg = GetForegroundWindow();
                {
                    char fcls[128] = {0}, ft[128] = {0};
                    GetClassNameA(fg, fcls, sizeof fcls - 1);
                    GetWindowTextA(fg, ft, sizeof ft - 1);
                    printf("foreground now %p %s | %s\n", fg, fcls, ft);
                }
                SetCursorPos(cx, cy);
                Sleep(150);
                mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
                Sleep(120);
                mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
                printf("clicked %d,%d\n", cx, cy);
            }
        }
    }
    return TRUE;
}
static BOOL CALLBACK cb_list(HWND h, LPARAM lp) {
    char t[256] = {0}, cls[128] = {0};
    GetWindowTextA(h, t, sizeof t - 1);
    GetClassNameA(h, cls, sizeof cls - 1);
    printf("%p %s | %s | vis=%d\n", h, cls, t, IsWindowVisible(h));
    return TRUE;
}

static BOOL CALLBACK cb_deep(HWND h, LPARAM lp) {
    char t[256] = {0}, cls[128] = {0};
    GetWindowTextA(h, t, sizeof t - 1);
    GetClassNameA(h, cls, sizeof cls - 1);
    {
        RECT r; char rr[64] = "";
        if (GetWindowRect(h, &r)) sprintf(rr, "[%ld,%ld-%ld,%ld]", r.left, r.top, r.right, r.bottom);
        printf("  %p %s | %s | en=%d vis=%d %s\n", h, cls, t, IsWindowEnabled(h), IsWindowVisible(h), rr);
    }
    EnumChildWindows(h, cb_deep, lp);
    return TRUE;
}

static BOOL CALLBACK cb(HWND h, LPARAM lp);
static BOOL CALLBACK cb_top_click(HWND h, LPARAM lp) {
    EnumChildWindows(h, cb, lp);
    return !g_found;
}

static int g_tmax = -1, g_tpos = 0;
static BOOL CALLBACK cb_tb(HWND h, LPARAM lp) {
    char cls[128] = {0};
    GetClassNameA(h, cls, sizeof cls - 1);
    if (g_tmax >= 0 && strcmp(cls, "msctls_trackbar32") == 0) {
        long mx = (long)SendMessageA(h, 0x0402, 0, 0);
        if (mx == g_tmax) {
            HWND par = GetParent(h);
            printf("tset trackbar %p max=%ld oldpos=%ld -> %d\n", h, mx,
                   (long)SendMessageA(h, 0x0400, 0, 0), g_tpos);
            SendMessageA(h, 0x0405, 1, g_tpos);
            SendMessageA(par, WM_HSCROLL, (WPARAM)((4 << 16) | (g_tpos & 0xFFFF)), (LPARAM)h);
            printf("  after: pos=%ld\n", (long)SendMessageA(h, 0x0400, 0, 0));
        }
    }
    return TRUE;
}
static BOOL CALLBACK cb_tb_old(HWND h, LPARAM lp) {
    char cls[128] = {0};
    GetClassNameA(h, cls, sizeof cls - 1);
    if (strcmp(cls, "msctls_trackbar32") == 0) {
        RECT r;
        GetWindowRect(h, &r);
        printf("trackbar %p [%ld,%ld-%ld,%ld] pos=%ld min=%ld max=%ld en=%d\n",
               h, r.left, r.top, r.right, r.bottom,
               (long)SendMessageA(h, 0x0400, 0, 0),
               (long)SendMessageA(h, 0x0401, 0, 0),
               (long)SendMessageA(h, 0x0402, 0, 0),
               IsWindowEnabled(h));
    }
    return TRUE;
}
static BOOL CALLBACK cb_top_tb(HWND h, LPARAM lp) {
    EnumChildWindows(h, cb_tb, lp);
    return TRUE;
}

static BOOL CALLBACK cb_top(HWND h, LPARAM lp) {
    char t[256] = {0}, cls[128] = {0};
    RECT r;
    GetWindowTextA(h, t, sizeof t - 1);
    GetClassNameA(h, cls, sizeof cls - 1);
    GetWindowRect(h, &r);
    printf("TOP %p %s | %s | vis=%d [%ld,%ld-%ld,%ld]\n", h, cls, t, IsWindowVisible(h),
           r.left, r.top, r.right, r.bottom);
    EnumChildWindows(h, cb_deep, lp);
    return TRUE;
}

int main(int argc, char **argv) {
    HWND top;
    if (argc < 2) { printf("usage: clickwin.exe <text|list>\n"); return 1; }
    top = FindWindowA("NikonScan4", NULL);
    if (!top) {
        printf("NikonScan4 window not found\n");
        return 2;
    }
    printf("top=%p\n", top);
    if (strcmp(argv[1], "list") == 0) {
        EnumChildWindows(top, cb_list, 0);
        return 0;
    }
    if (strcmp(argv[1], "all") == 0) {
        EnumWindows(cb_top, 0);
        return 0;
    }
    if (strcmp(argv[1], "menu") == 0) {
        HMENU m = GetMenu(top);
        if (!m) { printf("no menu on %p\n", top); return 4; }
        dump_menu(m, 0);
        return 0;
    }
    if (strcmp(argv[1], "cmd") == 0 && argc > 2) {
        UINT id = (UINT)atoi(argv[2]);
        printf("PostMessage WM_COMMAND %u -> %d\n", id,
               (int)PostMessageA(top, WM_COMMAND, MAKEWPARAM(id, 0), 0));
        return 0;
    }
    if (strcmp(argv[1], "mc") == 0 && argc > 3) {
        int x = atoi(argv[2]), y = atoi(argv[3]);
        HWND fg = GetForegroundWindow();
        char fcls[128] = {0}, ft[128] = {0};
        GetClassNameA(fg, fcls, sizeof fcls - 1); GetWindowTextA(fg, ft, sizeof ft - 1);
        printf("mc fg=%p %s | %s\n", fg, fcls, ft);
        SetCursorPos(x, y); Sleep(200);
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0); Sleep(120);
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        printf("clicked %d,%d\n", x, y);
        return 0;
    }
    if (strcmp(argv[1], "fc") == 0 && argc > 3) {
        int x = atoi(argv[2]), y = atoi(argv[3]);
        HWND fg;
        char fcls[128] = {0}, ft[128] = {0};
        SetForegroundWindow(top); BringWindowToTop(top); Sleep(500);
        fg = GetForegroundWindow();
        GetClassNameA(fg, fcls, sizeof fcls - 1); GetWindowTextA(fg, ft, sizeof ft - 1);
        printf("fc fg=%p %s | %s\n", fg, fcls, ft);
        SetCursorPos(x, y); Sleep(250);
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0); Sleep(120);
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        printf("clicked %d,%d\n", x, y);
        return 0;
    }
    if (strcmp(argv[1], "tb") == 0) {
        EnumWindows(cb_top_tb, 0);
        return 0;
    }
    if (strcmp(argv[1], "tset") == 0 && argc > 3) {
        g_tmax = atoi(argv[2]); g_tpos = atoi(argv[3]);
        EnumWindows(cb_top_tb, 0);
        return 0;
    }
    if (strcmp(argv[1], "ping") == 0) {
        DWORD_PTR r = 0;
        LRESULT ok = SendMessageTimeoutA(top, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &r);
        printf("frame ping ok=%ld err=%lu\n", (long)ok, (unsigned long)GetLastError());
        {
            HWND doc = FindWindowA(NULL, "Nikon SUPER COOLSCAN 4000 ED 1.10 @ IEEE1394");
            if (doc) {
                LRESULT ok2 = SendMessageTimeoutA(doc, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &r);
                printf("doc %p ping ok=%ld err=%lu\n", doc, (long)ok2, (unsigned long)GetLastError());
            }
        }
        return 0;
    }
    if (strcmp(argv[1], "top") == 0) {
        printf("top=%p\n", top);
        return 0;
    }
    if (strcmp(argv[1], "send") == 0 && argc > 2) {
        g_send = 1;
        g_want = argv[2];
    } else if (strcmp(argv[1], "btn") == 0 && argc > 2) {
        g_btn = 1;
        g_want = argv[2];
    } else if (strcmp(argv[1], "press") == 0 && argc > 2) {
        g_press = 1;
        g_want = argv[2];
    } else if (strcmp(argv[1], "chk") == 0 && argc > 2) {
        g_chk = 1;
        g_want = argv[2];
    } else if (strcmp(argv[1], "clickc") == 0 && argc > 2) {
        g_clickc = 1;
        g_want = argv[2];
    } else {
        g_want = argv[1];
    }
    EnumChildWindows(top, cb, 1);
    if (!g_found) {
        EnumWindows(cb_top_click, 1);
    }
    if (!g_found) { printf("no window with text '%s'\n", g_want); return 3; }
    return 0;
}
