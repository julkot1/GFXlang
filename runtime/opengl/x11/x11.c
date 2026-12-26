#define _POSIX_C_SOURCE 200809L

#include "gfx_runtime.h"
#include "opengl.h"

#include <X11/Xlib.h>
#include <epoxy/glx.h>

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static Display*   g_dpy;
static Window     g_win;
static GLXContext g_ctx;

static uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

void __gfxlang_window(int width, int height, const char* title, int title_len) {
    g_dpy = XOpenDisplay(NULL);
    int screen = DefaultScreen(g_dpy);
    int attribs[] = { GLX_RGBA, GLX_DEPTH_SIZE, 24, GLX_DOUBLEBUFFER, None };
    XVisualInfo* vi = glXChooseVisual(g_dpy, screen, attribs);

    XSetWindowAttributes swa = {0};
    swa.colormap = XCreateColormap(g_dpy, RootWindow(g_dpy, screen), vi->visual, AllocNone);

    g_win = XCreateWindow(g_dpy, RootWindow(g_dpy, screen),
                          0, 0, (unsigned)width, (unsigned)height, 0,
                          vi->depth, InputOutput, vi->visual,
                          CWColormap, &swa);

    char stack_buf[256];
    char* heap_buf = NULL;
    const char* c_title = "";
    if (title && title_len > 0) {
        size_t n = (size_t)title_len;
        char* dst = (n < sizeof(stack_buf)) ? stack_buf : (heap_buf = (char*)malloc(n + 1u));
        if (dst) {
            memcpy(dst, title, n);
            dst[n] = '\0';
            c_title = dst;
        }
    }
    XStoreName(g_dpy, g_win, c_title);
    free(heap_buf);
    XMapWindow(g_dpy, g_win);

    g_ctx = glXCreateContext(g_dpy, vi, NULL, GL_TRUE);
    XFree(vi);
    glXMakeCurrent(g_dpy, g_win, g_ctx);

    __gfxlang_gl_init(width, height);
}

int main(void) {
    __gfxlang_init();

    uint64_t last = get_time_ns();
    for (;;) {
        while (XPending(g_dpy)) {
            XEvent ev;
            XNextEvent(g_dpy, &ev);
        }

        uint64_t now = get_time_ns();
        float dt = (float)(now - last) * 1e-9f;
        last = now;

        __gfxlang_loop(dt);
        __gfxlang_frame_reset();
        glXSwapBuffers(g_dpy, g_win);
    }
}
