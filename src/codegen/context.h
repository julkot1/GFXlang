#pragma once

#include "../codegen.h"
#include "../types.h"

#include <llvm/ADT/ArrayRef.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

enum class CodegenTarget {
    Cpu,
    GpuVertex,
    GpuFragment,
};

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

struct Codegen {
    llvm::LLVMContext ctx;
    llvm::Module mod;
    llvm::IRBuilder<> builder;

    CodegenTarget target = CodegenTarget::Cpu;
    llvm::GlobalVariable* gpu_pos_out = nullptr;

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
    llvm::Function* rt_register_pipeline = nullptr;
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

    explicit Codegen(const char* mod_name = "gfxlang_cpu",
                     CodegenTarget t = CodegenTarget::Cpu)
        : mod(mod_name, ctx), builder(ctx), target(t) {}
};

inline bool is_gpu(const Codegen& cg) {
    return cg.target != CodegenTarget::Cpu;
}

// --- Diagnostics & Lookup (types.cpp) ---
void add_error(Codegen& cg, int line, const std::string& msg);
const VarSlot* lookup_var(const Codegen& cg, const std::string& name);
int find_field_index(const StructDecl& decl, const std::string& name);
int swizzle_index(char c);
llvm::AllocaInst* create_entry_alloca(Codegen& cg, llvm::Type* ty, const std::string& name);

// --- Vector Helpers (types.cpp): [N x float] on CPU, <N x float> on GPU ---
llvm::Type*  make_vec_type(Codegen& cg, unsigned dim);
unsigned     get_vec_dim(const Codegen& cg, llvm::Type* ty);
llvm::Value* vec_extract(Codegen& cg, llvm::Value* v, unsigned idx);
llvm::Value* vec_insert(Codegen& cg, llvm::Value* v, llvm::Value* elem, unsigned idx);

// --- Types & Coercions (types.cpp) ---
bool              is_gpu_supported_type(const Type& t);
llvm::StructType* get_arena_type(Codegen& cg);
llvm::StructType* get_null_type(Codegen& cg);
llvm::StructType* get_string_type(Codegen& cg);
bool              is_string_type(const Codegen& cg, llvm::Type* ty);
llvm::StructType* get_dyn_array_type(Codegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_dyn_array_elem_type(const Codegen& cg, llvm::Type* ty);
llvm::StructType* get_pool_type_for(Codegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_pool_elem_type(const Codegen& cg, llvm::Type* ty);
llvm::StructType* get_handle_type_for(Codegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_handle_elem_type(const Codegen& cg, llvm::Type* ty);
llvm::StructType* get_ref_type_for(Codegen& cg, llvm::Type* elem_ty);
llvm::Type*       get_ref_elem_type(const Codegen& cg, llvm::Type* ty);
const EnumDecl*   get_enum_decl(const Codegen& cg, llvm::Type* ty);
const ConstDecl*  get_const_decl(const Codegen& cg, llvm::Type* ty);

llvm::Value* pack_arena(Codegen& cg, llvm::Value* raw_ptr);
llvm::Value* unpack_arena(Codegen& cg, llvm::Value* arena_val);
llvm::Value* pack_string(Codegen& cg, llvm::Value* ptr_val, llvm::Value* len_val);
llvm::Value* unpack_string_ptr(Codegen& cg, llvm::Value* str_val);
llvm::Value* unpack_string_len(Codegen& cg, llvm::Value* str_val);
llvm::Value* pack_pool(Codegen& cg, llvm::StructType* pool_ty, llvm::Value* raw_ptr);
llvm::Value* unpack_pool(Codegen& cg, llvm::Value* pool_val);
llvm::Value* pack_handle(Codegen& cg, llvm::StructType* handle_ty, llvm::Value* idx_val, llvm::Value* gen_val);
llvm::Value* unpack_handle_index(Codegen& cg, llvm::Value* handle_val);
llvm::Value* unpack_handle_gen(Codegen& cg, llvm::Value* handle_val);
llvm::Value* pack_ref(Codegen& cg, llvm::StructType* ref_ty, llvm::Value* raw_ptr);
llvm::Value* unpack_ref(Codegen& cg, llvm::Value* ref_val);
llvm::Value* pack_enum(Codegen& cg, llvm::StructType* enum_ty, llvm::Value* tag_i32);
llvm::Value* unpack_enum(Codegen& cg, llvm::Value* enum_val);
llvm::Value* pack_const(Codegen& cg, llvm::StructType* const_ty, llvm::Value* tag_i32, llvm::Value* val);
llvm::Value* unpack_const_tag(Codegen& cg, llvm::Value* const_val);
llvm::Value* unpack_const_val(Codegen& cg, llvm::Value* const_val);

llvm::Value* deref_if_ref(Codegen& cg, llvm::Value* val);
llvm::Value* unwrap_const(Codegen& cg, llvm::Value* val);
llvm::Value* eval_rvalue(Codegen& cg, llvm::Value* val);
llvm::Value* coerce_to_type(Codegen& cg, llvm::Value* val, llvm::Type* dst_ty, const Expr* src_expr);
llvm::Type*  get_pool_type(Codegen& cg, const Type& t, int line);
llvm::Type*  lower_type(Codegen& cg, const Type& t, int line);

// --- Shared Type/Decl Registration (types.cpp) ---
void emit_enums(Codegen& cg, const std::vector<LoadedModule>& modules);
void declare_consts(Codegen& cg, const std::vector<LoadedModule>& modules);
void emit_structs(Codegen& cg, const std::vector<LoadedModule>& modules);
void define_consts(Codegen& cg, const std::vector<LoadedModule>& modules);
void validate_consts(Codegen& cg, const std::vector<LoadedModule>& modules);

// --- Runtime & Builtins (builtins.cpp) ---
void declare_gfx_runtime(Codegen& cg);
void declare_print_runtime(Codegen& cg);
void declare_string_runtime(Codegen& cg);
void declare_arena_runtime(Codegen& cg);
void declare_pool_runtime(Codegen& cg);
bool try_emit_builtin_call(Codegen& cg, const Expr& e, llvm::Value*& out);
llvm::Value* emit_static_call(Codegen& cg, const Expr& e);

// --- Expressions & LValues (expr.cpp) ---
bool can_attempt_lvalue(const Expr& e);
LValue unwrap_ref_lvalue(Codegen& cg, LValue lv);
LValue emit_lvalue(Codegen& cg, const Expr& e, bool report_errors = true);
llvm::Value* emit_expr_for_type(Codegen& cg, const Expr& expr, llvm::Type* dst_ty, bool* out_from_local_stack = nullptr);
llvm::Value* emit_fn_call(Codegen& cg, llvm::Function* fn, const Expr& e);
llvm::Value* emit_module_call(Codegen& cg, const Expr& e);
llvm::Value* emit_expr(Codegen& cg, const Expr& e);

// --- Statements (stmt.cpp) ---
llvm::Value* emit_cond_i1(Codegen& cg, const Expr& e);
void emit_block_stmts(Codegen& cg, const std::vector<Stmt>& body);
void emit_stmt(Codegen& cg, const Stmt& st);

// --- GPU Pipeline SPIR-V Compilation (gpu_module.cpp) ---
bool compile_pipeline_to_spirv(const std::vector<LoadedModule>& modules,
                               const LoadedModule& owner_mod,
                               const PipelineDecl& pipe,
                               CompiledPipeline& out,
                               std::vector<std::string>& errors);
