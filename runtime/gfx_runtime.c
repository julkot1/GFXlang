#define _POSIX_C_SOURCE 200809L

#include "gfx_runtime.h"

#include <X11/Xlib.h>
#include <epoxy/gl.h>
#include <epoxy/glx.h>

#include <stdint.h>
#include <time.h>

typedef struct {
    GLuint vao, vbo;
    int count;
} GfxBuffer;

static Display*   g_dpy;
static Window     g_win;
static GLXContext g_ctx;
static GLuint     g_prog;
static GfxBuffer  g_buffers[256];
static int        g_buffer_count;

static const char* kVertSrc =
    "#version 460 core\n"
    "layout(location=0) in vec3 pos;\n"
    "layout(location=1) in vec3 col;\n"
    "layout(location=0) out vec3 v_col;\n"
    "void main() { gl_Position = vec4(pos, 1.0); v_col = col; }\n";

static const char* kFragSrc =
    "#version 460 core\n"
    "layout(location=0) in vec3 v_col;\n"
    "layout(location=0) out vec4 frag;\n"
    "void main() { frag = vec4(v_col, 1.0); }\n";

static uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static GLuint make_program(const char* vs_src, const char* fs_src) {
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vs, 1, &vs_src, NULL);
    glCompileShader(vs);

    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fs, 1, &fs_src, NULL);
    glCompileShader(fs);

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void __gfxlang_window(int width, int height, const char* title) {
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
    XStoreName(g_dpy, g_win, title);
    XMapWindow(g_dpy, g_win);

    g_ctx = glXCreateContext(g_dpy, vi, NULL, GL_TRUE);
    XFree(vi);
    glXMakeCurrent(g_dpy, g_win, g_ctx);
    glViewport(0, 0, width, height);

    g_prog = make_program(kVertSrc, kFragSrc);
}

int __gfxlang_create_buffer(const void* data, size_t byte_size, int vertex_count) {
    GLuint vbo = 0, vao = 0;
    glCreateBuffers(1, &vbo);
    glNamedBufferData(vbo, (GLsizeiptr)byte_size, data, GL_STATIC_DRAW);

    GLsizei stride = (GLsizei)(byte_size / (size_t)vertex_count);
    glCreateVertexArrays(1, &vao);
    glVertexArrayVertexBuffer(vao, 0, vbo, 0, stride);

    glEnableVertexArrayAttrib(vao, 0);
    glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, 0);
    glVertexArrayAttribBinding(vao, 0, 0);

    if (stride >= 24) {
        glEnableVertexArrayAttrib(vao, 1);
        glVertexArrayAttribFormat(vao, 1, 3, GL_FLOAT, GL_FALSE, 12);
        glVertexArrayAttribBinding(vao, 1, 0);
    }

    g_buffers[g_buffer_count++] = (GfxBuffer){ vao, vbo, vertex_count };
    return g_buffer_count;
}

void __gfxlang_clear(float r, float g, float b, float a) {
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void __gfxlang_draw(const char* pipeline_name, int buffer_handle) {
    (void)pipeline_name;
    GfxBuffer* buf = &g_buffers[buffer_handle - 1];
    glUseProgram(g_prog);
    glBindVertexArray(buf->vao);
    glDrawArrays(GL_TRIANGLES, 0, buf->count);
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
        glXSwapBuffers(g_dpy, g_win);
    }
}
