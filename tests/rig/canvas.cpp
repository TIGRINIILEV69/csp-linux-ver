// A stand-in for Paint: a canvas with a Wintab context and a floating palette.
// It prints what the application actually receives. It exits when its input ends,
// unless RIG_KEEP is set.
//
//   down|up|rdown|rup WINDOW X Y        ordinary pointer messages
//   move WINDOW X Y KEYS                KEYS is the MK_ state of WM_MOUSEMOVE
//   packet WINDOW BUTTONS PRESSURE X Y CURSOR STATUS     Wintab packets
//   pen in|out WINDOW                   Wintab says that the pen came or left
//   wheel WINDOW X Y STEPS
//   cursor X Y                          answers "cursor"
//
// Built with wineg++, and as a real Windows program for the launcher test. The
// second kind has no C++ standard library, so this uses the C one.
#include <windows.h>
#include <commdlg.h>
#include <commctrl.h>
#include <dlgs.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wintab.h>
#define PACKETDATA (PK_STATUS | PK_CURSOR | PK_BUTTONS | PK_X | PK_Y | PK_NORMAL_PRESSURE)
#define PACKETMODE 0
#include <pktdef.h>

namespace {

struct Button {
    UINT message;
    const char *name;
    bool left, press;
};
constexpr Button Buttons[] = {{WM_LBUTTONDOWN, "down", true, true},
                              {WM_LBUTTONDBLCLK, "down", true, true},
                              {WM_LBUTTONUP, "up", true, false},
                              {WM_RBUTTONDOWN, "rdown", false, true},
                              {WM_RBUTTONUP, "rup", false, false}};

HCTX (WINAPI *openContext)(HWND, LPLOGCONTEXTA, BOOL);
UINT (WINAPI *tabletInfo)(UINT, UINT, LPVOID);
BOOL (WINAPI *getPacket)(HCTX, UINT, LPVOID);
HWND canvas, palette, popup;
bool dragMoves, popupOnPress, ownFrame;

const char *nameOf(HWND window)
{
    return !window ? "none" : window == canvas ? "canvas" : window == palette ? "palette" : window == popup ? "popup" : "other";
}

HWND create(const char *title, int x, int y, int width, int height, HWND owner)
{
    return CreateWindowExA(owner ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW, "RigWindow", title, WS_POPUP | WS_SYSMENU,
                           x, y, width, height, owner, nullptr, nullptr, nullptr);
}

void addContext(HWND window)
{
    LOGCONTEXTA context = {};
    tabletInfo(WTI_DEFSYSCTX, 0, &context);
    context.lcOptions |= CXO_MESSAGES | CXO_SYSTEM;
    context.lcPktData = context.lcMoveMask = PACKETDATA;
    context.lcPktMode = PACKETMODE;
    context.lcBtnUpMask = context.lcBtnDnMask = ~0u;
    context.lcOutOrgX = context.lcOutOrgY = 0;
    context.lcOutExtX = GetSystemMetrics(SM_CXSCREEN);
    context.lcOutExtY = GetSystemMetrics(SM_CYSCREEN);
    printf("context %s %s\n", nameOf(window), openContext(window, &context, TRUE) ? "ok" : "failed");
}

RECT workArea(HWND window)
{
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    return monitor.rcWork;
}

/// Paint draws its frame itself. Its maximised client area leaves one row for a taskbar that hides itself.
void measureOwnFrame(HWND window, RECT &area)
{
    if (!IsZoomed(window))
        return;
    area = workArea(window);
    --area.bottom;
}

/// Paint cuts the resize border off, which Windows puts outside the monitor.
void shapeOwnFrame(HWND window, WPARAM state)
{
    RECT rect;
    GetWindowRect(window, &rect);
    const int border = GetSystemMetrics(SM_CXSIZEFRAME);
    SetWindowRgn(window, state != SIZE_MAXIMIZED ? nullptr
                         : CreateRectRgn(border, border, int(rect.right - rect.left) - border, int(rect.bottom - rect.top) - border), TRUE);
}

/// A busy application that polls for a shortcut only. Button events stay queued.
void pollKeys(int milliseconds)
{
    const DWORD start = GetTickCount();
    MSG message;
    while (GetTickCount() - start < DWORD(milliseconds)) {
        PeekMessageA(&message, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE);
        Sleep(5);
    }
}

bool startsWith(const char *line, const char *words)
{
    return !strncmp(line, words, strlen(words));
}

void CALLBACK inspectSave(HWND window, UINT, UINT_PTR timer, DWORD)
{
    HWND dialog = GetLastActivePopup(window);
    if (!dialog || dialog == window) return;
    KillTimer(window, timer);
    RECT rect{};
    GetWindowRect(dialog, &rect);
    char path[MAX_PATH]{}, parent[MAX_PATH]{};
    GetDlgItemTextA(dialog, edt2, path, sizeof(path));
    HWND list = FindWindowExA(GetDlgItem(dialog, lst2), nullptr, "SysListView32", nullptr);
    const bool details = list && (GetWindowLongA(list, GWL_STYLE) & LVS_TYPEMASK) == LVS_REPORT;
    SendMessageA(dialog, WM_COMMAND, 0xa001, 0); // Wine's Up one level button
    GetDlgItemTextA(dialog, edt2, parent, sizeof(parent));
    printf("save %ld %ld details=%d path=%s parent=%s\n", long(rect.right - rect.left), long(rect.bottom - rect.top),
           details, path, parent);
    if (timer == 1) {
        SetWindowPos(dialog, nullptr, 0, 0, 1120, 720, SWP_NOMOVE | SWP_NOZORDER);
        PostMessageA(dialog, WM_COMMAND, IDCANCEL, 0);
    } else {
        PostMessageA(dialog, WM_COMMAND, IDOK, 0);
    }
}

void saveDialog(bool accept)
{
    WCHAR name[MAX_PATH] = L"Illustration";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = canvas;
    dialog.lpstrFilter = L"CLIP STUDIO FORMAT\0*.clip\0PNG\0*.png\0";
    dialog.lpstrFile = name;
    dialog.nMaxFile = MAX_PATH;
    dialog.lpstrInitialDir = L"C:\\windows\\system32";
    dialog.Flags = OFN_EXPLORER | OFN_HIDEREADONLY | OFN_ENABLESIZING;
    dialog.FlagsEx = OFN_EX_NOPLACESBAR;
    dialog.lpstrDefExt = L"clip";
    dialog.Flags |= OFN_NOCHANGEDIR;
    const UINT_PTR timer = accept ? 2 : 1;
    SetTimer(canvas, timer, 200, inspectSave);
    BOOL accepted = GetSaveFileNameW(&dialog);
    KillTimer(canvas, timer);
    if (accept)
        printf("selected=%d\n", accepted && dialog.nFilterIndex == 1 && !lstrcmpiW(name, L"C:\\windows\\Illustration.clip"));
    else
        printf("cancelled=%d\n", !accepted && !CommDlgExtendedError());
}

void run(const char *line)
{
    int x, y, width, height, milliseconds;
    if (sscanf(line, "palette %d %d %d %d", &x, &y, &width, &height) == 4) {
        palette = create("palette", x, y, width, height, canvas);
        ShowWindow(palette, SW_SHOW);
    } else if (startsWith(line, "close palette")) {
        DestroyWindow(palette);
        palette = nullptr;
    } else if (startsWith(line, "context palette")) {
        addContext(palette);
    } else if (startsWith(line, "disable")) {
        EnableWindow(canvas, FALSE);
    } else if (startsWith(line, "save dialog")) {
        saveDialog(startsWith(line, "save dialog accept"));
    } else if (startsWith(line, "geometry")) {
        RECT rect{};
        GetWindowRect(canvas, &rect);
        printf("geometry %d %d %d %d zoomed=%d\n", int(rect.left), int(rect.top), int(rect.right - rect.left),
               int(rect.bottom - rect.top), IsZoomed(canvas) != FALSE);
    } else if (startsWith(line, "client")) {
        RECT rect{};
        GetClientRect(canvas, &rect);
        MapWindowPoints(canvas, nullptr, reinterpret_cast<POINT *>(&rect), 2);
        printf("client %d %d %d %d\n", int(rect.left), int(rect.top), int(rect.right - rect.left), int(rect.bottom - rect.top));
    } else if (startsWith(line, "maximize")) {
        ShowWindow(canvas, SW_MAXIMIZE);
    } else if (startsWith(line, "restore")) {
        ShowWindow(canvas, SW_RESTORE);
    } else if (startsWith(line, "drag moves")) {
        dragMoves = true;
    } else if (startsWith(line, "popup on press")) {
        popupOnPress = true;
    } else if (sscanf(line, "keys only %d", &milliseconds) == 1) {
        pollKeys(milliseconds);
    } else if (sscanf(line, "block %d", &milliseconds) == 1) {
        Sleep(DWORD(milliseconds));
    } else if (startsWith(line, "cursor")) {
        POINT p;
        GetCursorPos(&p);
        printf("cursor %d %d\n", int(p.x), int(p.y));
    } else if (startsWith(line, "state")) {
        printf("state left=%d right=%d foreground=%s\n", GetKeyState(VK_LBUTTON) < 0, GetKeyState(VK_RBUTTON) < 0,
               nameOf(GetForegroundWindow()));
    }
    printf("done\n");
}

void click(HWND window, const Button &button, POINT p)
{
    printf("%s %s %d %d\n", button.name, nameOf(window), int(p.x), int(p.y));
    if (!button.left)
        return;
    if (!button.press) {
        ReleaseCapture();
    } else if (dragMoves) {
        // What custom title bars do. Wine hands the move to the window manager.
        dragMoves = false;
        ReleaseCapture();
        SendMessageA(window, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
        RECT rect;
        GetWindowRect(window, &rect);
        printf("move finished %d %d\n", int(rect.left), int(rect.top));
    } else {
        SetCapture(window);
    }
    if (button.press && popupOnPress) {
        popupOnPress = false;
        popup = create("popup", p.x - 20, p.y - 20, 200, 200, canvas);
        ShowWindow(popup, SW_SHOWNOACTIVATE);
    }
}

LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    POINT p = {short(LOWORD(lParam)), short(HIWORD(lParam))};
    for (const Button &button : Buttons) {
        if (message == button.message) {
            ClientToScreen(window, &p);
            click(window, button, p);
            return 0;
        }
    }
    switch (message) {
    case WM_NCCALCSIZE:
        if (!ownFrame || !wParam)
            break;
        measureOwnFrame(window, reinterpret_cast<NCCALCSIZE_PARAMS *>(lParam)->rgrc[0]);
        return 0;
    case WM_SIZE:
        if (ownFrame)
            shapeOwnFrame(window, wParam);
        if (getenv("RIG_FULLSCREEN") && wParam == SIZE_MAXIMIZED)
            SetWindowTextA(window, "filled");
        break;
    case WM_MOUSEMOVE:
        ClientToScreen(window, &p);
        printf("move %s %d %d %d\n", nameOf(window), int(p.x), int(p.y), int(wParam & (MK_LBUTTON | MK_RBUTTON)));
        return 0;
    case WM_MOUSEWHEEL:
        printf("wheel %s %d %d %d\n", nameOf(window), int(p.x), int(p.y), short(HIWORD(wParam)) / WHEEL_DELTA);
        return 0;
    case WM_APP: {
        char *line = reinterpret_cast<char *>(lParam);
        run(line);
        free(line);
        return 0;
    }
    case WT_PACKET: {
        PACKET packet;
        if (getPacket(reinterpret_cast<HCTX>(lParam), UINT(wParam), &packet))
            printf("packet %s %u %u %d %d %u %u\n", nameOf(window), unsigned(packet.pkButtons), unsigned(packet.pkNormalPressure),
                   int(packet.pkX), int(packet.pkY), unsigned(packet.pkCursor), unsigned(packet.pkStatus));
        return 0;
    }
    case WT_PROXIMITY:
        // The low word tells whether the pen enters the context, the high word whether the tablet sees it.
        printf("pen %s %s\n", LOWORD(lParam) ? "in" : "out", nameOf(window));
        return 0;
    case WM_DESTROY:
        if (window == canvas)
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(window, message, wParam, lParam);
}

/// Paint 2.0.6 uses transparent owners even for real dialogues. Its menus
/// and dialogues have the same class but different frame styles.
void paintPopups(WNDCLASSA type)
{
    type.lpszClassName = "742DEA58-ED6B-4402-BC11-20DFC6D08040-2D2FC079-EABA-46f4-9B20-A910FB25B322";
    RegisterClassA(&type);
    HWND proxy = CreateWindowExA(WS_EX_LAYERED, type.lpszClassName, "proxy", WS_POPUP, 0, 0, 1, 1,
                                 canvas, nullptr, type.hInstance, nullptr);
    SetLayeredWindowAttributes(proxy, 0, 0, LWA_ALPHA);
    ShowWindow(proxy, SW_SHOW);
    type.lpszClassName = "742DEA58-ED6B-4402-BC11-20DFC6D08040-6571DDC4-B3AA-45e4-9D35-57C0C1E90AD5";
    RegisterClassA(&type);
    ShowWindow(CreateWindowExA(0, type.lpszClassName, "menu", WS_POPUP, 1250, 250, 150, 100,
                               proxy, nullptr, type.hInstance, nullptr), SW_SHOW);
    ShowWindow(CreateWindowExA(0, type.lpszClassName, "dialog", WS_POPUP | WS_CAPTION, 1450, 250, 200, 150,
                               proxy, nullptr, type.hInstance, nullptr), SW_SHOW);
}

/// Hands the commands to the thread that owns the windows.
DWORD WINAPI readCommands(void *)
{
    char line[256];
    while (fgets(line, sizeof(line), stdin))
        PostMessageA(canvas, WM_APP, 0, reinterpret_cast<LPARAM>(strdup(line)));
    if (!getenv("RIG_KEEP"))
        ExitProcess(0);
    return 0;
}

/// Looks up a function of a library that was loaded at run time.
template <class Function>
void load(HMODULE library, const char *name, Function &function)
{
    function = reinterpret_cast<Function>(reinterpret_cast<void *>(GetProcAddress(library, name)));
}

} // namespace

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    const HMODULE tablet = LoadLibraryA("wintab32");
    load(tablet, "WTOpenA", openContext);
    load(tablet, "WTInfoA", tabletInfo);
    load(tablet, "WTPacket", getPacket);

    WNDCLASSA type = {};
    type.lpfnWndProc = windowProcedure;
    const char *full = getenv("RIG_FULLSCREEN");
    ownFrame = getenv("RIG_OWN_FRAME") != nullptr;
    const bool panel = full && strcmp(full, "monitor") != 0;
    const bool desktop = getenv("CSP_BRIDGE_SAVE") != nullptr;
    type.lpszClassName = full || desktop ? "742DEA58-ED6B-4402-BC11-20DFC6D08040" : "RigWindow";
    type.hCursor = LoadCursorA(nullptr, LPCSTR(IDC_ARROW));
    type.hbrBackground = HBRUSH(COLOR_WINDOW + 1);
    type.hInstance = GetModuleHandleA(nullptr);
    RegisterClassA(&type);
    if (full)
        canvas = CreateWindowExA(WS_EX_APPWINDOW, type.lpszClassName, "canvas", WS_OVERLAPPEDWINDOW,
                                 0, 0, panel ? 800 : 1920, panel ? 600 : 1080, nullptr, nullptr, type.hInstance, nullptr);
    else if (desktop)
        canvas = CreateWindowExA(WS_EX_APPWINDOW, type.lpszClassName, "canvas", WS_OVERLAPPEDWINDOW,
                                 100, 100, 800, 600, nullptr, nullptr, type.hInstance, nullptr);
    else
        canvas = create("canvas", 100, 100, 800, 600, nullptr);
    ShowWindow(canvas, SW_SHOW);
    if (full && !panel)
        paintPopups(type);
    if (panel) {
        // Paint first shows a small frame, then restores its saved workspace.
        Sleep(600);
        const int border = !strcmp(full, "borders") ? 4 : 0;
        SetWindowPos(canvas, nullptr, -border, -border, 1920 + 2 * border, 1050 + 2 * border, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    addContext(canvas);
    CreateThread(nullptr, 0, readCommands, nullptr, 0, nullptr);
    printf("ready\n");
    MSG message;
    while (GetMessageA(&message, nullptr, 0, 0) > 0)
        DispatchMessageA(&message);
    return 0;
}
