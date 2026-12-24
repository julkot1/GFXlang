#include "gfx_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GFX_POOL_DEFAULT_CAP 64

typedef struct GfxPool {
    unsigned char* data;
    uint32_t*      gen;
    unsigned char* alive;
    int32_t*       free_list;
    size_t         elem_size;
    size_t         stride;
    int32_t        cap;
    int32_t        high_water;
    int32_t        free_top;
    int32_t        alive_count;
} GfxPool;

static uint32_t next_generation(uint32_t g) {
    uint32_t next = g + 1u;
    return (next == 0u) ? 1u : next;
}

static void pool_grow(GfxPool* p, int32_t new_cap) {
    unsigned char* new_data = (unsigned char*)realloc(p->data, (size_t)new_cap * p->stride);
    uint32_t*      new_gen  = (uint32_t*)realloc(p->gen, (size_t)new_cap * sizeof(uint32_t));
    unsigned char* new_alive = (unsigned char*)realloc(p->alive, (size_t)new_cap * sizeof(unsigned char));
    int32_t*       new_free = (int32_t*)realloc(p->free_list, (size_t)new_cap * sizeof(int32_t));

    if (!new_data || !new_gen || !new_alive || !new_free) {
        fprintf(stderr, "gfxlang: out of memory growing Pool to %d slots\n", (int)new_cap);
        abort();
    }

    p->data      = new_data;
    p->gen       = new_gen;
    p->alive     = new_alive;
    p->free_list = new_free;
    p->cap       = new_cap;
}

static int pool_slot_valid(const GfxPool* p, int index, int gen) {
    if (index < 0 || index >= p->high_water) return 0;
    if (!p->alive[index]) return 0;
    return p->gen[index] == (uint32_t)gen;
}

void* __gfxlang_pool_new(size_t elem_size, size_t elem_align, int initial_cap) {
    if (initial_cap <= 0) initial_cap = GFX_POOL_DEFAULT_CAP;

    if (elem_align < 1) elem_align = 1;
    if ((elem_align & (elem_align - 1)) != 0) {
        size_t p2 = 1;
        while (p2 < elem_align) p2 <<= 1;
        elem_align = p2;
    }

    size_t stride = (elem_size + (elem_align - 1)) & ~(elem_align - 1);
    if (stride == 0) stride = 1;

    GfxPool* p = (GfxPool*)calloc(1, sizeof(GfxPool));
    if (!p) {
        fprintf(stderr, "gfxlang: out of memory allocating Pool\n");
        abort();
    }

    p->elem_size   = elem_size;
    p->stride      = stride;
    p->cap         = 0;
    p->high_water  = 0;
    p->free_top    = 0;
    p->alive_count = 0;

    pool_grow(p, (int32_t)initial_cap);
    return p;
}

uint64_t __gfxlang_pool_add(void* pool_ptr, const void* elem_ptr) {
    if (!pool_ptr) {
        fprintf(stderr, "gfxlang: attempted to add to an uninitialized or freed Pool\n");
        abort();
    }

    GfxPool* p = (GfxPool*)pool_ptr;
    int32_t slot;
    if (p->free_top > 0) {
        slot = p->free_list[--p->free_top];
    } else {
        if (p->high_water >= p->cap) {
            int32_t next_cap = (p->cap > 0) ? (p->cap * 2) : GFX_POOL_DEFAULT_CAP;
            pool_grow(p, next_cap);
        }
        slot = p->high_water++;
        p->gen[slot] = 1u;
    }

    p->alive[slot] = 1;
    p->alive_count++;

    unsigned char* dst = p->data + (size_t)slot * p->stride;
    if (p->elem_size > 0) {
        if (elem_ptr) {
            memcpy(dst, elem_ptr, p->elem_size);
        } else {
            memset(dst, 0, p->elem_size);
        }
    }

    return ((uint64_t)p->gen[slot] << 32) | (uint32_t)slot;
}

int __gfxlang_pool_remove(void* pool_ptr, int index, int gen) {
    if (!pool_ptr) {
        fprintf(stderr, "gfxlang: attempted to remove from an uninitialized or freed Pool\n");
        abort();
    }

    GfxPool* p = (GfxPool*)pool_ptr;
    if (!pool_slot_valid(p, index, gen)) return 0;

    p->alive[index] = 0;
    p->alive_count--;
    p->gen[index] = next_generation(p->gen[index]);
    p->free_list[p->free_top++] = index;
    return 1;
}

int __gfxlang_pool_valid(void* pool_ptr, int index, int gen) {
    if (!pool_ptr) {
        fprintf(stderr, "gfxlang: attempted to query an uninitialized or freed Pool\n");
        abort();
    }
    return pool_slot_valid((const GfxPool*)pool_ptr, index, gen);
}

void* __gfxlang_pool_get(void* pool_ptr, int index, int gen) {
    if (!pool_ptr) {
        fprintf(stderr, "gfxlang: attempted to access an uninitialized or freed Pool\n");
        abort();
    }

    GfxPool* p = (GfxPool*)pool_ptr;
    if (!pool_slot_valid(p, index, gen)) {
        fprintf(stderr, "gfxlang: invalid or stale Pool handle (index=%d, gen=%u)\n",
                index, (unsigned)(uint32_t)gen);
        abort();
    }

    return p->data + (size_t)index * p->stride;
}

int __gfxlang_pool_count(void* pool_ptr) {
    if (!pool_ptr) return 0;
    return ((const GfxPool*)pool_ptr)->alive_count;
}

void __gfxlang_pool_reset(void* pool_ptr) {
    if (!pool_ptr) return;

    GfxPool* p = (GfxPool*)pool_ptr;
    p->free_top = 0;
    for (int32_t i = p->high_water - 1; i >= 0; i--) {
        if (p->alive[i]) {
            p->alive[i] = 0;
            p->gen[i] = next_generation(p->gen[i]);
        }
        p->free_list[p->free_top++] = i;
    }
    p->alive_count = 0;
}

void __gfxlang_pool_free(void* pool_ptr) {
    if (!pool_ptr) return;

    GfxPool* p = (GfxPool*)pool_ptr;
    free(p->data);
    free(p->gen);
    free(p->alive);
    free(p->free_list);
    free(p);
}
