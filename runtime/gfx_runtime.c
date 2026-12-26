#include "gfx_runtime.h"

#include <stdio.h>

void __gfxlang_print_i32(int v) {
    printf("%d\n", v);
    fflush(stdout);
}

void __gfxlang_print_f32(float v) {
    printf("%g\n", (double)v);
    fflush(stdout);
}

void __gfxlang_print_str(const char* s, int len) {
    if (s && len > 0) {
        fwrite(s, 1, (size_t)len, stdout);
    }
    fputc('\n', stdout);
    fflush(stdout);
}

void __gfxlang_print_cstr(const char* s) {
    printf("%s\n", s ? s : "(null)");
    fflush(stdout);
}

void __gfxlang_print_vec(const float* v, int n) {
    printf("(");
    for (int i = 0; i < n; i++) {
        if (i > 0) printf(", ");
        printf("%g", (double)v[i]);
    }
    printf(")\n");
    fflush(stdout);
}
