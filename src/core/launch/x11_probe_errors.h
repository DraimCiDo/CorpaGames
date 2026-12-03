#pragma once

#include <X11/Xlib.h>
#include <atomic>
#include <mutex>

namespace arachnel::core {
class ScopedX11ProbeErrors
{
public:
    explicit ScopedX11ProbeErrors(Display* display)
        : m_lock(s_mutex), m_display(display)
    {
        m_previous = XSetErrorHandler(handleError);
        s_previous.store(m_previous);
        s_display.store(display);
    }
    ~ScopedX11ProbeErrors()
    {
        // Flush the probe's requests before restoring the process-wide handler.
        XSync(m_display, False);
        XSetErrorHandler(m_previous);
        s_display.store(nullptr);
    }
    ScopedX11ProbeErrors(const ScopedX11ProbeErrors&) = delete;
    ScopedX11ProbeErrors& operator=(const ScopedX11ProbeErrors&) = delete;
private:
    static int handleError(Display* display, XErrorEvent* error)
    {
        // A window can disappear between enumeration and its property queries.
        if (display == s_display.load() && error->error_code == BadWindow)
            return 0;
        const auto previous = s_previous.load();
        return previous ? previous(display, error) : 0;
    }
    inline static std::mutex s_mutex;
    inline static std::atomic<Display*> s_display{nullptr};
    inline static std::atomic<XErrorHandler> s_previous{nullptr};
    std::unique_lock<std::mutex> m_lock;
    Display* m_display;
    XErrorHandler m_previous;
};
}
