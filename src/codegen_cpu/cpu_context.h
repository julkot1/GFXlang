#pragma once

#include "../codegen_cpu.h"
#include "../types.h"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct VarSlot {
    llvm::Value* ptr = nullptr;
    llvm::Type* type = nullptr;
};

struct LValue {
    llvm::Value* ptr = nullptr;
    llvm::Type* type = nullptr;
    bool from_local_stack = false;
};

struct TaggedTypeCache {
    std::unordered_map<llvm::Type*, llvm::StructType*> by_elem;
    std::unordered_map<llvm::StructType*, llvm::Type*> elem_of;

    llvm::StructType* get_or_create(llvm::LLVMContext& ctx,
                                    llvm::Type* elem_ty,
                                    llvm::ArrayRef<llvm::Type*> body,
                                    const char* name);
    llvm::Type* elem(llvm::Type* ty) const;
};

struct CpuCodegen {
    llvm::LLVMContext ctx;
    llvm::Module mod;
    llvm::IRBuilder<> builder;

    const LoadedModule* current_mod = nullptr;

    std::unordered_map<std::string, llvm::StructType*> structs;
    std::unordered_map<std::string, const StructDecl*> struct_decls;
    std::unordered_map<std::string, llvm::StructType*> enums;
    std::unordered_map<std::string, const EnumDecl*> enum_decls;
    std::unordered_map<llvm::StructType*, const EnumDecl*> enum_by_type;
    std::unordered_map<std::string, llvm::StructType*> consts;
    std::unordered_map<std::string, const ConstDecl*> const_decls;
    std::unordered_map<llvm::StructType*, const ConstDecl*> const_by_type;
    std::unordered_map<std::string, std::vector<llvm::Constant*>> const_values;
    std::unordered_set<std::string> evaluating_consts;
    std::unordered_map<std::string, std::unordered_map<std::string, VarSlot>> mod_globals;
    std::unordered_map<std::string, VarSlot> locals;
    std::unordered_map<std::string, std::unordered_map<std::string, llvm::Function*>> mod_functions;

    llvm::StructType* arena_ty = nullptr;
    llvm::StructType* null_ty = nullptr;
    llvm::StructType* string_ty = nullptr;
    TaggedTypeCache dyn_arrays;
    TaggedTypeCache pools;
    TaggedTypeCache handles;
    TaggedTypeCache refs;

    llvm::Function* rt_window = nullptr;
    llvm::Function* rt_clear = nullptr;
    llvm::Function* rt_create_buffer = nullptr;
    llvm::Function* rt_draw = nullptr;
    llvm::Function* rt_print_i32 = nullptr;
    llvm::Function* rt_print_f32 = nullptr;
    llvm::Function* rt_print_str = nullptr;
    llvm::Function* rt_print_cstr = nullptr;
    llvm::Function* rt_print_vec = nullptr;

    llvm::Function* rt_index_check = nullptr;
    llvm::Function* rt_slice_check = nullptr;
    llvm::Function* rt_str_eq = nullptr;
    llvm::Function* rt_str_cmp = nullptr;
    llvm::Function* rt_cstr_len = nullptr;

    llvm::Function* rt_arena_new = nullptr;
    llvm::Function* rt_arena_alloc = nullptr;
    llvm::Function* rt_arena_copy = nullptr;
    llvm::Function* rt_arena_reset = nullptr;
    llvm::Function* rt_arena_free = nullptr;
    llvm::Function* rt_frame_arena = nullptr;
    llvm::Function* rt_frame_reset = nullptr;

    llvm::Function* rt_pool_new = nullptr;
    llvm::Function* rt_pool_add = nullptr;
    llvm::Function* rt_pool_remove = nullptr;
    llvm::Function* rt_pool_valid = nullptr;
    llvm::Function* rt_pool_get = nullptr;
    llvm::Function* rt_pool_count = nullptr;
    llvm::Function* rt_pool_reset = nullptr;
    llvm::Function* rt_pool_free = nullptr;

    std::vector<std::string>* errors = nullptr;
    bool no_gfx = false;

    CpuCodegen() : mod("gfxlang_cpu", ctx), builder(ctx) {}
};

// --- Diagnostics & Lookup (cpu_types.cpp) ---
void add_error(CpuCodegen& cg, int line, const std::string& msg);
const VarSlot* lookup_var(const CpuCodegen& cg, const std::string& name);
int find_field_index(const StructDecl& decl, const std::string& name);
int swizzle_index(char c);
llvm::AllocaInst* create_entry_alloca(CpuCodegen& cg, llvm::Type* ty, const std::string& name);

// --- Types & Coercions (cpu_types.cpp) ---
llvm::StructType* get_arena_type(CpuCodegen& cg);
llvm::StructType* get_null_type(CpuCodegen& cg);
llvm::StructType* get_string_type(CpuCodegen& cg);
bool              is_string_type(const CpuCodegen& cg, llvm::Type* ty);
llvm::StructType* get_dyn_array_type(CpuCodegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_dyn_array_elem_type(const CpuCodegen& cg, llvm::Type* ty);
llvm::StructType* get_pool_type_for(CpuCodegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_pool_elem_type(const CpuCodegen& cg, llvm::Type* ty);
llvm::StructType* get_handle_type_for(CpuCodegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_handle_elem_type(const CpuCodegen& cg, llvm::Type* ty);
llvm::StructType* get_ref_type_for(CpuCodegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_ref_elem_type(const CpuCodegen& cg, llvm::Type* ty);
const EnumDecl*   get_enum_decl(const CpuCodegen& cg, llvm::Type* ty);
const ConstDecl*  get_const_decl(const CpuCodegen& cg, llvm::Type* ty);

llvm::Value* pack_arena(CpuCodegen& cg, llvm::Value* raw_ptr);
llvm::Value* unpack_arena(CpuCodegen& cg, llvm::Value* arena_val);
llvm::Value* pack_string(CpuCodegen& cg, llvm::Value* ptr_val, llvm::Value* len_val);
llvm::Value* unpack_string_ptr(CpuCodegen& cg, llvm::Value* str_val);
llvm::Value* unpack_string_len(CpuCodegen& cg, llvm::Value* str_val);
llvm::Value* pack_pool(CpuCodegen& cg, llvm::StructType* pool_ty, llvm::Value* raw_ptr);
llvm::Value* unpack_pool(CpuCodegen& cg, llvm::Value* pool_val);
llvm::Value* pack_handle(CpuCodegen& cg, llvm::StructType* handle_ty, llvm::Value* idx_val, llvm::Value* gen_val);
llvm::Value* unpack_handle_index(CpuCodegen& cg, llvm::Value* handle_val);
llvm::Value* unpack_handle_gen(CpuCodegen& cg, llvm::Value* handle_val);
llvm::Value* pack_ref(CpuCodegen& cg, llvm::StructType* ref_ty, llvm::Value* raw_ptr);
llvm::Value* unpack_ref(CpuCodegen& cg, llvm::Value* ref_val);
llvm::Value* pack_enum(CpuCodegen& cg, llvm::StructType* enum_ty, llvm::Value* tag_i32);
llvm::Value* unpack_enum(CpuCodegen& cg, llvm::Value* enum_val);
llvm::Value* pack_const(CpuCodegen& cg, llvm::StructType* const_ty, llvm::Value* tag_i32, llvm::Value* val);
llvm::Value* unpack_const_tag(CpuCodegen& cg, llvm::Value* const_val);
llvm::Value* unpack_const_val(CpuCodegen& cg, llvm::Value* const_val);

llvm::Value* deref_if_ref(CpuCodegen& cg, llvm::Value* val);
llvm::Value* unwrap_const(CpuCodegen& cg, llvm::Value* val);
llvm::Value* eval_rvalue(CpuCodegen& cg, llvm::Value* val);
llvm::Value* coerce_to_type(CpuCodegen& cg, llvm::Value* val, llvm::Type* dst_ty, const Expr* src_expr);
llvm::Type*  get_pool_type(CpuCodegen& cg, const Type& t, int line);
llvm::Type*  lower_type(CpuCodegen& cg, const Type& t, int line);

// --- Runtime & Builtins (cpu_builtins.cpp) ---
void declare_gfx_runtime(CpuCodegen& cg);
void declare_print_runtime(CpuCodegen& cg);
void declare_string_runtime(CpuCodegen& cg);
void declare_arena_runtime(CpuCodegen& cg);
void declare_pool_runtime(CpuCodegen& cg);
bool try_emit_builtin_call(CpuCodegen& cg, const Expr& e, llvm::Value*& out);
llvm::Value* emit_static_call(CpuCodegen& cg, const Expr& e);

// --- Expressions & LValues (cpu_expr.cpp) ---
bool can_attempt_lvalue(const Expr& e);
LValue unwrap_ref_lvalue(CpuCodegen& cg, LValue lv);
LValue emit_lvalue(CpuCodegen& cg, const Expr& e, bool report_errors = true);
llvm::Value* emit_expr_for_type(CpuCodegen& cg, const Expr& expr, llvm::Type* dst_ty, bool* out_from_local_stack = nullptr);
llvm::Value* emit_fn_call(CpuCodegen& cg, llvm::Function* fn, const Expr& e);
llvm::Value* emit_module_call(CpuCodegen& cg, const Expr& e);
llvm::Value* emit_expr(CpuCodegen& cg, const Expr& e);

// --- Statements (cpu_stmt.cpp) ---
llvm::Value* emit_cond_i1(CpuCodegen& cg, const Expr& e);
void emit_block_stmts(CpuCodegen& cg, const std::vector<Stmt>& body);
void emit_stmt(CpuCodegen& cg, const Stmt& st);
