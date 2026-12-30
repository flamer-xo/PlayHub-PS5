// GPL-3.0-or-later
#pragma once
#include <EGL/egl.h>
#if __has_include(<ps5_opengl_display.h>)
#include <ps5_opengl_display.h>
#if __has_include(<ps5_opengl_display_modes.h>)
#include <ps5_opengl_display_modes.h>
#endif
#else
#define PS5_OPENGL_NATIVE_WIDTH 1920
#define PS5_OPENGL_NATIVE_HEIGHT 1080
#define PS5_OPENGL_NATIVE_FPS 60
#endif

namespace trofy {
inline void request_mode(EGLDisplay display, int width, int height) {
#ifdef PS5_OPENGL_DYNAMIC_DISPLAY
    if (!eglSetDisplayModePS5(display,width,height))
        eglSetDisplayModePS5(display,1920,1080);
    eglSetDisplayRefreshPS5(display,60);
#else
    (void)display;
    (void)width;
    (void)height;
#endif
}

struct DisplayMode { int width, height, hz; };
inline DisplayMode active_mode{};

// The accepted rate is final only after presenting the first window frame.
inline void read_active_mode(int width, int height) {
    active_mode = {width, height, 0};
#ifdef PS5_OPENGL_DYNAMIC_DISPLAY
    EGLint w=0, h=0, hz=0;
    if (eglGetDisplayModePS5(eglGetCurrentDisplay(), &w, &h, &hz))
        active_mode = {w,h,hz};
#endif
}
}
