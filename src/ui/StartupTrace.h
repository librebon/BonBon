#pragma once
// Startup timing: with BONBON_STARTUP_TRACE=1 (or LW_STARTUP_TRACE=1) each mark() prints the time since
// process start to stderr; "=exit" also quits right after the first idle turn following show().
// Without the variable a mark is one cached bool test.
#include <QByteArray>
#include <QElapsedTimer>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace startuptrace {
inline QElapsedTimer &clock() { static QElapsedTimer t = [] { QElapsedTimer e; e.start(); return e; }(); return t; }
inline const char *mode() {
    static const char *m = [] {
        const char *v = std::getenv("BONBON_STARTUP_TRACE");
        if (!v || !*v) v = std::getenv("LW_STARTUP_TRACE");
        return v && *v ? v : nullptr;
    }();
    return m;
}
inline bool enabled() { return mode() != nullptr; }
inline void begin() { if (enabled()) clock(); }
inline void mark(const char *what) {
    if (!enabled()) return;
    std::fprintf(stderr, "trace %8.1f ms  %s\n", clock().nsecsElapsed() / 1e6, what);
}
inline bool quitAfterIdle() { const char *m = mode(); return m && std::string_view(m) == "exit"; }
}
