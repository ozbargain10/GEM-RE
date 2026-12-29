/* dlgok.c - list visible dialogs and click the OK ("queding", GBK C8B7 B6A8) button.
 * usage: dlgok.exe list | dlgok.exe ok
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int g_ok = 0;

static BOOL CALLBACK cb_child(HWND h, LPARAM lp)
{
    char cls[64] = {0}, txt[128] = {0};
    GetClassNameA(h, cls, sizeof cls - 1);
    GetWindowTextA(h, txt, sizeof txt - 1);
    if (strcmp(cls, "Button") == 0) {
        printf("    btn %p '", h);
        for (unsigned char *p = (unsigned char *)txt; *p; p++) {
            if (*p < 32 || *p >= 127) printf("\\x%02x", *p); else putchar(*p);
        }
        printf("'\n");
        if (g_ok && strcmp(txt, "\xc8\xb7\xb6\xa8") == 0) {
            printf("    -> clicking OK %p\n", h);
            PostMessageA(h, BM_CLICK, 0, 0);
            g_ok = 2;
        }
    }
    return TRUE;
}

static BOOL CALLBACK cb_top(HWND h, LPARAM lp)
{
    char cls[64] = {0}, txt[128] = {0};
    if (!IsWindowVisible(h)) return TRUE;
    GetClassNameA(h, cls, sizeof cls - 1);
    GetWindowTextA(h, txt, sizeof txt - 1);
    printf("TOP %p %s '%s'\n", h, cls, txt);
    if (strcmp(cls, "#32770") == 0) EnumChildWindows(h, cb_child, 0);
    return TRUE;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "ok") == 0) g_ok = 1;
    EnumWindows(cb_top, 0);
    printf("result=%d\n", g_ok);
    return 0;
}
