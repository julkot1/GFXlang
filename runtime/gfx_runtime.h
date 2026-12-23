#ifndef GFX_RUNTIME_H
#define GFX_RUNTIME_H

#include <stddef.h>

void __gfxlang_init(void);
void __gfxlang_loop(float dt);

void __gfxlang_window(int width, int height, const char* title);
void __gfxlang_clear(float r, float g, float b, float a);
int  __gfxlang_create_buffer(const void* data, size_t byte_size, int vertex_count);
void __gfxlang_draw(const char* pipeline_name, int buffer_handle);

void __gfxlang_print_i32(int v);
void __gfxlang_print_f32(float v);
void __gfxlang_print_str(const char* s);
void __gfxlang_print_vec(const float* v, int n);

void* __gfxlang_arena_new(size_t initial_cap);
void* __gfxlang_arena_alloc(void* arena, size_t size, size_t align);
void  __gfxlang_arena_reset(void* arena);
void  __gfxlang_arena_free(void* arena);
void* __gfxlang_frame_arena(void);
void  __gfxlang_frame_reset(void);

#endif
