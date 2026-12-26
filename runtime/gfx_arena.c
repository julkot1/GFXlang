#include "gfx_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GFX_ARENA_DEFAULT_CAP 65536u

typedef struct GfxArenaBlock {
    size_t used;
    size_t cap;
    struct GfxArenaBlock* next;
    unsigned char data[];
} GfxArenaBlock;

typedef struct GfxArena {
    GfxArenaBlock* head;
    GfxArenaBlock* current;
    size_t default_cap;
} GfxArena;

static GfxArenaBlock* arena_new_block(size_t cap) {
    GfxArenaBlock* block = (GfxArenaBlock*)malloc(sizeof(GfxArenaBlock) + cap);
    if (!block) {
        fprintf(stderr, "gfxlang: out of memory allocating arena block (%zu bytes)\n", cap);
        abort();
    }
    block->used = 0;
    block->cap = cap;
    block->next = NULL;
    return block;
}

void* __gfxlang_arena_new(size_t initial_cap) {
    if (initial_cap == 0) initial_cap = GFX_ARENA_DEFAULT_CAP;

    GfxArena* arena = (GfxArena*)malloc(sizeof(GfxArena));
    if (!arena) {
        fprintf(stderr, "gfxlang: out of memory allocating arena\n");
        abort();
    }
    arena->default_cap = initial_cap;
    arena->head = arena_new_block(initial_cap);
    arena->current = arena->head;
    return arena;
}

static void* arena_alloc_raw(void* arena_ptr, size_t size, size_t align) {
    if (!arena_ptr) {
        fprintf(stderr, "gfxlang: attempted to allocate from an uninitialized or freed Arena\n");
        abort();
    }

    GfxArena* arena = (GfxArena*)arena_ptr;
    if (align < 1) align = 1;
    if ((align & (align - 1)) != 0) {
        size_t p = 1;
        while (p < align) p <<= 1;
        align = p;
    }

    GfxArenaBlock* b = arena->current;
    for (;;) {
        uintptr_t cur_addr = (uintptr_t)(b->data + b->used);
        uintptr_t aligned_addr = (cur_addr + (align - 1)) & ~(uintptr_t)(align - 1);
        size_t padding = (size_t)(aligned_addr - cur_addr);

        if (padding <= b->cap - b->used && size <= b->cap - b->used - padding) {
            void* ptr = (void*)aligned_addr;
            b->used += padding + size;
            arena->current = b;
            return ptr;
        }

        if (b->next) {
            b = b->next;
            continue;
        }

        size_t next_cap = b->cap * 2;
        if (next_cap < arena->default_cap) next_cap = arena->default_cap;
        if (next_cap < size + align) next_cap = size + align;
        b->next = arena_new_block(next_cap);
        b = b->next;
    }
}

void* __gfxlang_arena_alloc(void* arena_ptr, size_t size, size_t align) {
    void* ptr = arena_alloc_raw(arena_ptr, size, align);
    if (size > 0) memset(ptr, 0, size);
    return ptr;
}

void* __gfxlang_arena_copy(void* arena_ptr, const void* src, size_t size, size_t align) {
    void* ptr = arena_alloc_raw(arena_ptr, size, align);
    if (size > 0) {
        if (src) {
            memcpy(ptr, src, size);
        } else {
            memset(ptr, 0, size);
        }
    }
    return ptr;
}

void __gfxlang_arena_reset(void* arena_ptr) {
    if (!arena_ptr) return;
    GfxArena* arena = (GfxArena*)arena_ptr;
    for (GfxArenaBlock* b = arena->head; b; b = b->next) {
        b->used = 0;
    }
    arena->current = arena->head;
}

void __gfxlang_arena_free(void* arena_ptr) {
    if (!arena_ptr) return;
    GfxArena* arena = (GfxArena*)arena_ptr;
    GfxArenaBlock* b = arena->head;
    while (b) {
        GfxArenaBlock* next = b->next;
        free(b);
        b = next;
    }
    free(arena);
}

static GfxArena* g_frame_arena = NULL;

void* __gfxlang_frame_arena(void) {
    if (!g_frame_arena) {
        g_frame_arena = (GfxArena*)__gfxlang_arena_new(GFX_ARENA_DEFAULT_CAP);
    }
    return g_frame_arena;
}

void __gfxlang_frame_reset(void) {
    if (g_frame_arena) {
        __gfxlang_arena_reset(g_frame_arena);
    }
}
