#pragma once

#include <string>

// Runtime ABI & built-in function names
constexpr const char* INIT_FUNC_NAME          = "__gfxlang_init";
constexpr const char* INIT_FUNC_NAME_CODE     = "init";

constexpr const char* LOOP_FUNC_NAME          = "__gfxlang_loop";
constexpr const char* LOOP_FUNC_NAME_CODE     = "loop";

constexpr const char* WINDOW_FUNC_NAME        = "__gfxlang_window";
constexpr const char* WINDOW_FUNC_NAME_CODE   = "window";

constexpr const char* CLEAR_FUNC_NAME         = "__gfxlang_clear";
constexpr const char* CLEAR_FUNC_NAME_CODE    = "clear";

constexpr const char* CREATE_BUFFER_FUNC_NAME = "__gfxlang_create_buffer";
constexpr const char* DRAW_FUNC_NAME          = "__gfxlang_draw";

constexpr const char* PRINT_FUNC_NAME_CODE    = "print";
constexpr const char* PRINT_I32_FUNC_NAME     = "__gfxlang_print_i32";
constexpr const char* PRINT_F32_FUNC_NAME     = "__gfxlang_print_f32";
constexpr const char* PRINT_STR_FUNC_NAME     = "__gfxlang_print_str";
constexpr const char* PRINT_VEC_FUNC_NAME     = "__gfxlang_print_vec";

constexpr const char* ARENA_NEW_FUNC_NAME     = "__gfxlang_arena_new";
constexpr const char* ARENA_ALLOC_FUNC_NAME   = "__gfxlang_arena_alloc";
constexpr const char* ARENA_RESET_FUNC_NAME   = "__gfxlang_arena_reset";
constexpr const char* ARENA_FREE_FUNC_NAME    = "__gfxlang_arena_free";
constexpr const char* FRAME_ARENA_FUNC_NAME   = "__gfxlang_frame_arena";
constexpr const char* FRAME_RESET_FUNC_NAME   = "__gfxlang_frame_reset";

constexpr const char* METHOD_FROM             = "from";
constexpr const char* METHOD_NEW              = "new";
constexpr const char* METHOD_ALLOC            = "alloc";
constexpr const char* METHOD_RESET            = "reset";
constexpr const char* METHOD_FREE             = "free";
constexpr const char* FRAME_ARENA_NAME        = "frame";

// Built-in type names
constexpr const char* TYPE_INT    = "int";
constexpr const char* TYPE_FLOAT  = "float";
constexpr const char* TYPE_BOOL   = "bool";
constexpr const char* TYPE_STRING = "string";
constexpr const char* TYPE_VOID   = "void";
constexpr const char* TYPE_TUPLE  = "tuple";
constexpr const char* TYPE_ARRAY  = "Array";
constexpr const char* TYPE_STRUCT = "struct";
constexpr const char* TYPE_VEC2   = "vec2";
constexpr const char* TYPE_VEC3   = "vec3";
constexpr const char* TYPE_VEC4   = "vec4";
constexpr const char* TYPE_MAT2   = "mat2";
constexpr const char* TYPE_MAT3   = "mat3";
constexpr const char* TYPE_MAT4   = "mat4";
constexpr const char* TYPE_BUFFER = "Buffer";
constexpr const char* TYPE_ARENA  = "Arena";

// Language keywords
constexpr const char* KW_STRUCT   = "struct";
constexpr const char* KW_PIPELINE = "pipeline";
constexpr const char* KW_INPUT    = "input";
constexpr const char* KW_FN       = "fn";
constexpr const char* KW_RETURN   = "return";
constexpr const char* KW_LET      = "let";
constexpr const char* KW_DRAW     = "draw";
constexpr const char* KW_IF       = "if";
constexpr const char* KW_ELSE     = "else";
constexpr const char* KW_AND      = "and";
constexpr const char* KW_OR       = "or";
constexpr const char* KW_FOR      = "for";
constexpr const char* KW_EXTERN   = "extern";
constexpr const char* KW_IMPORT   = "@import";
constexpr const char* KW_CAST     = "cast";
constexpr const char* KW_BITCAST  = "bitcast";
constexpr const char* KW_LEN      = "len";

// Pipeline stage names
constexpr const char* STAGE_VERTEX   = "vertex";
constexpr const char* STAGE_FRAGMENT = "fragment";

enum class TypeKind {
    Int,
    Float,
    Bool,
    String,
    Void,
    Tuple,
    Array,
    Struct,
    Vector2,
    Vector3,
    Vector4,
    Matrix2,
    Matrix3,
    Matrix4,
    Buffer,
    Arena
};

inline TypeKind parse_type_kind(const std::string& s) {
    if (s == TYPE_INT)    return TypeKind::Int;
    if (s == TYPE_FLOAT)  return TypeKind::Float;
    if (s == TYPE_BOOL)   return TypeKind::Bool;
    if (s == TYPE_STRING) return TypeKind::String;
    if (s == TYPE_VOID)   return TypeKind::Void;
    if (s == TYPE_TUPLE)  return TypeKind::Tuple;
    if (s == TYPE_ARRAY)  return TypeKind::Array;
    if (s == TYPE_STRUCT) return TypeKind::Struct;
    if (s == TYPE_VEC2)   return TypeKind::Vector2;
    if (s == TYPE_VEC3)   return TypeKind::Vector3;
    if (s == TYPE_VEC4)   return TypeKind::Vector4;
    if (s == TYPE_MAT2)   return TypeKind::Matrix2;
    if (s == TYPE_MAT3)   return TypeKind::Matrix3;
    if (s == TYPE_MAT4)   return TypeKind::Matrix4;
    if (s == TYPE_BUFFER) return TypeKind::Buffer;
    if (s == TYPE_ARENA)  return TypeKind::Arena;
    return TypeKind::Struct; // default to struct for unknown types
}
