"""Exercise the actual private driver's packet conversion without an X server."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class PenPackets(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc") and Path("/usr/include/X11/extensions/XInput2.h").is_file(),
                         "requires a C compiler and XInput2 headers")
    def test_sparse_axes_button_order_and_focus(self):
        with tempfile.TemporaryDirectory() as work:
            binary = Path(work) / "packets"
            include = Path(__file__).resolve().parents[1] / "bridge"
            subprocess.run(["cc", "-I", str(include), "-x", "c", "-", "-ldl", "-o", str(binary)],
                           input=HARNESS, text=True, check=True)
            subprocess.run([binary], check=True, timeout=5)


HARNESS = r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <X11/Xlib.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XInput2.h>

typedef int BOOL;
typedef int HWND;
#define TRUE 1
#define FALSE 0
static int foreground = 42, button_state[12], moves, buttons;
static int motion_type = 71, button_press_type = 69, button_release_type = 70;
static void *xinput_handle;
static HWND NtUserGetForegroundWindow(void) { return foreground; }
static int NtUserGetWindowThread(HWND h, void *p) {return h == 42 || h == 43 ? 5 : 6;}
static int GetCurrentThreadId(void) {return 5;}
typedef unsigned DWORD, UINT;
typedef struct {int x,y;} POINT;
typedef struct {int left,top,right,bottom;} RECT;
#define MOUSEEVENTF_LEFTDOWN 2
#define MOUSEEVENTF_LEFTUP 4
#define MOUSEEVENTF_ABSOLUTE 32768
static int NtUserGetWindowRect(HWND h, RECT *r, int dpi) {
    *r = (RECT){0,0,1920,1080};
    return 1;
}
static int supplied[11], sent;
static POINT expected = {70,50};
static void bridge_count(int i) {supplied[i]++;}
static DWORD EVENT_x11_time_to_win32_time(DWORD t) {return t;}
static void send_mouse_input(HWND h, POINT pos, UINT flags, UINT data, UINT time, void *raw) {
    assert(h == 42);
    if (flags & MOUSEEVENTF_ABSOLUTE) {
        assert(pos.x == expected.x && pos.y == expected.y);
        assert(flags == (MOUSEEVENTF_ABSOLUTE | (sent % 2 ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN)));
    } else {
        assert(flags == MOUSEEVENTF_LEFTUP && sent % 2 && !pos.x && !pos.y);
    }
    ++sent;
}
#include "wintab_click.h"
static struct {struct {int axMax;} X,Y;} gSysDevice = {{262143},{262143}};
static POINT root_to_virtual_screen(int x, int y) {return (POINT){x,y};}
#undef DefaultScreen
#undef DisplayWidth
#undef DisplayHeight
#define DefaultScreen(d) 0
#define DisplayWidth(d,s) 1920
#define DisplayHeight(d,s) 1080
#include "wintab_pointer.h"
static void test_clicks(void) {
    POINT p = {70,50};
    for (unsigned i=1;i<=20000;i+=2) {
        bridge_tip(42,p,i,TRUE);
        assert(!bridge_native_click(i,TRUE));
        bridge_flush_click();
        bridge_tip(42,p,i+1,FALSE);
        assert(!bridge_native_click(i+1,FALSE));
        bridge_flush_click();
    }
    assert(sent == 0);
    for (unsigned i=20001;i<=40000;i+=2) {
        bridge_tip(42,p,i,TRUE);
        bridge_tip(42,p,i+1,FALSE);
        bridge_flush_click();
        assert(bridge_native_click(i,TRUE));
        assert(bridge_native_click(i+1,FALSE));
    }
    assert(supplied[8] == 10000 && supplied[9] == 10000 && sent == 20000);
    assert(!bridge_native_click(40001,TRUE));
    bridge_tip(42,p,40001,TRUE);
    bridge_flush_click();
    bridge_tip(42,p,40002,FALSE);
    assert(!bridge_native_click(40002,FALSE));
    assert(sent == 20000);
    bridge_tip(42,p,40003,TRUE);
    bridge_flush_click();
    foreground = 43;
    bridge_tip(43,p,40004,FALSE);
    bridge_flush_click();
    assert(sent == 20002);
    foreground = 7;
    bridge_tip(7,p,40005,TRUE);
    bridge_flush_click();
    foreground = 42;
    bridge_tip(42,(POINT){-5,10},40006,TRUE);
    bridge_flush_click();
    assert(sent == 20002);
    /* Replay the loss of all 18 ordinary clicks. Check the center and
     * bottom-right edge of the mirrored desktop without moving a cursor. */
    for (int i=0;i<18;i++) {
        int axes[2] = {i % 2 ? 262143 : 131072, i % 2 ? 262143 : 131072};
        expected = i % 2 ? (POINT){1919,1079} : (POINT){960,540};
        XIRawEvent raw = {.evtype=XI_RawButtonPress, .time=41000+2*i};
        bridge_pointer(&raw,42,axes);
        bridge_flush_click();
        raw.evtype = XI_RawButtonRelease;
        raw.time++;
        bridge_pointer(&raw,42,axes);
        bridge_flush_click();
    }
    assert(sent == 20038);
    expected = (POINT){0,1};
}
static int values[6];
static void motion_event(HWND owner, XEvent *event)
{
    XDeviceMotionEvent *m = (XDeviceMotionEvent *)event;
    assert(owner == 42 && m->deviceid == 10 && m->axes_count == 6);
    memcpy(values, m->axis_data, sizeof(values));
    ++moves;
}
static void tablet_button(HWND owner, XEvent *event, BOOL query)
{
    XDeviceButtonEvent *b = (XDeviceButtonEvent *)event;
    assert(owner == 42 && !query && b->deviceid == 10);
    if (b->button == 3) {
        assert(button_state[1] == (b->type == button_press_type ? 5 : 1));
        return;
    }
    assert(b->button == 1);
    assert(b->axis_data[0] == 123 && b->axis_data[1] == 456);
    assert(button_state[1] == (b->type == button_press_type ? 1 : 0));
    if (b->type == button_release_type) assert(!b->axis_data[2]);
    ++buttons;
}
#include "wintab_device.h"
#include "wintab_xi2.h"

int main(void)
{
    test_clicks();
    XDeviceInfo device = {.name="xwayland-tablet stylus:11"};
    setenv("CSP_BRIDGE_XI2", "0", 1);
    assert(!bridge_is_pen(&device));
    setenv("CSP_BRIDGE_XI2", "1", 1);
    assert(bridge_is_pen(&device));
    device.name = "xwayland-tablet eraser:11";
    assert(!bridge_is_pen(&device));
    device.name = "xwayland-pointer:11";
    assert(!bridge_is_pen(&device));
    double axes[6] = {123,456,0,-10,11,0};
    unsigned char mask = 31;
    XIRawEvent raw = {.deviceid=10, .detail=1, .valuators={1, &mask, axes}};
    XGenericEventCookie cookie = {.evtype=XI_RawMotion, .data=&raw};
    assert(!bridge_pen_event(&cookie));
    bridge_pen.owner = 42;
    bridge_pen.device = 10;
    bridge_pen.cursor = 1;
    raw.deviceid = 2;
    assert(!bridge_pen_event(&cookie));
    raw.deviceid = 10;
    assert(bridge_pen_event(&cookie) && moves == 1);
    mask = 0;
    cookie.evtype = raw.evtype = XI_RawButtonPress;
    assert(bridge_pen_event(&cookie));
    raw.detail = 3;
    assert(bridge_pen_event(&cookie));
    cookie.evtype = raw.evtype = XI_RawButtonRelease;
    assert(bridge_pen_event(&cookie));
    raw.detail = 1;
    cookie.evtype = XI_RawMotion;
    mask = 4;
    for (int p = 1; p <= 65535; ++p) {
        axes[0] = p;
        assert(bridge_pen_event(&cookie));
        assert(values[0] == 123 && values[1] == 456 && values[2] == p);
        assert(values[3] == -10 && values[4] == 11);
    }
    cookie.evtype = raw.evtype = XI_RawButtonRelease;
    mask = 0;
    assert(bridge_pen_event(&cookie) && buttons == 2);
    /* A focus change followed by motion invalidates the coordinates.
     * The paired release must still reach Paint exactly once. */
    cookie.evtype = raw.evtype = XI_RawButtonPress;
    bridge_flush_click();
    assert(sent == 20040);
    assert(bridge_pen_event(&cookie) && buttons == 3);
    bridge_flush_click();
    assert(sent == 20041 && bridge_click.pressed == 42);
    foreground = 7;
    cookie.evtype = raw.evtype = XI_RawMotion;
    assert(bridge_pen_event(&cookie));
    cookie.evtype = raw.evtype = XI_RawButtonRelease;
    raw.time = 42000;
    assert(bridge_pen_event(&cookie) && buttons == 3 && button_state[1] == 0);
    bridge_flush_click();
    assert(sent == 20042 && !bridge_click.pressed);
    assert(bridge_native_click(42000,FALSE));
    /* Repeat with focus returning before lift and with the ordinary
     * release arriving before the end of the X event batch. */
    foreground = 42;
    mask = 3;
    axes[0] = 123;
    cookie.evtype = raw.evtype = XI_RawMotion;
    assert(bridge_pen_event(&cookie));
    mask = 0;
    raw.time = 42001;
    cookie.evtype = raw.evtype = XI_RawButtonPress;
    assert(bridge_pen_event(&cookie));
    assert(!bridge_native_click(raw.time,TRUE));
    foreground = 7;
    cookie.evtype = raw.evtype = XI_RawMotion;
    assert(bridge_pen_event(&cookie));
    foreground = 42;
    raw.time = 42002;
    cookie.evtype = raw.evtype = XI_RawButtonRelease;
    assert(bridge_pen_event(&cookie));
    assert(!bridge_click.pressed && bridge_click.pending.target == 42);
    assert(!bridge_native_click(raw.time,FALSE));
    bridge_flush_click();
    assert(sent == 20042);
    /* A release that started outside Paint must not generate a click. */
    foreground = 7;
    raw.time++;
    assert(bridge_pen_event(&cookie));
    bridge_flush_click();
    assert(sent == 20042);
    cookie.evtype = XI_RawMotion;
    mask = 31;
    assert(bridge_pen_event(&cookie) && moves == 65537);
    foreground = 42;
    mask = 4;
    axes[0] = 1234;
    assert(bridge_pen_event(&cookie) && moves == 65537);
    mask = 3;
    assert(bridge_pen_event(&cookie) && moves == 65538);
    assert(values[2] == 1234);
    foreground = 43;
    mask = 4;
    assert(bridge_pen_event(&cookie) && moves == 65538);
    assert(supplied[10] == 1);
    foreground = 42;
    mask = 3;
    assert(bridge_pen_event(&cookie) && moves == 65539 && !values[2]);
    return 0;
}
"""
