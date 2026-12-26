/* A stand-in for Paint: a canvas with a Wintab context and a floating palette.
 * It prints what the application actually receives. Built with winegcc.
 * It exits when its input ends, unless RIG_KEEP is set.
 *
 *   down|up|rdown|rup WINDOW X Y        ordinary pointer messages
 *   move WINDOW X Y KEYS                KEYS is the MK_ state of WM_MOUSEMOVE
 *   packet WINDOW BUTTONS PRESSURE X Y CURSOR STATUS     Wintab packets */
#include <windows.h>
#include <stdio.h>
#include <wintab.h>
#define PACKETDATA (PK_STATUS | PK_CURSOR | PK_BUTTONS | PK_X | PK_Y | PK_NORMAL_PRESSURE)
#define PACKETMODE 0
#include <pktdef.h>

static HCTX (WINAPI *open_context)(HWND, LPLOGCONTEXTA, BOOL);
static UINT (WINAPI *info)(UINT, UINT, LPVOID);
static BOOL (WINAPI *get_packet)(HCTX, UINT, LPVOID);
static HWND canvas, palette, popup;
static int drag_moves, popup_on_press;

static const char *name(HWND w) {
    return w == canvas ? "canvas" : w == palette ? "palette" : w == popup ? "popup" : w ? "other" : "none";
}

static HWND create(const char *title, int x, int y, int w, int h, HWND owner) {
    HWND result = CreateWindowExA(owner ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW, "RigWindow", title,
                                  WS_POPUP | WS_SYSMENU, x, y, w, h, owner, NULL, NULL, NULL);
    return result;
}

static void context(HWND window) {
    LOGCONTEXTA log = {0};
    info(WTI_DEFSYSCTX, 0, &log);
    log.lcOptions |= CXO_MESSAGES | CXO_SYSTEM;
    log.lcPktData = log.lcMoveMask = PACKETDATA;
    log.lcPktMode = PACKETMODE;
    log.lcBtnUpMask = log.lcBtnDnMask = ~0u;
    log.lcOutOrgX = log.lcOutOrgY = 0;
    log.lcOutExtX = GetSystemMetrics(SM_CXSCREEN);
    log.lcOutExtY = GetSystemMetrics(SM_CYSCREEN);
    printf("context %s %s\n", name(window), open_context(window, &log, TRUE) ? "ok" : "failed");
}

static void command(const char *line) {
    int x, y, w, h, n;
    if (sscanf(line, "palette %d %d %d %d", &x, &y, &w, &h) == 4) {
        palette = create("palette", x, y, w, h, canvas);
        ShowWindow(palette, SW_SHOW);
    } else if (!strncmp(line, "close palette", 13)) {
        DestroyWindow(palette);
        palette = NULL;
    } else if (!strncmp(line, "context palette", 15)) context(palette);
    else if (!strncmp(line, "disable", 7)) EnableWindow(canvas, FALSE);
    else if (!strncmp(line, "enable", 6)) EnableWindow(canvas, TRUE);
    else if (!strncmp(line, "drag moves", 10)) drag_moves = 1;
    else if (!strncmp(line, "popup on press", 14)) popup_on_press = 1;
    else if (sscanf(line, "keys only %d", &n) == 1) {
        /* A busy application that polls for a shortcut only. Button events stay queued. */
        DWORD end = GetTickCount() + n;
        MSG msg;
        while ((int)(end - GetTickCount()) > 0) {
            PeekMessageA(&msg, 0, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE);
            Sleep(5);
        }
    } else if (sscanf(line, "block %d", &n) == 1) Sleep(n);
    else if (!strncmp(line, "state", 5))
        printf("state left=%d right=%d foreground=%s\n", (GetKeyState(VK_LBUTTON) & 0x8000) != 0,
               (GetKeyState(VK_RBUTTON) & 0x8000) != 0, name(GetForegroundWindow()));
    printf("done\n");
}

static LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    static const struct {UINT msg; const char *name;} buttons[] = {
        {WM_LBUTTONDOWN, "down"}, {WM_LBUTTONUP, "up"}, {WM_RBUTTONDOWN, "rdown"}, {WM_RBUTTONUP, "rup"},
        {WM_LBUTTONDBLCLK, "down"}};
    POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
    for (int i = 0; i < 5; ++i) if (msg == buttons[i].msg) {
        ClientToScreen(window, &p);
        printf("%s %s %ld %ld\n", buttons[i].name, name(window), p.x, p.y);
        if (msg == WM_LBUTTONDOWN && drag_moves) {
            /* What custom title bars do. Wine hands the move to the window manager. */
            drag_moves = 0;
            ReleaseCapture();
            SendMessageA(window, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
            printf("move finished\n");
        } else if (msg == WM_LBUTTONDOWN) SetCapture(window);
        if (msg == WM_LBUTTONUP) ReleaseCapture();
        if (msg == WM_LBUTTONDOWN && popup_on_press) {
            popup_on_press = 0;
            popup = create("popup", p.x - 20, p.y - 20, 200, 200, canvas);
            ShowWindow(popup, SW_SHOWNOACTIVATE);
        }
        return 0;
    }
    switch (msg) {
    case WM_MOUSEMOVE:
        ClientToScreen(window, &p);
        printf("move %s %ld %ld %d\n", name(window), p.x, p.y, (int)wp & (MK_LBUTTON | MK_RBUTTON));
        return 0;
    case WM_APP: {
        char *line = (char *)lp;
        command(line);
        free(line);
        return 0;
    }
    case WT_PACKET: {
        PACKET k;
        if (get_packet((HCTX)lp, wp, &k))
            printf("packet %s %lu %u %ld %ld %u %u\n", name(window), k.pkButtons, k.pkNormalPressure, k.pkX, k.pkY,
                   k.pkCursor, k.pkStatus);
        return 0;
    }
    case WM_DESTROY:
        if (window == canvas) PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(window, msg, wp, lp);
}

static DWORD WINAPI reader(void *arg) {
    char line[256];
    while (fgets(line, sizeof(line), stdin)) PostMessageA(canvas, WM_APP, 0, (LPARAM)strdup(line));
    if (!getenv("RIG_KEEP")) ExitProcess(0);
    return 0;
}

int main(void) {
    WNDCLASSA c = {.lpfnWndProc = proc, .lpszClassName = "RigWindow", .hCursor = LoadCursorA(NULL, (LPSTR)IDC_ARROW),
                   .hbrBackground = (HBRUSH)(COLOR_WINDOW + 1), .hInstance = GetModuleHandleA(NULL)};
    HMODULE tablet = LoadLibraryA("wintab32");
    MSG msg;
    setvbuf(stdout, NULL, _IONBF, 0);
    open_context = (void *)GetProcAddress(tablet, "WTOpenA");
    info = (void *)GetProcAddress(tablet, "WTInfoA");
    get_packet = (void *)GetProcAddress(tablet, "WTPacket");
    RegisterClassA(&c);
    canvas = create("canvas", 100, 100, 800, 600, NULL);
    ShowWindow(canvas, SW_SHOW);
    context(canvas);
    CreateThread(NULL, 0, reader, NULL, 0, NULL);
    printf("ready\n");
    while (GetMessageA(&msg, 0, 0, 0) > 0) DispatchMessageA(&msg);
    return 0;
}
