/* What the patched parts of winex11.drv know about each other.
 * wintab.c sees the raw XInput2 events, mouse.c the ordinary clicks. */
#ifndef BRIDGE_SHARED_H
#define BRIDGE_SHARED_H

#define BRIDGE_BUTTONS 3    /* left, middle and right, by their X numbers 1 to 3 */
#define BRIDGE_PENS 4       /* stylus and eraser of two seats */
#define BRIDGE_MOUSE BRIDGE_PENS    /* A source is the index of a pen, or this. */

/* Order and meaning match DriverFields in diagnostics.cpp. Only append. */
enum bridge_counter
{
    COUNT_MOTION, COUNT_PRESSURE, COUNT_TIP_DOWN, COUNT_TIP_UP, COUNT_READ, COUNT_ATTACH,
    COUNT_POINTER_DOWN, COUNT_POINTER_UP, COUNT_RECOVERED_DOWN, COUNT_RECOVERED_UP,
    COUNT_OTHER_WINDOW, COUNT_LOST_RELEASE, COUNT_MOUSE_RECOVERED, BRIDGE_COUNTERS
};

/* wintab.c */
void bridge_count(enum bridge_counter item);
BOOL bridge_xi2_event(XGenericEventCookie *cookie);
void bridge_batch_end(void);
unsigned int bridge_lost_buttons(void);     /* held by a pen for the X server, but not really */
unsigned int bridge_held_buttons(void);     /* held by a pen for the X server */

/* mouse.c. A position is a fraction of the X screen, or NULL if unknown. */
HWND bridge_window_at(const double *position);
void bridge_button(unsigned int source, unsigned int button, BOOL down, DWORD time, const double *position);
void bridge_button_lost(unsigned int source, unsigned int button, DWORD time);
void bridge_flush_click(void);

#endif
