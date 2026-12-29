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

// Bridge up to 0.2.5 shrank Paint to 90% of the work area at every start.
// Paint remembers that size, but nobody chose it.
static bool shrunk(const RECT &rect, const RECT &work)
{
    const int w = work.right - work.left, h = work.bottom - work.top;
    return rect.left == work.left + w / 20 && rect.top == work.top + h / 20
           && rect.right - rect.left == w * 9 / 10 && rect.bottom - rect.top == h * 9 / 10;
}

int main(int argc, char **argv)
{
    SetProcessDPIAware();
    // Maximise a frame that is as large as the screen. Then Paint's own border
    // stays outside, the panel stays usable, and Restore Down has a use.
    const bool fill = argc > 1 && !lstrcmpA(argv[1], "--windowed");
    const bool cursorOnly = argc > 1 && !lstrcmpA(argv[1], "--cursor-only");
    const DWORD start = GetTickCount();
    RECT previous{};
    int stable = 0;
    int changes = 0;
    // Paint loads in an 800x600 frame, maximises it, and only then returns to
    // the size from last time. That can take a few seconds.
    const int settled = fill ? 24 : 4;
    while (GetTickCount() - start < 60000) {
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
        // Wait for the UI thread and avoid interrupting dialogues or strokes.
        if (!IsWindowEnabled(window) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)
            || !SendMessageTimeoutA(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 150, nullptr)) {
            stable = 0;
            continue;
        }
        const DWORD style = GetWindowLongA(window, GWL_STYLE);
        if ((style & WS_CAPTION) != WS_CAPTION || !(style & WS_THICKFRAME)) return 0;
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        RECT rect{};
        if (!GetMonitorInfoA(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &info)
            || !GetWindowRect(window, &rect)) return 1;
        const RECT &work = info.rcWork;
        if (!fill || IsZoomed(window)
            || (!fillsArea(rect, info.rcMonitor) && !fillsArea(rect, work) && !shrunk(rect, work))) {
            if (!EqualRect(&rect, &previous)) stable = 0;
            previous = rect;
            if (++stable < settled) continue;
            std::printf("%p\n", xid);
            return 0;
        }
        stable = 0;
        if (++changes > 4) return 1;
        // This is asynchronous. The next poll checks the actual result.
        ShowWindowAsync(window, SW_MAXIMIZE);
    }
    return 2;
}
