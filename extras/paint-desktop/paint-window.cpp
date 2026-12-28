// Run once at startup, in Paint's own Wine prefix. Skip every window other
// than the normal, resizable main frame of Clip Studio Paint 2.0.6.
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>

static HWND paintFrame()
{
    HWND window = FindWindowA("742DEA58-ED6B-4402-BC11-20DFC6D08040", nullptr);
    if (!window || !IsWindowVisible(window)) return nullptr;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return nullptr;
    PROCESSENTRY32 process{};
    process.dwSize = sizeof(process);
    bool paint = false;
    if (Process32First(list, &process)) do {
        if (process.th32ProcessID == pid) {
            paint = !lstrcmpiA(process.szExeFile, "CLIPStudioPaint.exe");
            break;
        }
    } while (Process32Next(list, &process));
    CloseHandle(list);
    return paint ? window : nullptr;
}

// Wine can include the resize borders in the restored rectangle. Allow up
// to one pair of borders, but leave windows spanning several displays alone.
static bool fillsArea(const RECT &rect, const RECT &area)
{
    const int padding = GetSystemMetrics(SM_CXPADDEDBORDER);
    return rect.left <= area.left && rect.top <= area.top && rect.right >= area.right && rect.bottom >= area.bottom
           && area.left - rect.left + rect.right - area.right <= 2 * (GetSystemMetrics(SM_CXSIZEFRAME) + padding)
           && area.top - rect.top + rect.bottom - area.bottom <= 2 * (GetSystemMetrics(SM_CYSIZEFRAME) + padding);
}

int main(int argc, char **argv)
{
    SetProcessDPIAware();
    const bool windowed = argc > 1 && !lstrcmpA(argv[1], "--windowed");
    const bool cursorOnly = argc > 1 && !lstrcmpA(argv[1], "--cursor-only");
    const DWORD start = GetTickCount();
    RECT previous{};
    int stable = 0;
    int changes = 0;
    while (GetTickCount() - start < 30000) {
        Sleep(250);
        HWND window = paintFrame();
        if (!window) continue;
        // The native helper needs the X window even if no resizing is needed.
        HANDLE xid = GetPropA(window, "__wine_x11_whole_window");
        if (!xid) continue;
        if (cursorOnly || IsIconic(window)) {
            std::printf("%p\n", xid);
            return 0;
        }
        // Paint shows a temporary 800x600 frame while loading its workspace.
        // Wait for the UI thread and avoid interrupting dialogs or strokes.
        if (!IsWindowEnabled(window) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)
            || !SendMessageTimeoutA(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 150, nullptr)) {
            stable = 0;
            continue;
        }
        const DWORD style = GetWindowLongA(window, GWL_STYLE);
        if ((style & WS_CAPTION) != WS_CAPTION || !(style & WS_THICKFRAME)) return 0;
        if (windowed && IsZoomed(window)) {
            if (++changes > 4) return 1;
            ShowWindowAsync(window, SW_RESTORE);
            stable = 0;
            continue;
        }
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        RECT rect{};
        if (!GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &info)
            || !GetWindowRect(window, &rect)) return 1;
        // On KDE a restored frame can still fill the area above the panel.
        const RECT &work = info.rcWork;
        if (IsZoomed(window) || (!fillsArea(rect, info.rcMonitor) && !fillsArea(rect, work))) {
            if (!EqualRect(&rect, &previous)) stable = 0;
            previous = rect;
            if (++stable < 4) continue;
            std::printf("%p\n", xid);
            return 0;
        }
        stable = 0;
        int w = work.right - work.left, h = work.bottom - work.top;
        if (w <= 0 || h <= 0 || ++changes > 4) return 1;
        if (!SetWindowPos(window, nullptr, work.left + w / 20, work.top + h / 20,
                          w * 9 / 10, h * 9 / 10, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) return 1;
        // SetWindowPos is asynchronous. Check the actual result on the next poll.
    }
    return 2;
}
