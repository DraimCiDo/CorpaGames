#include "../src/core/launch/wine_error_probe.cpp"
#include <cstdio>
#include <unistd.h>
using namespace arachnel::core;
namespace {
Window raceTarget = None;
bool injected = false;
int forwarded = 0;
int countError(Display*, XErrorEvent*) { ++forwarded; return 0; }
Window destroyedWindow(Display* dpy)
{
    const auto window = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 16, 16, 0, 0, 0);
    XDestroyWindow(dpy, window);
    XSync(dpy, False);
    return window;
}
}
extern "C" int __real_XGetWindowProperty(Display*, Window, Atom, long, long, Bool, Atom,
    Atom*, int*, unsigned long*, unsigned long*, unsigned char**);
extern "C" int __wrap_XGetWindowProperty(Display* dpy, Window window, Atom property,
    long offset, long length, Bool remove, Atom type, Atom* actualType, int* format,
    unsigned long* count, unsigned long* after, unsigned char** data)
{
    if (window == raceTarget && raceTarget != None) {
        XDestroyWindow(dpy, window);
        XSync(dpy, False);
        raceTarget = None;
        injected = true;
    }
    return __real_XGetWindowProperty(dpy, window, property, offset, length, remove, type,
        actualType, format, count, after, data);
}
int main()
{
    Display* dpy = XOpenDisplay(nullptr);
    Display* other = XOpenDisplay(nullptr);
    if (!dpy || !other) return 1;
    const auto stale = destroyedWindow(dpy);
    const auto otherStale = destroyedWindow(other);
    const Atom pid = XInternAtom(dpy, "_NET_WM_PID", False);
    // Use the default fatal handler first: the old probe exits on this stale window.
    {
        ScopedX11ProbeErrors errors(dpy);
        if (windowPid(dpy, stale, pid) != 0) return 2;
        if (!windowTitle(dpy, stale, None).isEmpty()) return 3;
        if (!windowClass(dpy, stale).isEmpty()) return 4;
        if (scanWindowTree(dpy, stale, {}, {}, pid, None, None, None, 0)) return 5;
    }
    const auto original = XSetErrorHandler(countError);
    {
        ScopedX11ProbeErrors errors(dpy);
        windowPid(dpy, stale, pid);
        XSync(dpy, False);
        if (forwarded != 0) return 6;
        windowPid(other, otherStale, XInternAtom(other, "_NET_WM_PID", False));
        XSync(other, False);
        if (forwarded != 1) return 7;
    }
    windowPid(dpy, stale, pid);
    XSync(dpy, False);
    if (forwarded != 2) return 8;
    XSetErrorHandler(original);
    WineErrorWatchHints hints;
    hints.executableName = "corpagames-race-test.exe";
    raceTarget = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 16, 16, 0, 0, 0);
    XSync(dpy, False);
    if (wineErrorDialogVisible(getpid(), hints)) return 9;
    if (!injected) return 10;
    XCloseDisplay(other);
    XCloseDisplay(dpy);
    std::puts("Destroyed-window queries survived; unrelated errors forwarded; handler restored");
    return 0;
}
