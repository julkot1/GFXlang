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

constexpr const char* CREATE_BUFFER_FUNC_NAME     = "__gfxlang_create_buffer";
constexpr const char* DRAW_FUNC_NAME              = "__gfxlang_draw";
constexpr const char* REGISTER_PIPELINE_FUNC_NAME = "__gfxlang_register_pipeline";

constexpr const char* PRINT_FUNC_NAME_CODE    = "print";
constexpr const char* PRINT_I32_FUNC_NAME     = "__gfxlang_print_i32";
constexpr const char* PRINT_F32_FUNC_NAME     = "__gfxlang_print_f32";
constexpr const char* PRINT_STR_FUNC_NAME     = "__gfxlang_print_str";
constexpr const char* PRINT_CSTR_FUNC_NAME    = "__gfxlang_print_cstr";
constexpr const char* PRINT_VEC_FUNC_NAME     = "__gfxlang_print_vec";

constexpr const char* INDEX_CHECK_FUNC_NAME      = "__gfxlang_index_check";
constexpr const char* SLICE_CHECK_FUNC_NAME      = "__gfxlang_slice_check";
constexpr const char* STR_EQ_FUNC_NAME           = "__gfxlang_str_eq";
constexpr const char* STR_CMP_FUNC_NAME          = "__gfxlang_str_cmp";
constexpr const char* CSTR_LEN_FUNC_NAME         = "__gfxlang_cstr_len";

constexpr const char* ARENA_NEW_FUNC_NAME     = "__gfxlang_arena_new";
constexpr const char* ARENA_ALLOC_FUNC_NAME   = "__gfxlang_arena_alloc";
constexpr const char* ARENA_COPY_FUNC_NAME    = "__gfxlang_arena_copy";
constexpr const char* ARENA_RESET_FUNC_NAME   = "__gfxlang_arena_reset";
constexpr const char* ARENA_FREE_FUNC_NAME    = "__gfxlang_arena_free";
constexpr const char* FRAME_ARENA_FUNC_NAME   = "__gfxlang_frame_arena";
constexpr const char* FRAME_RESET_FUNC_NAME   = "__gfxlang_frame_reset";

constexpr const char* POOL_NEW_FUNC_NAME      = "__gfxlang_pool_new";
constexpr const char* POOL_ADD_FUNC_NAME      = "__gfxlang_pool_add";
constexpr const char* POOL_REMOVE_FUNC_NAME   = "__gfxlang_pool_remove";
constexpr const char* POOL_VALID_FUNC_NAME    = "__gfxlang_pool_valid";
constexpr const char* POOL_GET_FUNC_NAME      = "__gfxlang_pool_get";
constexpr const char* POOL_COUNT_FUNC_NAME    = "__gfxlang_pool_count";
constexpr const char* POOL_RESET_FUNC_NAME    = "__gfxlang_pool_reset";
constexpr const char* POOL_FREE_FUNC_NAME     = "__gfxlang_pool_free";

constexpr const char* METHOD_FROM             = "from";
constexpr const char* METHOD_NEW              = "new";
constexpr const char* METHOD_ALLOC            = "alloc";
constexpr const char* METHOD_ALLOC_ONE        = "alloc_one";
constexpr const char* METHOD_COPY             = "copy";
constexpr const char* METHOD_RESET            = "reset";
constexpr const char* METHOD_FREE             = "free";
constexpr const char* METHOD_ADD              = "add";
constexpr const char* METHOD_REMOVE           = "remove";
constexpr const char* METHOD_VALID            = "valid";
constexpr const char* METHOD_GET              = "get";
constexpr const char* METHOD_SET              = "set";
constexpr const char* METHOD_REF              = "ref";
constexpr const char* FRAME_ARENA_NAME        = "frame";

// Built-in type names
constexpr const char* TYPE_INT     = "int";
constexpr const char* TYPE_U8      = "u8";
constexpr const char* TYPE_FLOAT   = "float";
constexpr const char* TYPE_BOOL    = "bool";
constexpr const char* TYPE_STRING  = "string";
constexpr const char* TYPE_CSTRING = "cstring";
constexpr const char* TYPE_VOID    = "void";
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
constexpr const char* TYPE_POOL   = "Pool";
constexpr const char* TYPE_HANDLE = "Handle";
constexpr const char* TYPE_REF    = "Ref";
constexpr const char* TYPE_PTR    = "Ptr";

// Language keywords
constexpr const char* KW_STRUCT      = "struct";
constexpr const char* KW_PIPELINE    = "pipeline";
constexpr const char* KW_INPUT       = "input";
constexpr const char* KW_OUTPUT      = "output";
constexpr const char* KW_INOUT       = "inout";
constexpr const char* KW_VERTEX      = "vertex";
constexpr const char* KW_FRAGMENT    = "fragment";
constexpr const char* KW_FN          = "fn";
constexpr const char* KW_RETURN      = "return";
constexpr const char* KW_LET         = "let";
constexpr const char* KW_DRAW        = "draw";
constexpr const char* KW_IF          = "if";
constexpr const char* KW_ELSE        = "else";
constexpr const char* KW_AND         = "and";
constexpr const char* KW_OR          = "or";
constexpr const char* KW_FOR         = "for";
constexpr const char* KW_EXTERN      = "extern";
constexpr const char* KW_IMPORT      = "@import";
constexpr const char* KW_CAST        = "cast";
constexpr const char* KW_BITCAST     = "bitcast";
constexpr const char* KW_LEN         = "len";
constexpr const char* KW_NULL        = "null";
constexpr const char* KW_ENUM        = "enum";
constexpr const char* KW_CONSTS      = "consts";
constexpr const char* KW_TAGGEDUNION = "union";
constexpr const char* KW_SWITCH      = "switch";


// Pipeline stage names
constexpr const char* STAGE_VERTEX   = "vertex";
constexpr const char* STAGE_FRAGMENT = "fragment";

enum class TypeKind {
    Int,
    U8,
    Float,
    Bool,
    String,
    CString,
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
    Arena,
    Pool,
    Handle,
    Ref,
    Ptr,
};

inline TypeKind parse_type_kind(const std::string& s) {
    if (s == TYPE_INT)     return TypeKind::Int;
    if (s == TYPE_U8)      return TypeKind::U8;
    if (s == TYPE_FLOAT)   return TypeKind::Float;
    if (s == TYPE_BOOL)    return TypeKind::Bool;
    if (s == TYPE_STRING)  return TypeKind::String;
    if (s == TYPE_CSTRING) return TypeKind::CString;
    if (s == TYPE_VOID)    return TypeKind::Void;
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
    if (s == TYPE_POOL)   return TypeKind::Pool;
    if (s == TYPE_HANDLE) return TypeKind::Handle;
    if (s == TYPE_REF)    return TypeKind::Ref;
    if (s == TYPE_PTR)    return TypeKind::Ptr;


    return TypeKind::Struct; // default to struct for unknown types
}
