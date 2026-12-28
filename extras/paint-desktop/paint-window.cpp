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

int main(int argc, char **)
{
    SetProcessDPIAware();
    for (int attempt = 0; attempt < 120; ++attempt) {
        Sleep(250);
        HWND window = paintFrame();
        if (!window) continue;
        // The native helper needs the X window even if no resizing is needed.
        HANDLE xid = GetPropA(window, "__wine_x11_whole_window");
        if (!xid) continue;
        // The Bridge passes an argument when a movable frame is requested.
        // Leave the standalone cursor helper's previous behavior intact.
        if (argc > 1 && IsZoomed(window) && !IsIconic(window)) {
            if (!IsWindowEnabled(window) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) continue;
            ShowWindowAsync(window, SW_RESTORE);
            continue;
        }
        if (IsIconic(window) || IsZoomed(window)) {
            std::printf("%p\n", xid);
            return 0;
        }
        const DWORD style = GetWindowLongA(window, GWL_STYLE);
        if ((style & WS_CAPTION) != WS_CAPTION || !(style & WS_THICKFRAME)) return 0;
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        RECT rect{};
        if (!GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &info)
            || !GetWindowRect(window, &rect)) return 1;
        if (!EqualRect(&rect, &info.rcMonitor)) {
            std::printf("%p\n", xid);
            return 0;
        }
        // Never interrupt a drag, a pen stroke, or a startup dialog.
        if (!IsWindowEnabled(window) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) continue;
        const RECT &work = info.rcWork;
        int w = work.right - work.left, h = work.bottom - work.top;
        if (w <= 0 || h <= 0) return 1;
        if (!SetWindowPos(window, nullptr, work.left + w / 20, work.top + h / 20,
                          w * 9 / 10, h * 9 / 10, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS)) return 1;
        std::printf("%p\n", xid);
        return 0;
    }
    return 2;
}
