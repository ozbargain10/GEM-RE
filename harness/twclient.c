/* twclient.c - minimal TWAIN client for the Nikon Scan 4 data source.
 * usage:
 *   twclient list                 list data sources
 *   twclient caps                 list caps of the Nikon Scan DS
 *   twclient scan <outfile> [cap=val ...]   scan with showUI=false
 * Prints to stdout. Built with i686-w64-mingw32-gcc.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#pragma pack(push, 2)
typedef unsigned short TW_UINT16;
typedef unsigned int   TW_UINT32;
typedef unsigned char  TW_UINT8;
typedef short          TW_INT16;

typedef struct {
    TW_UINT16 MajorNum, MinorNum, Language, Country;
    char Info[34];
} TW_VERSION;

typedef struct {
    TW_UINT32 Id;
    TW_VERSION Version;
    TW_UINT16 ProtocolMajor, ProtocolMinor;
    TW_UINT32 SupportedGroups;
    char Manufacturer[34];
    char ProductFamily[34];
    char ProductName[34];
} TW_IDENTITY;

typedef struct {
    TW_UINT16 Cap;
    TW_UINT16 ConType;
    HANDLE hContainer;
} TW_CAPABILITY;

typedef struct {
    TW_UINT16 ItemType;
    TW_UINT32 Item;
} TW_ONEVALUE;

typedef struct {
    void *pEvent;
    TW_UINT16 TWMessage;
} TW_EVENT;

typedef struct {
    TW_UINT16 ShowUI;
    TW_UINT16 ModalUI;
    HWND hParent;
} TW_USERINTERFACE;

typedef struct {
    char FileName[256];
    TW_UINT16 Format;
    TW_INT16 VRefNum;
} TW_SETUPFILEXFER;

typedef struct {
    TW_UINT16 Count;
    TW_UINT32 EOJ;
} TW_PENDINGXFERS;

#pragma pack(pop)
typedef TW_UINT16 (__stdcall *DSMENTRY)(TW_IDENTITY*, TW_IDENTITY*, TW_UINT32, TW_UINT16, TW_UINT16, void*);

#define DG_CONTROL 0x0001
#define DG_IMAGE   0x0002

#define DAT_CAPABILITY     0x0001
#define DAT_EVENT          0x0002
#define DAT_IDENTITY       0x0003
#define DAT_PARENT         0x0004
#define DAT_PENDINGXFERS   0x0005
#define DAT_STATUS         0x0006
#define DAT_SETUPFILEXFER  0x0007
#define DAT_USERINTERFACE  0x0009
#define DAT_IMAGEFILEXFER  0x0105

#define MSG_GET          0x0001
#define MSG_GETCURRENT   0x0002
#define MSG_GETDEFAULT   0x0003
#define MSG_GETFIRST     0x0004
#define MSG_GETNEXT      0x0005
#define MSG_SET          0x0006
#define MSG_RESET        0x0007
#define MSG_QUERYSUPPORT 0x0008
#define MSG_XFERREADY    0x0101
#define MSG_CLOSEDSREQ   0x0102
#define MSG_OPENDSM      0x0301
#define MSG_CLOSEDSM     0x0302
#define MSG_OPENDS       0x0401
#define MSG_CLOSEDS      0x0402
#define MSG_DISABLEDS    0x0501
#define MSG_ENABLEDS     0x0502
#define MSG_PROCESSEVENT 0x0601
#define MSG_ENDXFER      0x0701

#define TWON_ONEVALUE 5
#define TWFF_TIFF 0

static DSMENTRY dsm;
static TW_IDENTITY origin, dest;
static int have_ds = 0;

static HWND mkwin(void) {
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "twclientwnd";
    RegisterClassA(&wc);
    return CreateWindowA("twclientwnd", "twclient", 0, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
}

static TW_UINT16 call(TW_UINT32 dg, TW_UINT16 dat, TW_UINT16 msg, void *p) {
    return dsm(&origin, &dest, dg, dat, msg, p);
}

static int sel_ds(void) {
    TW_IDENTITY id;
    TW_UINT16 rc;
    memset(&id, 0, sizeof id);
    rc = dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_GETFIRST, &id);
    printf("GETFIRST rc=%u\n", rc);
    while (rc == 0) {
        printf("DS: id=%u mfr=%.34s family=%.34s product=%.34s\n", id.Id, id.Manufacturer, id.ProductFamily, id.ProductName);
        if (strstr(id.ProductName, "Nikon Scan")) {
            dest = id;
            have_ds = 1;
        }
        memset(&id, 0, sizeof id);
        rc = dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_GETNEXT, &id);
    }
    printf("GETNEXT end rc=%u\n", rc);
    return have_ds ? 0 : 1;
}

static TW_UINT16 cap_get(TW_UINT16 capid, TW_UINT16 msg) {
    TW_CAPABILITY cap;
    TW_UINT16 rc;
    memset(&cap, 0, sizeof cap);
    cap.Cap = capid;
    cap.ConType = 0;
    cap.hContainer = NULL;
    rc = call(DG_CONTROL, DAT_CAPABILITY, msg, &cap);
    return rc;
}

static TW_UINT16 cap_set_long(TW_UINT16 capid, TW_UINT32 val) {
    TW_CAPABILITY cap;
    TW_ONEVALUE *v;
    TW_UINT16 rc;
    memset(&cap, 0, sizeof cap);
    cap.Cap = capid;
    cap.ConType = TWON_ONEVALUE;
    cap.hContainer = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(TW_ONEVALUE));
    v = (TW_ONEVALUE *)GlobalLock(cap.hContainer);
    v->ItemType = 4; /* TWTY_UINT16 */
    v->Item = val;
    GlobalUnlock(cap.hContainer);
    rc = call(DG_CONTROL, DAT_CAPABILITY, MSG_SET, &cap);
    GlobalFree(cap.hContainer);
    return rc;
}

int main(int argc, char **argv) {
    HMODULE lib;
    TW_UINT16 rc;
    HWND hwnd;

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("sizeof TW_IDENTITY=%u TW_CAPABILITY=%u TW_EVENT=%u\n", (unsigned)sizeof(TW_IDENTITY), (unsigned)sizeof(TW_CAPABILITY), (unsigned)sizeof(TW_EVENT));
    lib = LoadLibraryA("twain_32.dll");
    if (!lib) { printf("no twain_32.dll err=%lu\n", GetLastError()); return 1; }
    dsm = (DSMENTRY)GetProcAddress(lib, "DSM_Entry");
    if (!dsm) { printf("no DSM_Entry\n"); return 1; }
    memset(&origin, 0, sizeof origin);
    origin.Id = 0;
    origin.Version.MajorNum = 1;
    origin.Version.MinorNum = 0;
    origin.Version.Language = 0x0009;
    origin.Version.Country = 0x0001;
    strcpy(origin.Version.Info, "twclient");
    origin.ProtocolMajor = 1;
    origin.ProtocolMinor = 9;
    origin.SupportedGroups = DG_CONTROL | DG_IMAGE;
    strcpy(origin.Manufacturer, "lab");
    strcpy(origin.ProductFamily, "twain");
    strcpy(origin.ProductName, "twclient");

    hwnd = mkwin();
    rc = dsm(&origin, NULL, DG_CONTROL, DAT_PARENT, MSG_OPENDSM, &hwnd);
    printf("OPENDSM rc=%u\n", rc);
    if (rc != 0 && rc != 1) return 1;

    if (argc < 2 || !strcmp(argv[1], "list")) {
        sel_ds();
        dsm(&origin, NULL, DG_CONTROL, DAT_PARENT, MSG_CLOSEDSM, NULL);
        return 0;
    }

    sel_ds();
    if (!have_ds) { printf("no Nikon Scan DS found\n"); return 1; }

    rc = dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_OPENDS, &dest);
    printf("OPENDS rc=%u\n", rc);

    if (!strcmp(argv[1], "caps")) {
        TW_UINT16 ids[64];
        int n = 0, i;
        TW_CAPABILITY *c;
        TW_UINT16 savedcap = 0x1005; /* CAP_SUPPORTEDCAPS */
        /* use cap_get with container */
        {
            TW_CAPABILITY cap;
            memset(&cap, 0, sizeof cap);
            cap.Cap = 0x1005;
            cap.ConType = 0;
            rc = call(DG_CONTROL, DAT_CAPABILITY, MSG_GET, &cap);
            printf("SUPPORTEDCAPS rc=%u type=%u\n", rc, cap.ConType);
            if (cap.hContainer) {
                TW_UINT16 *p = (TW_UINT16 *)GlobalLock(cap.hContainer);
                int num = p[1];
                printf("num=%d\n", num);
                for (i = 0; i < num && i < 64; i++) ids[n++] = p[2 + i];
                GlobalUnlock(cap.hContainer);
                GlobalFree(cap.hContainer);
            }
        }
        for (i = 0; i < n; i++) {
            TW_CAPABILITY cap;
            memset(&cap, 0, sizeof cap);
            cap.Cap = ids[i];
            rc = call(DG_CONTROL, DAT_CAPABILITY, MSG_GETCURRENT, &cap);
            printf("cap 0x%04x cur rc=%u type=%u\n", ids[i], rc, cap.ConType);
            if (cap.hContainer) {
                TW_UINT16 *p = (TW_UINT16 *)GlobalLock(cap.hContainer);
                printf("   hdr type=%u n=%u first=%u %u %u\n", p[0], p[1], p[2], p[3], p[4]);
                GlobalUnlock(cap.hContainer);
                GlobalFree(cap.hContainer);
            }
        }
        dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_CLOSEDS, &dest);
        dsm(&origin, NULL, DG_CONTROL, DAT_PARENT, MSG_CLOSEDSM, NULL);
        return 0;
    }

    if (!strcmp(argv[1], "online")) {
        /* CAP_DEVICEONLINE = 0x100A: TWAIN status query, DG_CONTROL/DAT_STATUS/MSG_GET */
        TW_CAPABILITY cap;
        TW_UINT16 *p;
        memset(&cap, 0, sizeof cap);
        cap.Cap = 0x100A;
        rc = call(DG_CONTROL, DAT_STATUS, MSG_GET, &cap);
        printf("STATUS CAP_DEVICEONLINE rc=%u type=%u\n", rc, cap.ConType);
        if (cap.hContainer) {
            p = (TW_UINT16 *)GlobalLock(cap.hContainer);
            printf("  type=%u n=%u value=%u\n", p[0], p[1], p[2]);
            GlobalUnlock(cap.hContainer);
            GlobalFree(cap.hContainer);
        }
        /* CAP_FEEDERLOADED = 0x1004: 1 = a frame is loaded */
        memset(&cap, 0, sizeof cap);
        cap.Cap = 0x1004;
        rc = call(DG_CONTROL, DAT_CAPABILITY, MSG_GETCURRENT, &cap);
        printf("CAP_FEEDERLOADED rc=%u type=%u\n", rc, cap.ConType);
        if (cap.hContainer) {
            p = (TW_UINT16 *)GlobalLock(cap.hContainer);
            printf("  type=%u n=%u value=%u\n", p[0], p[1], p[2]);
            GlobalUnlock(cap.hContainer);
            GlobalFree(cap.hContainer);
        }
        dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_CLOSEDS, &dest);
        dsm(&origin, NULL, DG_CONTROL, DAT_PARENT, MSG_CLOSEDSM, NULL);
        return 0;
    }

    if (!strcmp(argv[1], "scan")) {
        const char *out = argv[2];
        int i;
        TW_SETUPFILEXFER fx;
        TW_USERINTERFACE ui;
        TW_EVENT ev;
        MSG msg;
        int got = 0, guard = 0;

        for (i = 3; i < argc; i++) {
            unsigned int cid = 0, val = 0;
            if (sscanf(argv[i], "%x=%u", &cid, &val) == 2) {
                rc = cap_set_long((TW_UINT16)cid, val);
                printf("set cap 0x%04x=%u rc=%u\n", cid, val, rc);
            }
        }
        memset(&fx, 0, sizeof fx);
        strncpy(fx.FileName, out, sizeof fx.FileName - 1);
        fx.Format = TWFF_TIFF;
        rc = call(DG_CONTROL, DAT_SETUPFILEXFER, MSG_SET, &fx);
        printf("SETUPFILEXFER rc=%u\n", rc);

        memset(&ui, 0, sizeof ui);
        ui.ShowUI = 0;
        ui.ModalUI = 0;
        ui.hParent = hwnd;
        rc = call(DG_CONTROL, DAT_USERINTERFACE, MSG_ENABLEDS, &ui);
        printf("ENABLEDS rc=%u\n", rc);
        if (rc == 2) {
            TW_UINT16 st[2];
            memset(st, 0, sizeof st);
            call(DG_CONTROL, 0x0008, MSG_GET, st);
            printf("STATUS cc=0x%04x\n", st[0]);
        }

        while ((rc == 0 || rc == 2) && !got && guard++ < 300 * 20) {
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
                TW_UINT16 prc;
                memset(&ev, 0, sizeof ev);
                ev.pEvent = &msg;
                prc = call(DG_CONTROL, DAT_EVENT, MSG_PROCESSEVENT, &ev);
                if (prc != 4 /* TWRC_DSEVENT */) { TranslateMessage(&msg); DispatchMessageA(&msg); }
                if (ev.TWMessage == MSG_XFERREADY) { got = 1; }
                else if (ev.TWMessage == MSG_CLOSEDSREQ) { printf("CLOSEDSREQ\n"); got = 2; }
            }
            if (got) break;
            Sleep(50);
        }
        printf("loop done got=%d guard=%d\n", got, guard);
        if (got == 1) {
            TW_PENDINGXFERS px;
            memset(&px, 0, sizeof px);
            rc = call(DG_CONTROL, DAT_PENDINGXFERS, MSG_ENDXFER, &px);
            printf("ENDXFER rc=%u count=%u\n", rc, px.Count);
        }
        rc = call(DG_CONTROL, DAT_USERINTERFACE, MSG_DISABLEDS, &ui);
        printf("DISABLEDS rc=%u\n", rc);
    }

    dsm(&origin, NULL, DG_CONTROL, DAT_IDENTITY, MSG_CLOSEDS, &dest);
    dsm(&origin, NULL, DG_CONTROL, DAT_PARENT, MSG_CLOSEDSM, NULL);
    return 0;
}
