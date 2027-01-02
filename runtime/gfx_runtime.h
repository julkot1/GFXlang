#ifndef GFX_RUNTIME_H
#define GFX_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

void __gfxlang_init(void);
void __gfxlang_loop(float dt);

void __gfxlang_window(int width, int height, const char* title, int title_len);
void __gfxlang_clear(float r, float g, float b, float a);
int  __gfxlang_create_buffer(const void* data, size_t byte_size, int vertex_count);
void __gfxlang_draw(const char* pipeline_name, int buffer_handle);
void __gfxlang_register_pipeline(const char* name,
                                 const uint8_t* vert_spv, int vert_len,
                                 const uint8_t* frag_spv, int frag_len);

void __gfxlang_print_i32(int v);
void __gfxlang_print_f32(float v);
void __gfxlang_print_str(const char* s, int len);
void __gfxlang_print_cstr(const char* s);
void __gfxlang_print_vec(const float* v, int n);

void  __gfxlang_index_check(int idx, int len);
void  __gfxlang_slice_check(int start, int end, int len);
int   __gfxlang_str_eq(const char* a, int a_len, const char* b, int b_len);
int   __gfxlang_str_cmp(const char* a, int a_len, const char* b, int b_len);
int   __gfxlang_cstr_len(const char* cs);

void* __gfxlang_arena_new(size_t initial_cap);
void* __gfxlang_arena_alloc(void* arena, size_t size, size_t align);
void* __gfxlang_arena_copy(void* arena, const void* src, size_t size, size_t align);
void  __gfxlang_arena_reset(void* arena);
void  __gfxlang_arena_free(void* arena);
void* __gfxlang_frame_arena(void);
void  __gfxlang_frame_reset(void);

void*    __gfxlang_pool_new(size_t elem_size, size_t elem_align, int initial_cap);
uint64_t __gfxlang_pool_add(void* pool, const void* elem_ptr);
int      __gfxlang_pool_remove(void* pool, int index, int gen);
int      __gfxlang_pool_valid(void* pool, int index, int gen);
void*    __gfxlang_pool_get(void* pool, int index, int gen);
int      __gfxlang_pool_count(void* pool);
void     __gfxlang_pool_reset(void* pool);
void     __gfxlang_pool_free(void* pool);

#endif
