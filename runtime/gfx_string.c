#include "gfx_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void __gfxlang_index_check(int idx, int len) {
    if (idx < 0 || idx >= len) {
        fprintf(stderr, "gfxlang: string index %d out of bounds for length %d\n", idx, len);
        abort();
    }
}

void __gfxlang_slice_check(int start, int end, int len) {
    if (start < 0 || end < start || end > len) {
        fprintf(stderr, "gfxlang: slice bounds [%d..%d] out of range for length %d\n", start, end, len);
        abort();
    }
}

int __gfxlang_str_eq(const char* a, int a_len, const char* b, int b_len) {
    if (a_len != b_len) return 0;
    if (a_len <= 0 || a == b) return 1;
    if (!a || !b) return 0;
    return memcmp(a, b, (size_t)a_len) == 0;
}

int __gfxlang_str_cmp(const char* a, int a_len, const char* b, int b_len) {
    int min_len = (a_len < b_len) ? a_len : b_len;
    if (min_len > 0 && a != b) {
        if (!a) return -1;
        if (!b) return 1;
        int cmp = memcmp(a, b, (size_t)min_len);
        if (cmp != 0) return cmp;
    }
    return (a_len > b_len) - (a_len < b_len);
}

int __gfxlang_cstr_len(const char* cs) {
    if (!cs) return 0;
    return (int)strlen(cs);
}
