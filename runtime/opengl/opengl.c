#include "opengl.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    GLuint vao, vbo;
    int count;
} GfxBuffer;

typedef struct {
    const char*    name;
    const uint8_t* vert_spv;
    int            vert_len;
    const uint8_t* frag_spv;
    int            frag_len;
    GLuint         prog;
} GfxPipeline;

static GfxBuffer   g_buffers[256];
static int         g_buffer_count;
static GfxPipeline g_pipelines[64];
static int         g_pipeline_count;
static int         g_gl_ready;

static GLuint compile_spirv_shader(GLenum stage, const uint8_t* bytes, int len, const char* pipe_name) {
    GLuint sh = glCreateShader(stage);
    glShaderBinary(1, &sh, GL_SHADER_BINARY_FORMAT_SPIR_V, bytes, (GLsizei)len);
    glSpecializeShader(sh, "main", 0, NULL, NULL);

    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        fprintf(stderr, "GFXlang: SPIR-V shader error in pipeline '%s': %s\n", pipe_name, log);
    }
    return sh;
}

static GLuint build_spirv_program(const GfxPipeline* p) {
    GLuint vs = compile_spirv_shader(GL_VERTEX_SHADER, p->vert_spv, p->vert_len, p->name);
    GLuint fs = compile_spirv_shader(GL_FRAGMENT_SHADER, p->frag_spv, p->frag_len, p->name);

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        fprintf(stderr, "GFXlang: shader link error in pipeline '%s': %s\n", p->name, log);
    }

    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void __gfxlang_register_pipeline(const char* name,
                                 const uint8_t* vert_spv, int vert_len,
                                 const uint8_t* frag_spv, int frag_len) {
    if (g_pipeline_count >= 64) {
        fprintf(stderr, "GFXlang: too many pipelines (max 64)\n");
        return;
    }
    GfxPipeline* p = &g_pipelines[g_pipeline_count++];
    p->name     = name;
    p->vert_spv = vert_spv;
    p->vert_len = vert_len;
    p->frag_spv = frag_spv;
    p->frag_len = frag_len;
    p->prog     = g_gl_ready ? build_spirv_program(p) : 0;
}

void __gfxlang_gl_init(int width, int height) {
    glViewport(0, 0, width, height);
    g_gl_ready = 1;
    for (int i = 0; i < g_pipeline_count; i++) {
        if (!g_pipelines[i].prog) {
            g_pipelines[i].prog = build_spirv_program(&g_pipelines[i]);
        }
    }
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
    GLuint prog = 0;
    for (int i = 0; i < g_pipeline_count; i++) {
        if (strcmp(g_pipelines[i].name, pipeline_name) == 0) {
            prog = g_pipelines[i].prog;
            break;
        }
    }
    if (!prog) {
        fprintf(stderr, "GFXlang: unknown pipeline '%s'\n", pipeline_name);
        return;
    }

    GfxBuffer* buf = &g_buffers[buffer_handle - 1];
    glUseProgram(prog);
    glBindVertexArray(buf->vao);
    glDrawArrays(GL_TRIANGLES, 0, buf->count);
}
