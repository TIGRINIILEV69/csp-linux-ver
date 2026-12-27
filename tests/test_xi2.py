"""Exercise the private driver's C code with a scripted X server and Wine.

This runs in a second and needs only a C compiler and the XInput2 headers.
tests/test_rig.py runs the same code inside real Wine and Xwayland."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

BRIDGE = Path(__file__).resolve().parents[1] / "bridge"


@unittest.skipUnless(shutil.which("cc") and Path("/usr/include/X11/extensions/XInput2.h").is_file(),
                     "requires a C compiler and XInput2 headers")
class PenDriver(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(work.cleanup)
        cls.binary = Path(work.name) / "driver"
        subprocess.run(["cc", "-Wall", "-Werror", "-Wno-unused-function", "-fsanitize=undefined",
                        "-fno-sanitize-recover", "-I", str(BRIDGE), "-x", "c", "-", "-rdynamic", "-ldl", "-lm",
                        "-o", str(cls.binary)], input=HARNESS, text=True, check=True)

    def scenario(self, name):
        run = subprocess.run([self.binary, name], timeout=10, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)


def _add(name):
    setattr(PenDriver, "test_" + name, lambda self: self.scenario(name))


for _name in ("device_names", "pressure_and_sparse_axes", "ordinary_clicks_pass_once", "missing_clicks_are_supplied",
              "native_event_first", "late_twins_of_many_taps", "window_under_the_pen", "contexts",
              "stroke_keeps_its_window", "lost_release", "release_in_the_next_frame", "zero_pressure_drag",
              "hover_after_a_silent_release", "mouse_while_drawing", "mouse_after_the_pen", "pen_after_the_mouse",
              "click_in_two_batches", "ordinary_event_a_moment_later", "click_elsewhere",
              "ordinary_events_after_the_release", "tablet_unplugged_while_drawing", "click_hidden_by_the_pen",
              "eraser_and_pen", "closed_window", "layout_change"):
    _add(_name)

HARNESS = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XInput2.h>

/* Wine */
typedef int BOOL, HWND;
typedef unsigned int DWORD, UINT;
typedef struct {int x, y;} POINT;
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
enum {LEFTDOWN = 2, LEFTUP = 4, RIGHTDOWN = 8, RIGHTUP = 16, MIDDLEDOWN = 32, MIDDLEUP = 64};
#define MOUSEEVENTF_ABSOLUTE 32768
static const UINT button_down_flags[] = {LEFTDOWN, MIDDLEDOWN, RIGHTDOWN}, button_up_flags[] = {LEFTUP, MIDDLEUP, RIGHTUP};
struct x11drv_win_data {int unused;};
static struct x11drv_thread_data {Display *display; Window clip_window; int xinput2_pointer;} thread = {NULL, 0, 2};
static struct x11drv_thread_data *x11drv_thread_data(void) {return &thread;}
static struct x11drv_win_data *get_win_data(HWND h) {return NULL;}
static void release_win_data(struct x11drv_win_data *d) {}
static void window_set_user_time(struct x11drv_win_data *d, Time t, BOOL init) {}
static DWORD EVENT_x11_time_to_win32_time(Time t) {return t;}
static void X11DRV_expect_error(Display *d, int (*f)(Display *, XErrorEvent *, void *), void *arg) {}
static int X11DRV_check_error(void) {return 0;}
static POINT root_to_virtual_screen(int x, int y) {return (POINT){x, y};}
static BOOL clipping_cursor;
static XContext winContext;

/* Windows: 42 canvas, 43 palette on top of it, 7 another application on top of both. */
enum {CANVAS = 42, PALETTE = 43, OTHER = 7};
static int foreground = CANVAS, disabled, closed, screen_width = 1920;
static HWND NtUserGetForegroundWindow(void) {return foreground;}
static int GetCurrentThreadId(void) {return 5;}
static int NtUserGetWindowThread(HWND h, void *p) {return h && h != closed && (h == CANVAS || h == PALETTE) ? 5 : 6;}
static BOOL NtUserIsWindow(HWND h) {return h && h != closed;}
static BOOL NtUserIsWindowEnabled(HWND h) {return h != disabled;}

/* X server */
static int pointer_x, pointer_y, round_trips, ungrabbed;
static Window window_at(int x, int y) {
    if (x >= 1500 && x < 1600 && y >= 800) return OTHER;
    if (x >= 1000 && x < 1200 && y >= 200 && y < 500 && closed != PALETTE) return PALETTE;
    return CANVAS;
}
#undef DefaultRootWindow
#define DefaultRootWindow(d) 1
/* libX11 is not linked. These take its place. X ids differ from HWNDs. */
Bool XTranslateCoordinates(Display *d, Window from, Window to, int x, int y, int *dx, int *dy, Window *child) {
    ++round_trips;
    *child = to == 1 ? window_at(x, y) + 100 : None;
    return True;
}
int XFindContext(Display *d, XID window, XContext c, XPointer *hwnd) {
    assert(c == winContext);
    if (window == OTHER + 100) return XCNOENT;
    *(HWND *)hwnd = window - 100;
    return 0;
}
Status XGetGeometry(Display *d, Drawable w, Window *r, int *x, int *y, unsigned *width, unsigned *height,
                    unsigned *border, unsigned *depth) {
    ++round_trips;
    *width = screen_width;
    *height = 1080;
    return 1;
}
Bool XQueryPointer(Display *d, Window w, Window *r, Window *c, int *x, int *y, int *dx, int *dy, unsigned *mask) {
    ++round_trips;
    *x = pointer_x;
    *y = pointer_y;
    return True;
}
int XUngrabPointer(Display *d, Time t) {return ++ungrabbed;}
static int selections;
Status XISelectEvents(Display *d, Window w, XIEventMask *masks, int count) {selections += count; return Success;}
static void *xinput_handle;

/* What the application receives, as text: "D42@300,400 " */
static char out[1 << 20], packets_out[1 << 20];
static void send_mouse_input(HWND h, POINT pos, UINT flags, UINT data, UINT time, void *raw) {
    static const char *names[] = {[LEFTDOWN] = "D", [LEFTUP] = "U", [RIGHTDOWN] = "RD", [RIGHTUP] = "RU"};
    char *end = out + strlen(out);
    if (flags & MOUSEEVENTF_ABSOLUTE) sprintf(end, "%s%d@%d,%d ", names[flags & 0xfff], h, pos.x, pos.y);
    else sprintf(end, "%s%d ", names[flags], h);
}
static struct {struct {int axMax;} X, Y;} gSysDevice = {{262143}, {262143}};
static int button_state[12], motion_type = 71, button_press_type = 69, button_release_type = 70;
static int last_axes[6];
static BOOL motion_event(HWND h, XEvent *e) {
    XDeviceMotionEvent *m = (XDeviceMotionEvent *)e;
    int cursor = m->deviceid == 10 ? 1 : 2;
    assert(m->axes_count == 6 && e->type == motion_type);
    memcpy(last_axes, m->axis_data, sizeof(last_axes));
    sprintf(packets_out + strlen(packets_out), "m%d:%x/%d ", h, button_state[cursor], m->axis_data[2]);
    return TRUE;
}
static BOOL tablet_button(HWND h, XEvent *e, BOOL query) {
    XDeviceButtonEvent *b = (XDeviceButtonEvent *)e;
    assert(b->axes_count == 6 && !query);
    sprintf(packets_out + strlen(packets_out), "%c%d:%x/%d ", e->type == button_press_type ? 'p' : 'r', h,
            button_state[b->deviceid == 10 ? 1 : 2], b->axis_data[2]);
    return TRUE;
}

#include "wintab_shared.h"
static int counts[BRIDGE_COUNTERS];
void bridge_count(enum bridge_counter item) {++counts[item];}
#include "wintab_click.h"
#include "wintab_device.h"
#include "wintab_xi2.h"

/* Script */
#define STYLUS 10
#define ERASER 11
#define MOUSE 6
static DWORD now = 1000;
static double wire(int pixel, int size) {return pixel * 262144.0 / size;}
static BOOL raw(int device, int source, int type, int detail, int mask, double *values) {
    unsigned char bits = mask;
    XIRawEvent e = {.evtype = type, .time = now, .deviceid = device, .sourceid = source, .detail = detail,
                    .valuators = {1, &bits, values}};
    XGenericEventCookie cookie = {.evtype = type, .data = &e};
    return bridge_xi2_event(&cookie);
}
static void motion(int device, int x, int y, int pressure, int tilt) {
    double values[6] = {wire(x, screen_width), wire(y, 1080), pressure, tilt, -tilt, 0};
    assert(raw(device, device, XI_RawMotion, 0, 63, values));
    pointer_x = x;
    pointer_y = y;
}
/* A transition. The master repeats it. The ordinary event may follow. */
static void button(int device, int number, BOOL down, BOOL ordinary) {
    int type = down ? XI_RawButtonPress : XI_RawButtonRelease;
    if (device != MOUSE) assert(raw(device, device, type, number, 0, NULL));
    else assert(!raw(MOUSE, MOUSE, type, number, 0, NULL));
    assert(raw(2, device, type, number, 0, NULL));
    if (ordinary && !bridge_native_click(window_at(pointer_x, pointer_y), number, down, now))
        sprintf(out + strlen(out), "%s%s%d ", number == 3 ? "R" : "", down ? "d" : "u", (int)window_at(pointer_x, pointer_y));
}
static void mouse_move(int x, int y) {
    XIDeviceChangedEvent c = {.evtype = XI_DeviceChanged, .deviceid = 2, .sourceid = MOUSE, .reason = XISlaveSwitch, .time = now};
    XGenericEventCookie cookie = {.evtype = XI_DeviceChanged, .data = &c};
    assert(!bridge_xi2_event(&cookie));     /* Wine handles this one, too. */
    pointer_x = x;
    pointer_y = y;
    bridge_pointer_moved((POINT){x, y});
}
static void batch(int ms) {bridge_batch_end(); now += ms;}
static void left(int device, int x, int y) {motion(device, x, y, 0, 0);}  /* proximity out */
static void check(const char *expected, int line) {
    if (strcmp(out, expected)) {
        fprintf(stderr, "line %d\nexpected %s\n     got %s\n", line, expected, out);
        exit(1);
    }
    out[0] = 0;
}
static void check_packets(const char *expected, int line) {
    if (strcmp(packets_out, expected)) {
        fprintf(stderr, "line %d\nexpected packets %s\n             got %s\n", line, expected, packets_out);
        exit(1);
    }
    packets_out[0] = 0;
}
#define EXPECT(s) check(s, __LINE__)
#define PACKETS(s) check_packets(s, __LINE__)
static void attach(HWND owner) {
    XDeviceInfo stylus = {.id = STYLUS, .name = "xwayland-tablet stylus:11"}, eraser = {.id = ERASER, .name = "xwayland-tablet eraser:11"};
    assert(bridge_select_pen(NULL, &stylus, owner, 1) && bridge_select_pen(NULL, &eraser, owner, 2));
}

static void device_names(void) {
    XDeviceInfo device = {.id = 9, .name = "xwayland-tablet stylus:11"};
    setenv("CSP_BRIDGE_XI2", "0", 1);
    assert(!bridge_is_pen(&device));
    setenv("CSP_BRIDGE_XI2", "1", 1);
    assert(bridge_is_pen(&device));
    device.name = "xwayland-tablet eraser:11";
    assert(bridge_is_pen(&device));
    device.name = "xwayland-tablet cursor:11";
    assert(!bridge_is_pen(&device) && !bridge_select_pen(NULL, &device, CANVAS, 0));
    device.name = "xwayland-pointer:11";
    assert(!bridge_is_pen(&device));
    device.name = NULL;
    assert(!bridge_is_pen(&device));
    assert(selections == 4);        /* two pens, each with the mouse */
}
static void pressure_and_sparse_axes(void) {
    double value;
    motion(STYLUS, 300, 400, 1, 12);
    button(STYLUS, 1, TRUE, TRUE);
    for (int p = 1; p <= 65535; ++p) {
        value = p;
        assert(raw(STYLUS, STYLUS, XI_RawMotion, 0, 4, &value));    /* pressure only */
        assert(last_axes[2] == p && last_axes[0] == (int)wire(300, 1920) && last_axes[3] == 12 && last_axes[4] == -12);
        packets_out[0] = 0;
    }
    button(STYLUS, 1, FALSE, TRUE);
    PACKETS("r42:0/0 ");
    batch(1);
    EXPECT("d42 u42 ");
    assert(!round_trips);           /* The usual path never waits for the server. */
}
static void ordinary_clicks_pass_once(void) {
    for (int i = 0; i < 5000; ++i) {
        motion(STYLUS, 300, 400, 9, 12);
        button(STYLUS, 1, TRUE, TRUE);
        batch(5);
        motion(STYLUS, 300, 400, 0, 12);
        button(STYLUS, 1, FALSE, TRUE);
        batch(5);
        EXPECT("d42 u42 ");
        button(MOUSE, 1, TRUE, TRUE);
        button(MOUSE, 1, FALSE, TRUE);
        batch(5);
        EXPECT("d42 u42 ");
    }
    assert(!round_trips && !counts[COUNT_RECOVERED_DOWN] && !counts[COUNT_MOUSE_RECOVERED] && !counts[COUNT_LOST_RELEASE]);
}
static void missing_clicks_are_supplied(void) {
    for (int i = 0; i < 1000; ++i) {
        int x = 1 + i, y = 1079 - i;
        if (x >= 1000) break;
        motion(STYLUS, x, y, 9, 12);
        button(STYLUS, 1, TRUE, FALSE);
        batch(5);
        button(STYLUS, 1, FALSE, FALSE);
        batch(5);
        char want[64];
        sprintf(want, "D42@%d,%d U42@%d,%d ", x, y, x, y);
        EXPECT(want);
    }
    motion(STYLUS, 1919, 1079, 9, 12);
    button(STYLUS, 3, TRUE, FALSE);
    batch(5);
    EXPECT("RD42@1919,1079 ");
}
static void native_event_first(void) {
    motion(STYLUS, 300, 400, 9, 12);
    assert(!bridge_native_click(CANVAS, 1, TRUE, now));
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    EXPECT("");
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("U42@300,400 ");
}
static void late_twins_of_many_taps(void) {
    DWORD start = now;
    for (int i = 0; i < 8; ++i) {
        motion(STYLUS, 300, 400, 9, 12);
        button(STYLUS, 1, TRUE, FALSE);
        ++now;
        button(STYLUS, 1, FALSE, FALSE);
        batch(1);
    }
    EXPECT("D42@300,400 U42@300,400 D42@300,400 U42@300,400 D42@300,400 U42@300,400 D42@300,400 U42@300,400 "
           "D42@300,400 U42@300,400 D42@300,400 U42@300,400 D42@300,400 U42@300,400 D42@300,400 U42@300,400 ");
    for (int i = 0; i < 16; ++i) assert(bridge_native_click(CANVAS, 1, !(i & 1), start + i));
    for (int i = 0; i < 16; ++i) assert(!bridge_native_click(CANVAS, 1, !(i & 1), start + i));  /* once each */
}
static void window_under_the_pen(void) {
    motion(STYLUS, 1100, 300, 9, 12);           /* a palette button over the foreground canvas */
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("D43@1100,300 U43@1100,300 ");
    motion(STYLUS, 1550, 900, 9, 12);           /* another application over the canvas */
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("");
}
static void contexts(void) {
    attach(PALETTE);
    motion(STYLUS, 300, 400, 0, 12);
    foreground = PALETTE;
    motion(STYLUS, 1100, 300, 0, 12);
    PACKETS("m42:0/0 m43:0/0 ");
    closed = PALETTE;
    foreground = CANVAS;
    bridge_add_owner(99);
    assert(!bridge_owns(PALETTE) && bridge_owns(CANVAS));
    for (int i = 100; i < 140; ++i) bridge_add_owner(i);    /* bounded */
    assert(bridge.owners <= ARRAY_SIZE(bridge.owner) && !bridge_owns(0) && bridge_owns(139));
}
static void stroke_keeps_its_window(void) {
    foreground = PALETTE;
    motion(STYLUS, 300, 400, 7, 12);            /* hovering over an inactive canvas */
    PACKETS("");
    assert(counts[COUNT_OTHER_WINDOW] == 1);
    button(STYLUS, 1, TRUE, TRUE);
    motion(STYLUS, 301, 400, 8, 12);
    foreground = OTHER;
    motion(STYLUS, 302, 400, 9, 12);
    button(STYLUS, 1, FALSE, TRUE);
    PACKETS("p42:1/7 m42:1/8 m42:1/9 r42:0/0 ");
    motion(STYLUS, 303, 400, 0, 12);
    PACKETS("");
    foreground = PALETTE;                       /* The palette itself gets no packets. */
    motion(STYLUS, 1100, 300, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    foreground = CANVAS;
    motion(STYLUS, 1101, 300, 8, 12);
    button(STYLUS, 1, FALSE, TRUE);
    PACKETS("");
    foreground = PALETTE;
    disabled = CANVAS;                          /* A dialog is open. */
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    PACKETS("");
}
static void lost_release(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    left(STYLUS, 300, 400);
    batch(200);
    EXPECT("d42 U42 ");
    PACKETS("m42:0/7 p42:1/7 m42:1/0 r42:0/0 ");
    assert(ungrabbed == 1 && bridge_lost_buttons() == 1 && counts[COUNT_LOST_RELEASE] == 1);
    motion(STYLUS, 310, 400, 0, 12);            /* back, hovering */
    PACKETS("m42:0/0 ");
    batch(5);
    motion(STYLUS, 320, 400, 5, 12);            /* a tap the server does not announce */
    PACKETS("p42:1/5 m42:1/5 ");
    batch(5);
    EXPECT("D42@320,400 ");
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    EXPECT("u42 ");
    PACKETS("r42:0/0 ");
    assert(!bridge_lost_buttons());
}
static void release_in_the_next_frame(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    left(STYLUS, 300, 400);                     /* KWin: out, in, up */
    motion(STYLUS, 300, 400, 0, 0);
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    EXPECT("d42 u42 ");
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    left(STYLUS, 300, 400);                     /* The stroke goes on over a new surface. */
    motion(STYLUS, 301, 400, 7, 12);
    batch(5);
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    EXPECT("d42 u42 ");
    assert(!counts[COUNT_LOST_RELEASE]);
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    left(STYLUS, 300, 400);
    batch(5);                                   /* The same, split over two batches. */
    motion(STYLUS, 300, 400, 0, 0);
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    EXPECT("d42 U42 ");
}
static void zero_pressure_drag(void) {
    motion(STYLUS, 300, 400, 0, 12);
    button(STYLUS, 1, TRUE, TRUE);
    for (int i = 0; i < 100; ++i) {motion(STYLUS, 301 + i, 400, 0, 12); batch(10);}
    EXPECT("d42 ");
    button(STYLUS, 1, FALSE, TRUE);
    EXPECT("u42 ");
}
static void hover_after_a_silent_release(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    for (int i = 0; i < 5; ++i) {motion(STYLUS, 301 + i, 400, 0, 12); batch(10);}
    EXPECT("d42 ");                             /* A short dip is part of the stroke. */
    motion(STYLUS, 310, 400, 6, 12);
    batch(5);
    for (int i = 0; i < 20; ++i) {motion(STYLUS, 311 + i, 400, 0, 12); batch(10);}
    EXPECT("U42 ");
}
static void mouse_while_drawing(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    for (int i = 0; i < 100; ++i) {
        motion(STYLUS, 301 + i, 400, 7 + i, 12);
        now += 4;
        mouse_move(600 + i, 600);
        batch(4);
    }
    EXPECT("d42 ");
    button(STYLUS, 1, FALSE, TRUE);
    EXPECT("u42 ");
    assert(!counts[COUNT_LOST_RELEASE]);
}
static void mouse_after_the_pen(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(300);                                 /* Not a word since. */
    for (int x = 500; x < 520; x += 10) {       /* Two clicks in one batch keep their places. */
        mouse_move(x, 600);
        button(MOUSE, 1, TRUE, FALSE);
        ++now;
        button(MOUSE, 1, FALSE, FALSE);
        ++now;
    }
    batch(5);
    EXPECT("d42 U42 D42 U42 D42 U42 ");
    assert(counts[COUNT_MOUSE_RECOVERED] == 2);
    button(MOUSE, 3, TRUE, TRUE);               /* The right button was never blocked. */
    button(MOUSE, 3, FALSE, TRUE);
    batch(5);
    EXPECT("Rd42 Ru42 ");
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, FALSE);
    mouse_move(1100, 300);                      /* A drag from the canvas to the palette. */
    button(MOUSE, 1, FALSE, FALSE);
    batch(5);
    EXPECT("D42 U42 ");
    mouse_move(1499, 900);                      /* The pointer went on to another application. */
    pointer_x = 1550;
    button(MOUSE, 1, TRUE, FALSE);
    button(MOUSE, 1, FALSE, FALSE);
    batch(5);
    EXPECT("");
    button(STYLUS, 1, FALSE, TRUE);             /* The release arrives after all. */
    batch(5);
    EXPECT("");
    pointer_x = 500;
    button(MOUSE, 1, TRUE, TRUE);
    button(MOUSE, 1, FALSE, TRUE);
    batch(5);
    EXPECT("d42 u42 ");
}
static void pen_after_the_mouse(void) {
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, TRUE);
    batch(5);
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("d42 U42 D42@300,400 U42@300,400 ");
    button(MOUSE, 1, FALSE, TRUE);              /* The pointer returned. */
    batch(5);
    EXPECT("");
    button(MOUSE, 1, TRUE, TRUE);
    button(MOUSE, 1, FALSE, TRUE);
    EXPECT("d42 u42 ");
}
static void click_in_two_batches(void) {
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, FALSE);
    batch(0);                                   /* The ordinary event is still on its way. */
    assert(!bridge_native_click(CANVAS, 1, TRUE, now + 1));
    batch(5);
    motion(STYLUS, 300, 400, 7, 12);            /* The pointer left, and its release was dropped. */
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("U42 D42@300,400 U42@300,400 ");
}
/* Xwayland sometimes stamps the ordinary event a millisecond later. */
static void ordinary_event_a_moment_later(void) {
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, FALSE);
    assert(!bridge_native_click(CANVAS, 1, TRUE, now + 1));
    batch(5);
    motion(STYLUS, 300, 400, 7, 12);            /* The pointer left, and its release was dropped. */
    button(STYLUS, 1, TRUE, FALSE);
    batch(0);
    EXPECT("U42 D42@300,400 ");
    assert(bridge_native_click(CANVAS, 1, TRUE, now + 1));  /* a late twin of the supplied press */
    now += 5;
    button(STYLUS, 1, FALSE, FALSE);
    assert(!bridge_native_click(CANVAS, 1, FALSE, now + 1));
    batch(5);
    EXPECT("");                                 /* That was the ordinary release of the pen. */
}
/* A press for another application must not be taken for one of the next clicks. */
static void click_elsewhere(void) {
    mouse_move(1550, 900);
    button(MOUSE, 1, TRUE, FALSE);
    batch(50);
    button(MOUSE, 1, FALSE, FALSE);
    batch(50);
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, TRUE);
    button(MOUSE, 1, FALSE, TRUE);
    batch(5);
    EXPECT("d42 u42 d42 u42 ");
}
/* A window manager can hold back the ordinary events, but not the raw ones. */
static void ordinary_events_after_the_release(void) {
    DWORD start = now;
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, FALSE);
    batch(50);
    button(MOUSE, 1, FALSE, FALSE);
    batch(5);
    assert(!bridge_native_click(CANVAS, 1, TRUE, start));
    assert(!bridge_native_click(CANVAS, 1, FALSE, start + 50));
    batch(50);
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    button(STYLUS, 1, FALSE, TRUE);
    EXPECT("d42 u42 ");                         /* Nothing is left to release. */
}
/* The X server releases the buttons of a device that goes away. No raw event says so. */
static void tablet_unplugged_while_drawing(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(50);
    EXPECT("d42 ");
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, TRUE);
    batch(50);
    button(MOUSE, 1, FALSE, TRUE);
    batch(50);
    EXPECT("d42 u42 ");
}
static void click_hidden_by_the_pen(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(50);
    mouse_move(500, 600);
    button(MOUSE, 1, TRUE, FALSE);              /* The pen is drawing and holds the button. */
    batch(50);
    motion(STYLUS, 310, 400, 7, 12);
    button(STYLUS, 1, FALSE, FALSE);            /* Now the mouse holds it. */
    batch(50);
    EXPECT("d42 U42@310,400 ");
    button(MOUSE, 1, FALSE, TRUE);              /* The application never saw this press. */
    batch(5);
    EXPECT("");
    button(MOUSE, 1, TRUE, TRUE);
    button(MOUSE, 1, FALSE, TRUE);
    EXPECT("d42 u42 ");
}
static void eraser_and_pen(void) {
    motion(STYLUS, 300, 400, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    motion(ERASER, 350, 400, 6, 12);            /* Turned over. The release was dropped. */
    button(ERASER, 1, TRUE, FALSE);
    batch(5);
    EXPECT("d42 U42 D42@350,400 ");
    button(ERASER, 1, FALSE, FALSE);
    batch(5);
    EXPECT("U42@350,400 ");
    button(STYLUS, 1, FALSE, TRUE);
    batch(5);
    EXPECT("");
    PACKETS("m42:0/7 p42:1/7 m42:0/6 r42:0/0 p42:1/6 r42:0/0 ");
}
static void closed_window(void) {
    motion(STYLUS, 1100, 300, 7, 12);
    button(STYLUS, 1, TRUE, TRUE);
    batch(5);
    closed = PALETTE;                           /* It closed on the press. */
    button(STYLUS, 1, FALSE, FALSE);
    batch(5);
    EXPECT("d43 U0@1100,300 ");
}
static void layout_change(void) {
    screen_width = 3840;
    motion(STYLUS, 3000, 400, 7, 12);
    button(STYLUS, 1, TRUE, FALSE);
    batch(5);
    EXPECT("D42@3000,400 ");
}

int main(int argc, char **argv) {
    xinput_handle = dlopen(NULL, RTLD_NOW);
    setenv("CSP_BRIDGE_XI2", "1", 1);
    assert(!raw(STYLUS, STYLUS, XI_RawMotion, 0, 0, NULL));     /* idle without a context */
    attach(CANVAS);
#define RUN(f) if (!strcmp(argv[1], #f)) {f(); return 0;}
    RUN(device_names) RUN(pressure_and_sparse_axes) RUN(ordinary_clicks_pass_once) RUN(missing_clicks_are_supplied)
    RUN(native_event_first) RUN(late_twins_of_many_taps) RUN(window_under_the_pen) RUN(contexts)
    RUN(stroke_keeps_its_window) RUN(lost_release) RUN(release_in_the_next_frame) RUN(zero_pressure_drag)
    RUN(hover_after_a_silent_release) RUN(mouse_while_drawing) RUN(mouse_after_the_pen) RUN(pen_after_the_mouse)
    RUN(click_in_two_batches) RUN(ordinary_event_a_moment_later) RUN(click_elsewhere) RUN(ordinary_events_after_the_release)
    RUN(tablet_unplugged_while_drawing) RUN(click_hidden_by_the_pen)
    RUN(eraser_and_pen) RUN(closed_window) RUN(layout_change)
    return 3;
}
"""
