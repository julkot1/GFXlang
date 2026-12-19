#include "opengl.h"

typedef struct {
    GLuint vao, vbo;
    int count;
} GfxBuffer;

static GLuint    g_prog;
static GfxBuffer g_buffers[256];
static int       g_buffer_count;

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

void __gfxlang_gl_init(int width, int height) {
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
