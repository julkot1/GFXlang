#include "codegen_cpu.h"
#include "types.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

#include <unordered_map>

struct VarSlot {
    llvm::Value* ptr = nullptr;
    llvm::Type* type = nullptr;
};

struct CpuCodegen {
    llvm::LLVMContext ctx;
    llvm::Module mod;
    llvm::IRBuilder<> builder;

    const LoadedModule* current_mod = nullptr;

    std::unordered_map<std::string, llvm::StructType*> structs;
    std::unordered_map<std::string, const StructDecl*> struct_decls;
    std::unordered_map<std::string, std::unordered_map<std::string, VarSlot>> mod_globals;
    std::unordered_map<std::string, VarSlot> locals;
    std::unordered_map<std::string, std::unordered_map<std::string, llvm::Function*>> mod_functions;

    llvm::StructType* arena_ty = nullptr;
    llvm::StructType* null_ty = nullptr;
    std::unordered_map<llvm::Type*, llvm::StructType*> dyn_array_types;
    std::unordered_map<llvm::StructType*, llvm::Type*> dyn_array_elem_types;
    std::unordered_map<llvm::Type*, llvm::StructType*> pool_types;
    std::unordered_map<llvm::StructType*, llvm::Type*> pool_elem_types;
    std::unordered_map<llvm::Type*, llvm::StructType*> handle_types;
    std::unordered_map<llvm::StructType*, llvm::Type*> handle_elem_types;
    std::unordered_map<llvm::Type*, llvm::StructType*> ref_types;
    std::unordered_map<llvm::StructType*, llvm::Type*> ref_elem_types;

    llvm::Function* rt_window = nullptr;
    llvm::Function* rt_clear = nullptr;
    llvm::Function* rt_create_buffer = nullptr;
    llvm::Function* rt_draw = nullptr;
    llvm::Function* rt_print_i32 = nullptr;
    llvm::Function* rt_print_f32 = nullptr;
    llvm::Function* rt_print_str = nullptr;
    llvm::Function* rt_print_vec = nullptr;

    llvm::Function* rt_arena_new = nullptr;
    llvm::Function* rt_arena_alloc = nullptr;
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

enum class BuiltinCall {
    None,
    Vec2,
    Vec3,
    Vec4,
    Window,
    Clear,
    Print,
};

static const std::unordered_map<std::string, BuiltinCall> kBuiltinCalls = {
    {TYPE_VEC2,             BuiltinCall::Vec2},
    {TYPE_VEC3,             BuiltinCall::Vec3},
    {TYPE_VEC4,             BuiltinCall::Vec4},
    {WINDOW_FUNC_NAME_CODE, BuiltinCall::Window},
    {CLEAR_FUNC_NAME_CODE,  BuiltinCall::Clear},
    {PRINT_FUNC_NAME_CODE,  BuiltinCall::Print},
};

static void add_error(CpuCodegen& cg, int line, const std::string& msg) {
    cg.errors->push_back("line " + std::to_string(line) + ": " + msg);
}

static const VarSlot* lookup_var(const CpuCodegen& cg, const std::string& name) {
    auto it = cg.locals.find(name);
    if (it != cg.locals.end()) return &it->second;
    if (cg.current_mod) {
        auto mit = cg.mod_globals.find(cg.current_mod->id);
        if (mit != cg.mod_globals.end()) {
            auto git = mit->second.find(name);
            if (git != mit->second.end()) return &git->second;
        }
    }
    return nullptr;
}

static int find_field_index(const StructDecl& decl, const std::string& name) {
    for (size_t i = 0; i < decl.fields.size(); i++) {
        if (decl.fields[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

static int swizzle_index(char c) {
    switch (c) {
        case 'x': case 'r': return 0;
        case 'y': case 'g': return 1;
        case 'z': case 'b': return 2;
        case 'w': case 'a': return 3;
        default:            return -1;
    }
}

static BuiltinCall lookup_builtin_call(const std::string& name) {
    auto it = kBuiltinCalls.find(name);
    return (it != kBuiltinCalls.end()) ? it->second : BuiltinCall::None;
}

// --- Types ---

static llvm::Type* lower_type(CpuCodegen& cg, const Type& t, int line);

static llvm::Type* lower_tuple_type(CpuCodegen& cg, const Type& t, int line) {
    std::vector<llvm::Type*> elems;
    for (const Type& elem : t.params) {
        llvm::Type* lt = lower_type(cg, elem, line);
        if (!lt) return nullptr;
        elems.push_back(lt);
    }
    return llvm::StructType::get(cg.ctx, elems);
}

static llvm::Type* lower_struct_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.name.empty()) return llvm::Type::getVoidTy(cg.ctx);
    auto it = cg.structs.find(t.name);
    if (it != cg.structs.end()) return it->second;
    add_error(cg, line, "unknown type '" + t.name + "'");
    return nullptr;
}

static llvm::StructType* get_arena_type(CpuCodegen& cg) {
    if (!cg.arena_ty) {
        llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
        cg.arena_ty = llvm::StructType::create(cg.ctx, {ptr_ty}, "gfx.Arena");
    }
    return cg.arena_ty;
}

static llvm::StructType* get_null_type(CpuCodegen& cg) {
    if (!cg.null_ty) {
        cg.null_ty = llvm::StructType::create(cg.ctx, {}, "gfx.Null");
    }
    return cg.null_ty;
}

static llvm::StructType* get_dyn_array_type(CpuCodegen& cg, llvm::Type* elem_ty) {
    auto it = cg.dyn_array_types.find(elem_ty);
    if (it != cg.dyn_array_types.end()) return it->second;

    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::StructType* st = llvm::StructType::create(cg.ctx, {ptr_ty, i32_ty}, "gfx.Array");
    cg.dyn_array_types[elem_ty] = st;
    cg.dyn_array_elem_types[st] = elem_ty;
    return st;
}

static llvm::Type* get_dyn_array_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.dyn_array_elem_types.find(st);
    return (it != cg.dyn_array_elem_types.end()) ? it->second : nullptr;
}

static llvm::StructType* get_pool_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    auto it = cg.pool_types.find(elem_ty);
    if (it != cg.pool_types.end()) return it->second;

    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    llvm::StructType* st = llvm::StructType::create(cg.ctx, {ptr_ty}, "gfx.Pool");
    cg.pool_types[elem_ty] = st;
    cg.pool_elem_types[st] = elem_ty;
    return st;
}

static llvm::Type* get_pool_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.pool_elem_types.find(st);
    return (it != cg.pool_elem_types.end()) ? it->second : nullptr;
}

static llvm::StructType* get_handle_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    auto it = cg.handle_types.find(elem_ty);
    if (it != cg.handle_types.end()) return it->second;

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::StructType* st = llvm::StructType::create(cg.ctx, {i32_ty, i32_ty}, "gfx.Handle");
    cg.handle_types[elem_ty] = st;
    cg.handle_elem_types[st] = elem_ty;
    return st;
}

static llvm::Type* get_handle_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.handle_elem_types.find(st);
    return (it != cg.handle_elem_types.end()) ? it->second : nullptr;
}

static llvm::StructType* get_ref_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    auto it = cg.ref_types.find(elem_ty);
    if (it != cg.ref_types.end()) return it->second;

    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    llvm::StructType* st = llvm::StructType::create(cg.ctx, {ptr_ty}, "gfx.Ref");
    cg.ref_types[elem_ty] = st;
    cg.ref_elem_types[st] = elem_ty;
    return st;
}

static llvm::Type* get_ref_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.ref_elem_types.find(st);
    return (it != cg.ref_elem_types.end()) ? it->second : nullptr;
}

static llvm::Value* pack_ref(CpuCodegen& cg, llvm::StructType* ref_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(ref_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "ref");
}

static llvm::Value* unpack_ref(CpuCodegen& cg, llvm::Value* ref_val) {
    return cg.builder.CreateExtractValue(ref_val, {0}, "ref.ptr");
}

static llvm::Value* deref_if_ref(CpuCodegen& cg, llvm::Value* val) {
    if (!val) return nullptr;
    if (llvm::Type* elem_ty = get_ref_elem_type(cg, val->getType())) {
        return cg.builder.CreateLoad(elem_ty, unpack_ref(cg, val), "ref.load");
    }
    return val;
}

static llvm::AllocaInst* create_entry_alloca(CpuCodegen& cg, llvm::Type* ty, const std::string& name) {
    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    llvm::IRBuilder<> tmp_builder(&fn->getEntryBlock(), fn->getEntryBlock().begin());
    return tmp_builder.CreateAlloca(ty, nullptr, name);
}

static llvm::Value* coerce_to_type(CpuCodegen& cg, llvm::Value* val, llvm::Type* dst_ty,
                                   const Expr* src_expr) {
    if (!val || !dst_ty) return nullptr;
    if (val->getType() == dst_ty) return val;

    if (val->getType() == get_null_type(cg)) {
        if (get_handle_elem_type(cg, dst_ty) || dst_ty->isPointerTy()) {
            return llvm::Constant::getNullValue(dst_ty);
        }
        return val;
    }

    if (llvm::Type* ref_elem = get_ref_elem_type(cg, val->getType())) {
        if (ref_elem == dst_ty) {
            return cg.builder.CreateLoad(ref_elem, unpack_ref(cg, val), "ref.load");
        }
        llvm::Type* dst_elem = get_dyn_array_elem_type(cg, dst_ty);
        auto* ref_arr = llvm::dyn_cast<llvm::ArrayType>(ref_elem);
        if (dst_elem && ref_arr && ref_arr->getElementType() == dst_elem) {
            llvm::Value* data_ptr = unpack_ref(cg, val);
            llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
            llvm::Value* len_val = llvm::ConstantInt::get(i32_ty, ref_arr->getNumElements());
            llvm::Value* agg = llvm::PoisonValue::get(dst_ty);
            agg = cg.builder.CreateInsertValue(agg, data_ptr, {0});
            agg = cg.builder.CreateInsertValue(agg, len_val, {1}, "arr.view");
            return agg;
        }
    }

    llvm::Type* dst_elem = get_dyn_array_elem_type(cg, dst_ty);
    auto* src_arr = llvm::dyn_cast<llvm::ArrayType>(val->getType());
    if (dst_elem && src_arr && src_arr->getElementType() == dst_elem) {
        llvm::Value* data_ptr = nullptr;
        if (src_expr && src_expr->kind == ExprKind::Ident) {
            if (const VarSlot* slot = lookup_var(cg, src_expr->text)) {
                if (slot->type == src_arr) {
                    data_ptr = slot->ptr;
                }
            }
        }
        if (!data_ptr) {
            data_ptr = create_entry_alloca(cg, src_arr, "arr.view");
            cg.builder.CreateStore(val, data_ptr);
        }
        llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
        llvm::Value* len_val = llvm::ConstantInt::get(i32_ty, src_arr->getNumElements());
        llvm::Value* agg = llvm::PoisonValue::get(dst_ty);
        agg = cg.builder.CreateInsertValue(agg, data_ptr, {0});
        agg = cg.builder.CreateInsertValue(agg, len_val, {1}, "arr.view");
        return agg;
    }

    return val;
}

static llvm::Value* pack_arena(CpuCodegen& cg, llvm::Value* raw_ptr) {
    llvm::StructType* aty = get_arena_type(cg);
    llvm::Value* agg = llvm::PoisonValue::get(aty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "arena");
}

static llvm::Value* unpack_arena(CpuCodegen& cg, llvm::Value* arena_val) {
    return cg.builder.CreateExtractValue(arena_val, {0}, "arena.ptr");
}

static llvm::Value* pack_pool(CpuCodegen& cg, llvm::StructType* pool_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(pool_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "pool");
}

static llvm::Value* unpack_pool(CpuCodegen& cg, llvm::Value* pool_val) {
    return cg.builder.CreateExtractValue(pool_val, {0}, "pool.ptr");
}

static llvm::Value* pack_handle(CpuCodegen& cg, llvm::StructType* handle_ty,
                                llvm::Value* idx_val, llvm::Value* gen_val) {
    llvm::Value* agg = llvm::PoisonValue::get(handle_ty);
    agg = cg.builder.CreateInsertValue(agg, idx_val, {0});
    return cg.builder.CreateInsertValue(agg, gen_val, {1}, "handle");
}

static llvm::Value* unpack_handle_index(CpuCodegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {0}, "handle.idx");
}

static llvm::Value* unpack_handle_gen(CpuCodegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {1}, "handle.gen");
}

static llvm::Type* lower_array_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Array expects an element type: Array<type> or Array<type, size>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    if (t.array_size < 0) {
        return get_dyn_array_type(cg, elem_ty);
    }
    return llvm::ArrayType::get(elem_ty, static_cast<uint64_t>(t.array_size));
}

static llvm::Type* get_pool_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Pool expects a single type argument: Pool<T>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return get_pool_type_for(cg, elem_ty);
}

static llvm::Type* get_handle_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Handle expects a single type argument: Handle<T>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return get_handle_type_for(cg, elem_ty);
}

static llvm::Type* get_ref_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Ref expects a single type argument: Ref<T>");
        return nullptr;
    }
    if (t.params[0].kind == TypeKind::Void) {
        add_error(cg, line, "cannot create Ref<void>");
        return nullptr;
    }
    if (t.params[0].kind == TypeKind::Ref) {
        add_error(cg, line, "nested Ref<Ref<T>> is not allowed");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return get_ref_type_for(cg, elem_ty);
}
static llvm::Type* lower_type(CpuCodegen& cg, const Type& t, int line) {
    llvm::Type* f32 = llvm::Type::getFloatTy(cg.ctx);
    switch (t.kind) {
        case TypeKind::Int:     return llvm::Type::getInt32Ty(cg.ctx);
        case TypeKind::Float:   return f32;
        case TypeKind::Bool:    return llvm::Type::getInt1Ty(cg.ctx);
        case TypeKind::String:  return llvm::PointerType::getUnqual(cg.ctx);
        case TypeKind::Void:    return llvm::Type::getVoidTy(cg.ctx);
        case TypeKind::Vector2: return llvm::ArrayType::get(f32, 2);
        case TypeKind::Vector3: return llvm::ArrayType::get(f32, 3);
        case TypeKind::Vector4: return llvm::ArrayType::get(f32, 4);
        case TypeKind::Matrix2: return llvm::ArrayType::get(llvm::ArrayType::get(f32, 2), 2);
        case TypeKind::Matrix3: return llvm::ArrayType::get(llvm::ArrayType::get(f32, 3), 3);
        case TypeKind::Matrix4: return llvm::ArrayType::get(llvm::ArrayType::get(f32, 4), 4);
        case TypeKind::Buffer:  return llvm::Type::getInt32Ty(cg.ctx);
        case TypeKind::Arena:   return get_arena_type(cg);
        case TypeKind::Pool:    return get_pool_type(cg, t, line);
        case TypeKind::Handle:  return get_handle_type(cg, t, line);
        case TypeKind::Tuple:   return lower_tuple_type(cg, t, line);
        case TypeKind::Struct:  return lower_struct_type(cg, t, line);
        case TypeKind::Array:   return lower_array_type(cg, t, line);
        case TypeKind::Ref:     return get_ref_type(cg, t, line);
        case TypeKind::Ptr:
            add_error(cg, line, "type '" + t.name + "<T>' is not implemented yet");
            return nullptr;
    }
    return nullptr;
}

static std::string mangle_fn_name(const std::string& name, bool no_gfx) {
    if (name == INIT_FUNC_NAME_CODE) return no_gfx ? "main" : INIT_FUNC_NAME;
    if (name == LOOP_FUNC_NAME_CODE) return LOOP_FUNC_NAME;
    return name;
}

// --- Declarations ---

static void declare_runtime(CpuCodegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i32_ty  = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty  = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Type* f32_ty  = llvm::Type::getFloatTy(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_window = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty, i32_ty, ptr_ty}, false),
        llvm::Function::ExternalLinkage, WINDOW_FUNC_NAME, cg.mod);

    cg.rt_clear = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {f32_ty, f32_ty, f32_ty, f32_ty}, false),
        llvm::Function::ExternalLinkage, CLEAR_FUNC_NAME, cg.mod);

    cg.rt_create_buffer = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty, i64_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, CREATE_BUFFER_FUNC_NAME, cg.mod);

    cg.rt_draw = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, DRAW_FUNC_NAME, cg.mod);

    cg.rt_print_i32 = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_I32_FUNC_NAME, cg.mod);

    cg.rt_print_f32 = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {f32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_F32_FUNC_NAME, cg.mod);

    cg.rt_print_str = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_STR_FUNC_NAME, cg.mod);

    cg.rt_print_vec = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_VEC_FUNC_NAME, cg.mod);
}

static void declare_arena_runtime(CpuCodegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i64_ty  = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_arena_new = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {i64_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_NEW_FUNC_NAME, cg.mod);

    cg.rt_arena_alloc = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {ptr_ty, i64_ty, i64_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_ALLOC_FUNC_NAME, cg.mod);

    cg.rt_arena_reset = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_RESET_FUNC_NAME, cg.mod);

    cg.rt_arena_free = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_FREE_FUNC_NAME, cg.mod);

    cg.rt_frame_arena = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {}, false),
        llvm::Function::ExternalLinkage, FRAME_ARENA_FUNC_NAME, cg.mod);

    cg.rt_frame_reset = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {}, false),
        llvm::Function::ExternalLinkage, FRAME_RESET_FUNC_NAME, cg.mod);
}

static void declare_pool_runtime(CpuCodegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i32_ty  = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty  = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_pool_new = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {i64_ty, i64_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, POOL_NEW_FUNC_NAME, cg.mod);

    cg.rt_pool_add = llvm::Function::Create(
        llvm::FunctionType::get(i64_ty, {ptr_ty, ptr_ty}, false),
        llvm::Function::ExternalLinkage, POOL_ADD_FUNC_NAME, cg.mod);

    cg.rt_pool_remove = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty, i32_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, POOL_REMOVE_FUNC_NAME, cg.mod);

    cg.rt_pool_valid = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty, i32_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, POOL_VALID_FUNC_NAME, cg.mod);

    cg.rt_pool_get = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {ptr_ty, i32_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, POOL_GET_FUNC_NAME, cg.mod);

    cg.rt_pool_count = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, POOL_COUNT_FUNC_NAME, cg.mod);

    cg.rt_pool_reset = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, POOL_RESET_FUNC_NAME, cg.mod);

    cg.rt_pool_free = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, POOL_FREE_FUNC_NAME, cg.mod);
}

static void emit_structs(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const StructDecl& st : m.ast.structs) {
            cg.structs[st.name] = llvm::StructType::create(cg.ctx, st.name);
            cg.struct_decls[st.name] = &st;
        }
    }

    for (const LoadedModule& m : modules) {
        for (const StructDecl& st : m.ast.structs) {
            std::vector<llvm::Type*> field_types;
            for (const Field& f : st.fields) {
                llvm::Type* ft = lower_type(cg, f.type, f.line);
                if (!ft) return;
                field_types.push_back(ft);
            }
            cg.structs[st.name]->setBody(field_types, false);
        }
    }
}

static void emit_globals(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const GlobalDecl& g : m.ast.globals) {
            if (!g.has_type) {
                add_error(cg, g.line, "global '" + g.name + "' requires an explicit type");
                continue;
            }
            llvm::Type* ty = lower_type(cg, g.type, g.line);
            if (!ty) continue;
            if (get_ref_elem_type(cg, ty)) {
                add_error(cg, g.line, "global '" + g.name + "' cannot have type Ref<T>; use Handle<T> or Ptr<T>");
                continue;
            }

            std::string sym_name = m.id.empty() ? g.name : (m.id + "__" + g.name);
            llvm::Constant* init_val = llvm::Constant::getNullValue(ty);
            auto* gv = new llvm::GlobalVariable(
                cg.mod, ty, false, llvm::GlobalValue::InternalLinkage, init_val, sym_name);
            cg.mod_globals[m.id][g.name] = {gv, ty};
        }
    }
}

// --- Expressions ---

struct LValue {
    llvm::Value* ptr = nullptr;
    llvm::Type* type = nullptr;
    bool from_local_stack = false;
};

static llvm::Value* emit_expr(CpuCodegen& cg, const Expr& e);
static LValue emit_lvalue(CpuCodegen& cg, const Expr& e, bool report_errors = true);

static bool can_attempt_lvalue(const Expr& e) {
    return e.kind == ExprKind::Ident ||
           e.kind == ExprKind::FieldAccess ||
           e.kind == ExprKind::Index;
}

static LValue unwrap_ref_lvalue(CpuCodegen& cg, LValue lv) {
    while (lv.ptr && lv.type) {
        llvm::Type* ref_elem = get_ref_elem_type(cg, lv.type);
        if (!ref_elem) break;
        llvm::Value* ref_val = cg.builder.CreateLoad(lv.type, lv.ptr, "ref.unwrap");
        lv.ptr = unpack_ref(cg, ref_val);
        lv.type = ref_elem;
        lv.from_local_stack = false;
    }
    return lv;
}

static LValue emit_lvalue(CpuCodegen& cg, const Expr& e, bool report_errors) {
    auto fail = [&](int line, const std::string& msg) -> LValue {
        if (report_errors) add_error(cg, line, msg);
        return {};
    };

    if (e.kind == ExprKind::Ident) {
        const VarSlot* slot = lookup_var(cg, e.text);
        if (!slot) {
            return fail(e.line, "undeclared variable '" + e.text + "'");
        }
        bool is_local = (cg.locals.find(e.text) != cg.locals.end());
        return unwrap_ref_lvalue(cg, {slot->ptr, slot->type, is_local});
    }

    if (e.kind == ExprKind::FieldAccess) {
        LValue base_lv;
        if (can_attempt_lvalue(e.args[0])) {
            base_lv = emit_lvalue(cg, e.args[0], report_errors);
        } else {
            llvm::Value* base_val = emit_expr(cg, e.args[0]);
            if (!base_val) return {};
            if (llvm::Type* ref_elem = get_ref_elem_type(cg, base_val->getType())) {
                base_lv = {unpack_ref(cg, base_val), ref_elem, false};
            } else {
                return fail(e.line, "expression is not addressable for field access '." + e.text + "'");
            }
        }
        if (!base_lv.ptr) return {};
        base_lv = unwrap_ref_lvalue(cg, base_lv);

        if (auto* st = llvm::dyn_cast<llvm::StructType>(base_lv.type)) {
            auto dit = cg.struct_decls.find(st->getName().str());
            int idx = (dit != cg.struct_decls.end()) ? find_field_index(*dit->second, e.text) : -1;
            if (idx < 0) {
                return fail(e.line, "cannot access field '." + e.text + "'");
            }
            llvm::Value* field_ptr = cg.builder.CreateStructGEP(
                st, base_lv.ptr, static_cast<unsigned>(idx), e.text + ".ptr");
            llvm::Type* field_ty = st->getElementType(static_cast<unsigned>(idx));
            return unwrap_ref_lvalue(cg, {field_ptr, field_ty, base_lv.from_local_stack});
        }

        if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(base_lv.type)) {
            if (e.text.size() == 1) {
                int idx = swizzle_index(e.text[0]);
                if (idx >= 0 && static_cast<uint64_t>(idx) < arr_ty->getNumElements()) {
                    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
                    llvm::Value* comp_ptr = cg.builder.CreateInBoundsGEP(
                        arr_ty, base_lv.ptr,
                        {llvm::ConstantInt::get(i32_ty, 0), llvm::ConstantInt::get(i32_ty, idx)},
                        e.text + ".ptr");
                    return {comp_ptr, arr_ty->getElementType(), base_lv.from_local_stack};
                }
            }
        }

        return fail(e.line, "cannot access field '." + e.text + "'");
    }

    if (e.kind == ExprKind::Index) {
        llvm::Value* idx = deref_if_ref(cg, emit_expr(cg, e.args[1]));
        if (!idx) return {};

        if (can_attempt_lvalue(e.args[0])) {
            LValue base_lv = emit_lvalue(cg, e.args[0], report_errors);
            if (!base_lv.ptr) return {};
            base_lv = unwrap_ref_lvalue(cg, base_lv);

            if (llvm::Type* elem_ty = get_dyn_array_elem_type(cg, base_lv.type)) {
                llvm::Value* arr = cg.builder.CreateLoad(base_lv.type, base_lv.ptr, "arr");
                llvm::Value* data_ptr = cg.builder.CreateExtractValue(arr, {0}, "arr.ptr");
                llvm::Value* elem_ptr = cg.builder.CreateInBoundsGEP(elem_ty, data_ptr, {idx}, "elem.ptr");
                return unwrap_ref_lvalue(cg, {elem_ptr, elem_ty, false});
            }
            if (llvm::Type* elem_ty = get_pool_elem_type(cg, base_lv.type)) {
                llvm::StructType* handle_ty = get_handle_type_for(cg, elem_ty);
                idx = coerce_to_type(cg, idx, handle_ty, &e.args[1]);
                if (idx->getType() != handle_ty) {
                    return fail(e.args[1].line, "Pool index must be a matching Handle<T>");
                }
                llvm::Value* pool_val = cg.builder.CreateLoad(base_lv.type, base_lv.ptr, "pool");
                llvm::Value* pool_ptr = unpack_pool(cg, pool_val);
                llvm::Value* elem_ptr = cg.builder.CreateCall(
                    cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, idx), unpack_handle_gen(cg, idx)}, "pool.slot");
                return unwrap_ref_lvalue(cg, {elem_ptr, elem_ty, false});
            }
            if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(base_lv.type)) {
                llvm::Value* zero = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), 0);
                llvm::Value* elem_ptr = cg.builder.CreateInBoundsGEP(arr_ty, base_lv.ptr, {zero, idx}, "elem.ptr");
                return unwrap_ref_lvalue(cg, {elem_ptr, arr_ty->getElementType(), base_lv.from_local_stack});
            }
            return fail(e.line, "cannot index non-array/non-pool expression");
        }

        llvm::Value* base_val = deref_if_ref(cg, emit_expr(cg, e.args[0]));
        if (!base_val) return {};
        if (llvm::Type* elem_ty = get_dyn_array_elem_type(cg, base_val->getType())) {
            llvm::Value* data_ptr = cg.builder.CreateExtractValue(base_val, {0}, "arr.ptr");
            llvm::Value* elem_ptr = cg.builder.CreateInBoundsGEP(elem_ty, data_ptr, {idx}, "elem.ptr");
            return unwrap_ref_lvalue(cg, {elem_ptr, elem_ty, false});
        }
        if (llvm::Type* elem_ty = get_pool_elem_type(cg, base_val->getType())) {
            llvm::StructType* handle_ty = get_handle_type_for(cg, elem_ty);
            idx = coerce_to_type(cg, idx, handle_ty, &e.args[1]);
            if (idx->getType() != handle_ty) {
                return fail(e.args[1].line, "Pool index must be a matching Handle<T>");
            }
            llvm::Value* pool_ptr = unpack_pool(cg, base_val);
            llvm::Value* elem_ptr = cg.builder.CreateCall(
                cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, idx), unpack_handle_gen(cg, idx)}, "pool.slot");
            return unwrap_ref_lvalue(cg, {elem_ptr, elem_ty, false});
        }
    }

    return fail(e.line, "expression is not assignable");
}

static llvm::Value* emit_expr_for_type(CpuCodegen& cg, const Expr& expr,
                                       llvm::Type* dst_ty, bool* out_from_local_stack = nullptr) {
    if (out_from_local_stack) *out_from_local_stack = false;
    if (llvm::Type* ref_elem = get_ref_elem_type(cg, dst_ty)) {
        if (can_attempt_lvalue(expr) && !(expr.kind == ExprKind::Ident && expr.text == FRAME_ARENA_NAME)) {
            LValue lv = emit_lvalue(cg, expr, true);
            if (!lv.ptr) return nullptr;
            if (lv.type != ref_elem) {
                add_error(cg, expr.line, "Ref<T> target type mismatch");
                return nullptr;
            }
            if (out_from_local_stack) *out_from_local_stack = lv.from_local_stack;
            return pack_ref(cg, llvm::cast<llvm::StructType>(dst_ty), lv.ptr);
        }

        llvm::Value* v = emit_expr(cg, expr);
        if (!v) return nullptr;
        if (v->getType() == dst_ty) return v;
        if (v->getType() == get_null_type(cg)) {
            add_error(cg, expr.line, "cannot bind non-null Ref<T> to 'null'");
            return nullptr;
        }
        if (v->getType() == ref_elem) {
            add_error(cg, expr.line, "cannot bind Ref<T> to a temporary value; pass a variable, field, or element");
            return nullptr;
        }
        return v;
    }

    llvm::Value* v = emit_expr(cg, expr);
    if (!v) return nullptr;
    return coerce_to_type(cg, v, dst_ty, &expr);
}

static llvm::Value* emit_ident(CpuCodegen& cg, const Expr& e) {
    const VarSlot* slot = lookup_var(cg, e.text);
    if (!slot) {
        if (e.text == FRAME_ARENA_NAME) {
            llvm::Value* ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
            return pack_arena(cg, ptr);
        }
        add_error(cg, e.line, "undeclared variable '" + e.text + "'");
        return nullptr;
    }
    return cg.builder.CreateLoad(slot->type, slot->ptr, e.text);
}

static llvm::Value* emit_unary_minus(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;
    if (v->getType()->isFloatTy())   return cg.builder.CreateFNeg(v);
    if (v->getType()->isIntegerTy()) return cg.builder.CreateNeg(v);
    add_error(cg, e.line, "unary '-' only supported on int/float");
    return nullptr;
}

static llvm::Value* emit_vec_ctor(CpuCodegen& cg, const Expr& e, unsigned dim) {
    std::vector<llvm::Value*> comps;
    for (const Expr& arg : e.args) {
        llvm::Value* v = deref_if_ref(cg, emit_expr(cg, arg));
        if (!v) return nullptr;
        if (v->getType()->isFloatTy()) {
            comps.push_back(v);
        } else if (auto* arr = llvm::dyn_cast<llvm::ArrayType>(v->getType())) {
            for (unsigned i = 0; i < arr->getNumElements(); i++) {
                comps.push_back(cg.builder.CreateExtractValue(v, {i}));
            }
        } else {
            add_error(cg, arg.line, "invalid argument to vec constructor");
            return nullptr;
        }
    }

    if (comps.size() == 1 && dim > 1) {
        comps.resize(dim, comps[0]);
    }
    if (comps.size() != dim) {
        add_error(cg, e.line, "vec" + std::to_string(dim) + " expects " +
                              std::to_string(dim) + " floats, got " +
                              std::to_string(comps.size()));
        return nullptr;
    }

    llvm::Type* vec_ty = llvm::ArrayType::get(llvm::Type::getFloatTy(cg.ctx), dim);
    llvm::Value* agg = llvm::PoisonValue::get(vec_ty);
    for (unsigned i = 0; i < dim; i++) {
        agg = cg.builder.CreateInsertValue(agg, comps[i], {i});
    }
    return agg;
}

static llvm::Value* emit_window_call(CpuCodegen& cg, const Expr& e) {
    if (e.args.size() != 3) {
        add_error(cg, e.line, "window() expects 3 arguments");
        return nullptr;
    }
    llvm::Value* w = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Value* h = deref_if_ref(cg, emit_expr(cg, e.args[1]));
    llvm::Value* title = deref_if_ref(cg, emit_expr(cg, e.args[2]));
    if (!w || !h || !title) return nullptr;
    return cg.builder.CreateCall(cg.rt_window, {w, h, title});
}

static llvm::Value* emit_clear_call(CpuCodegen& cg, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "clear() expects 1 vec4 argument");
        return nullptr;
    }
    llvm::Value* col = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!col) return nullptr;
    llvm::Value* r = cg.builder.CreateExtractValue(col, {0});
    llvm::Value* g = cg.builder.CreateExtractValue(col, {1});
    llvm::Value* b = cg.builder.CreateExtractValue(col, {2});
    llvm::Value* a = cg.builder.CreateExtractValue(col, {3});
    return cg.builder.CreateCall(cg.rt_clear, {r, g, b, a});
}

static llvm::Value* emit_print_call(CpuCodegen& cg, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "print() expects 1 argument");
        return nullptr;
    }
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;

    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy(32)) return cg.builder.CreateCall(cg.rt_print_i32, {v});
    if (ty->isFloatTy())     return cg.builder.CreateCall(cg.rt_print_f32, {v});
    if (ty->isPointerTy())   return cg.builder.CreateCall(cg.rt_print_str, {v});
    if (ty->isIntegerTy(1)) {
        llvm::Value* s = cg.builder.CreateSelect(
            v, cg.builder.CreateGlobalString("true"), cg.builder.CreateGlobalString("false"));
        return cg.builder.CreateCall(cg.rt_print_str, {s});
    }
    if (auto* arr = llvm::dyn_cast<llvm::ArrayType>(ty)) {
        if (arr->getElementType()->isFloatTy()) {
            llvm::Value* tmp = cg.builder.CreateAlloca(arr, nullptr, "print_vec");
            cg.builder.CreateStore(v, tmp);
            llvm::Value* n = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), arr->getNumElements());
            return cg.builder.CreateCall(cg.rt_print_vec, {tmp, n});
        }
    }

    add_error(cg, e.line, "print() does not support this type");
    return nullptr;
}

static llvm::Value* emit_fn_call(CpuCodegen& cg, llvm::Function* fn, const Expr& e) {
    llvm::FunctionType* fn_ty = fn->getFunctionType();
    if (e.args.size() != fn_ty->getNumParams()) {
        add_error(cg, e.line, "function '" + e.text + "' expects " +
                              std::to_string(fn_ty->getNumParams()) + " arguments, got " +
                              std::to_string(e.args.size()));
        return nullptr;
    }
    std::vector<llvm::Value*> args;
    for (size_t i = 0; i < e.args.size(); i++) {
        llvm::Type* param_ty = fn_ty->getParamType(static_cast<unsigned>(i));
        llvm::Value* v = emit_expr_for_type(cg, e.args[i], param_ty);
        if (!v) return nullptr;
        if (v->getType() != param_ty) {
            add_error(cg, e.args[i].line, "argument " + std::to_string(i + 1) +
                                          " type mismatch in call to '" + e.text + "'");
            return nullptr;
        }
        args.push_back(v);
    }
    return cg.builder.CreateCall(fn, args);
}

static llvm::Value* emit_user_call(CpuCodegen& cg, const Expr& e) {
    auto& fns = cg.mod_functions[cg.current_mod->id];
    auto it = fns.find(e.text);
    if (it == fns.end()) {
        add_error(cg, e.line, "unknown function '" + e.text + "'");
        return nullptr;
    }
    return emit_fn_call(cg, it->second, e);
}

static llvm::Value* emit_call(CpuCodegen& cg, const Expr& e) {
    switch (lookup_builtin_call(e.text)) {
        case BuiltinCall::Vec2:   return emit_vec_ctor(cg, e, 2);
        case BuiltinCall::Vec3:   return emit_vec_ctor(cg, e, 3);
        case BuiltinCall::Vec4:   return emit_vec_ctor(cg, e, 4);
        case BuiltinCall::Window: return emit_window_call(cg, e);
        case BuiltinCall::Clear:  return emit_clear_call(cg, e);
        case BuiltinCall::Print:  return emit_print_call(cg, e);
        case BuiltinCall::None:   return emit_user_call(cg, e);
    }
    return nullptr;
}

static llvm::Value* emit_buffer_from(CpuCodegen& cg, const Expr& e) {
    if (e.type.params.size() != 1 || e.args.size() != 1) {
        add_error(cg, e.line, "Buffer<T>::from() expects a single array");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, e.type.params[0], e.line);
    if (!elem_ty) return nullptr;

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);

    if (e.args[0].kind == ExprKind::Array) {
        const Expr& arr_expr = e.args[0];
        uint64_t count = arr_expr.args.size();
        llvm::ArrayType* arr_ty = llvm::ArrayType::get(elem_ty, count);
        llvm::Value* buf_ptr = create_entry_alloca(cg, arr_ty, "buf_data");

        llvm::Value* zero = llvm::ConstantInt::get(i32_ty, 0);
        for (uint64_t i = 0; i < count; i++) {
            llvm::Value* elem_val = emit_expr(cg, arr_expr.args[i]);
            if (!elem_val) return nullptr;
            llvm::Value* idx = llvm::ConstantInt::get(i32_ty, i);
            llvm::Value* slot = cg.builder.CreateInBoundsGEP(arr_ty, buf_ptr, {zero, idx});
            cg.builder.CreateStore(elem_val, slot);
        }

        uint64_t byte_size = cg.mod.getDataLayout().getTypeAllocSize(arr_ty);
        llvm::Value* size_val = llvm::ConstantInt::get(i64_ty, byte_size);
        llvm::Value* count_val = llvm::ConstantInt::get(i32_ty, count);
        return cg.builder.CreateCall(cg.rt_create_buffer, {buf_ptr, size_val, count_val}, "buf_handle");
    }

    llvm::Value* src = emit_expr(cg, e.args[0]);
    if (!src) return nullptr;

    llvm::StructType* dyn_ty = get_dyn_array_type(cg, elem_ty);
    src = coerce_to_type(cg, src, dyn_ty, &e.args[0]);

    if (src->getType() == dyn_ty) {
        llvm::Value* data_ptr = cg.builder.CreateExtractValue(src, {0}, "arr.ptr");
        llvm::Value* count_val = cg.builder.CreateExtractValue(src, {1}, "arr.len");
        uint64_t elem_bytes = cg.mod.getDataLayout().getTypeAllocSize(elem_ty);
        llvm::Value* count_i64 = cg.builder.CreateSExt(count_val, i64_ty);
        llvm::Value* byte_size = cg.builder.CreateMul(
            count_i64, llvm::ConstantInt::get(i64_ty, elem_bytes), "buf.bytes");
        return cg.builder.CreateCall(cg.rt_create_buffer, {data_ptr, byte_size, count_val}, "buf_handle");
    }

    add_error(cg, e.line, "Buffer<T>::from() expects an Array<T> or Array<T, N> with matching element type");
    return nullptr;
}

static llvm::Value* emit_arena_alloc_array(CpuCodegen& cg, llvm::Value* arena_ptr, const Expr& e) {
    if (e.type_args.size() != 1) {
        add_error(cg, e.line, "alloc expects a single type argument: arena::alloc<T>(count)");
        return nullptr;
    }
    if (e.args.size() != 1) {
        add_error(cg, e.line, "alloc<T>(count) expects 1 count argument");
        return nullptr;
    }

    llvm::Type* elem_ty = lower_type(cg, e.type_args[0], e.line);
    if (!elem_ty) return nullptr;

    llvm::Value* count_val = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!count_val) return nullptr;
    if (!count_val->getType()->isIntegerTy(32)) {
        add_error(cg, e.args[0].line, "alloc<T>(count) expects an int count");
        return nullptr;
    }

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);
    llvm::Value* is_neg = cg.builder.CreateICmpSLT(count_val, zero32);
    llvm::Value* safe_count = cg.builder.CreateSelect(is_neg, zero32, count_val, "alloc.count");

    const llvm::DataLayout& dl = cg.mod.getDataLayout();
    uint64_t elem_size = dl.getTypeAllocSize(elem_ty);
    uint64_t elem_align = dl.getABITypeAlign(elem_ty).value();

    llvm::Value* count_i64 = cg.builder.CreateZExt(safe_count, i64_ty);
    llvm::Value* total_bytes = cg.builder.CreateMul(
        count_i64, llvm::ConstantInt::get(i64_ty, elem_size), "alloc.bytes");
    llvm::Value* align_val = llvm::ConstantInt::get(i64_ty, elem_align);

    llvm::Value* raw_ptr = cg.builder.CreateCall(
        cg.rt_arena_alloc, {arena_ptr, total_bytes, align_val}, "arena.mem");

    llvm::StructType* arr_ty = get_dyn_array_type(cg, elem_ty);
    llvm::Value* arr = llvm::PoisonValue::get(arr_ty);
    arr = cg.builder.CreateInsertValue(arr, raw_ptr, {0});
    arr = cg.builder.CreateInsertValue(arr, safe_count, {1}, "arr");
    return arr;
}

static llvm::Value* emit_arena_alloc_one(CpuCodegen& cg, llvm::Value* arena_ptr, const Expr& e) {
    if (e.type_args.size() != 1) {
        add_error(cg, e.line, "alloc_one expects a single type argument: arena::alloc_one<T>()");
        return nullptr;
    }
    if (!e.args.empty()) {
        add_error(cg, e.line, "alloc_one<T>() takes no arguments");
        return nullptr;
    }
    if (e.type_args[0].kind == TypeKind::Void || e.type_args[0].kind == TypeKind::Ref) {
        add_error(cg, e.line, "cannot allocate '" + e.type_args[0].name + "' with alloc_one");
        return nullptr;
    }

    llvm::Type* elem_ty = lower_type(cg, e.type_args[0], e.line);
    if (!elem_ty) return nullptr;

    const llvm::DataLayout& dl = cg.mod.getDataLayout();
    uint64_t elem_size = dl.getTypeAllocSize(elem_ty);
    uint64_t elem_align = dl.getABITypeAlign(elem_ty).value();

    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* raw_ptr = cg.builder.CreateCall(
        cg.rt_arena_alloc,
        {arena_ptr, llvm::ConstantInt::get(i64_ty, elem_size), llvm::ConstantInt::get(i64_ty, elem_align)},
        "arena.one");
    return pack_ref(cg, get_ref_type_for(cg, elem_ty), raw_ptr);
}

static llvm::Value* emit_arena_new(CpuCodegen& cg, const Expr& e) {
    if (e.args.size() > 1) {
        add_error(cg, e.line, "Arena::new() expects 0 or 1 (initial_bytes) argument");
        return nullptr;
    }
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* cap_val = llvm::ConstantInt::get(i64_ty, 0);
    if (e.args.size() == 1) {
        llvm::Value* arg = emit_expr(cg, e.args[0]);
        if (!arg) return nullptr;
        if (!arg->getType()->isIntegerTy()) {
            add_error(cg, e.args[0].line, "Arena::new(initial_bytes) expects an int");
            return nullptr;
        }
        llvm::Value* zero32 = llvm::ConstantInt::get(arg->getType(), 0);
        llvm::Value* safe = cg.builder.CreateSelect(
            cg.builder.CreateICmpSLT(arg, zero32), zero32, arg);
        cap_val = cg.builder.CreateZExt(safe, i64_ty);
    }
    llvm::Value* raw_ptr = cg.builder.CreateCall(cg.rt_arena_new, {cap_val}, "arena.new");
    return pack_arena(cg, raw_ptr);
}

static llvm::Value* emit_arena_instance_call(CpuCodegen& cg, const VarSlot* slot, const Expr& e) {
    llvm::Value* arena_val = cg.builder.CreateLoad(slot->type, slot->ptr, e.type.name);
    llvm::Value* arena_ptr = unpack_arena(cg, arena_val);

    if (e.text == METHOD_ALLOC) {
        return emit_arena_alloc_array(cg, arena_ptr, e);
    }
    if (e.text == METHOD_ALLOC_ONE) {
        return emit_arena_alloc_one(cg, arena_ptr, e);
    }
    if (e.text == METHOD_RESET) {
        if (!e.args.empty()) {
            add_error(cg, e.line, "Arena::reset() takes no arguments");
            return nullptr;
        }
        return cg.builder.CreateCall(cg.rt_arena_reset, {arena_ptr});
    }
    if (e.text == METHOD_FREE) {
        if (!e.args.empty()) {
            add_error(cg, e.line, "Arena::free() takes no arguments");
            return nullptr;
        }
        llvm::Value* call = cg.builder.CreateCall(cg.rt_arena_free, {arena_ptr});
        cg.builder.CreateStore(llvm::Constant::getNullValue(slot->type), slot->ptr);
        return call;
    }

    add_error(cg, e.line, "Arena has no method '" + e.text + "'");
    return nullptr;
}

static llvm::Value* emit_frame_call(CpuCodegen& cg, const Expr& e) {
    if (e.text == METHOD_ALLOC) {
        llvm::Value* arena_ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
        return emit_arena_alloc_array(cg, arena_ptr, e);
    }
    if (e.text == METHOD_ALLOC_ONE) {
        llvm::Value* arena_ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
        return emit_arena_alloc_one(cg, arena_ptr, e);
    }
    if (e.text == METHOD_RESET) {
        if (!e.args.empty()) {
            add_error(cg, e.line, "frame::reset() takes no arguments");
            return nullptr;
        }
        return cg.builder.CreateCall(cg.rt_frame_reset, {});
    }
    add_error(cg, e.line, "frame arena has no method '" + e.text + "'");
    return nullptr;
}

static llvm::Value* emit_module_call(CpuCodegen& cg, const Expr& e) {
    auto iit = cg.current_mod->imports.find(e.type.name);
    if (iit == cg.current_mod->imports.end()) {
        add_error(cg, e.line, "unknown module '" + e.type.name + "' in '" + e.type.name + "::" + e.text + "'");
        return nullptr;
    }
    auto& fns = cg.mod_functions[iit->second];
    auto fit = fns.find(e.text);
    if (fit == fns.end()) {
        add_error(cg, e.line, "module '" + e.type.name + "' has no function '" + e.text + "'");
        return nullptr;
    }
    return emit_fn_call(cg, fit->second, e);
}

static llvm::Value* emit_pool_new(CpuCodegen& cg, const Expr& e) {
    llvm::Type* lowered = get_pool_type(cg, e.type, e.line);
    if (!lowered) return nullptr;
    auto* pool_ty = llvm::cast<llvm::StructType>(lowered);
    llvm::Type* elem_ty = get_pool_elem_type(cg, pool_ty);
    if (!elem_ty) return nullptr;

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);

    size_t cap_arg_idx = 0;
    if (!e.args.empty() && e.args[0].kind == ExprKind::Ident && !lookup_var(cg, e.args[0].text)) {
        const std::string& policy = e.args[0].text;
        if (policy == "MANUAL") {
            cap_arg_idx = 1;
        } else if (policy == "SCOPE" || policy == "FUNC" || policy == "CHAIN") {
            add_error(cg, e.args[0].line, "lifetime mode '" + policy + "' is not implemented yet (use MANUAL)");
            return nullptr;
        }
    }

    if (e.args.size() > cap_arg_idx + 1) {
        add_error(cg, e.line, "Pool<T>::new() expects optional lifetime policy and/or initial capacity");
        return nullptr;
    }

    llvm::Value* cap_val = llvm::ConstantInt::get(i32_ty, 0);
    if (cap_arg_idx < e.args.size()) {
        llvm::Value* arg = emit_expr(cg, e.args[cap_arg_idx]);
        if (!arg) return nullptr;
        if (!arg->getType()->isIntegerTy(32)) {
            add_error(cg, e.args[cap_arg_idx].line, "Pool<T>::new(initial_cap) expects an int capacity");
            return nullptr;
        }
        llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);
        cap_val = cg.builder.CreateSelect(
            cg.builder.CreateICmpSLT(arg, zero32), zero32, arg, "pool.cap");
    }

    const llvm::DataLayout& dl = cg.mod.getDataLayout();
    uint64_t elem_size = dl.getTypeAllocSize(elem_ty);
    uint64_t elem_align = dl.getABITypeAlign(elem_ty).value();

    llvm::Value* size_val = llvm::ConstantInt::get(i64_ty, elem_size);
    llvm::Value* align_val = llvm::ConstantInt::get(i64_ty, elem_align);
    llvm::Value* raw_ptr = cg.builder.CreateCall(
        cg.rt_pool_new, {size_val, align_val, cap_val}, "pool.new");
    return pack_pool(cg, pool_ty, raw_ptr);
}

static llvm::Value* emit_pool_handle_arg(CpuCodegen& cg, llvm::Type* elem_ty,
                                         const Expr& arg_expr, const std::string& method) {
    llvm::StructType* handle_ty = get_handle_type_for(cg, elem_ty);
    llvm::Value* h = emit_expr(cg, arg_expr);
    if (!h) return nullptr;
    h = coerce_to_type(cg, h, handle_ty, &arg_expr);
    if (h->getType() != handle_ty) {
        add_error(cg, arg_expr.line, "Pool::" + method + "() expects a matching Handle<T>");
        return nullptr;
    }
    return h;
}

static llvm::Value* emit_pool_instance_call(CpuCodegen& cg, const VarSlot* slot,
                                            llvm::Type* elem_ty, const Expr& e) {
    llvm::Value* pool_val = cg.builder.CreateLoad(slot->type, slot->ptr, e.type.name);
    llvm::Value* pool_ptr = unpack_pool(cg, pool_val);
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);

    if (e.text == METHOD_ADD) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::add() expects 1 element argument");
            return nullptr;
        }
        llvm::Value* val = emit_expr(cg, e.args[0]);
        if (!val) return nullptr;
        val = coerce_to_type(cg, val, elem_ty, &e.args[0]);
        if (val->getType() != elem_ty) {
            add_error(cg, e.args[0].line, "element type mismatch in Pool::add()");
            return nullptr;
        }

        llvm::Value* tmp = create_entry_alloca(cg, elem_ty, "pool.in");
        cg.builder.CreateStore(val, tmp);
        llvm::Value* packed = cg.builder.CreateCall(cg.rt_pool_add, {pool_ptr, tmp}, "pool.h64");

        llvm::Value* idx = cg.builder.CreateTrunc(packed, i32_ty, "handle.idx");
        llvm::Value* gen64 = cg.builder.CreateLShr(packed, llvm::ConstantInt::get(i64_ty, 32));
        llvm::Value* gen = cg.builder.CreateTrunc(gen64, i32_ty, "handle.gen");
        return pack_handle(cg, get_handle_type_for(cg, elem_ty), idx, gen);
    }

    if (e.text == METHOD_REMOVE) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::remove() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_REMOVE);
        if (!h) return nullptr;
        llvm::Value* idx = unpack_handle_index(cg, h);
        llvm::Value* gen = unpack_handle_gen(cg, h);
        llvm::Value* res = cg.builder.CreateCall(cg.rt_pool_remove, {pool_ptr, idx, gen}, "pool.rm");
        return cg.builder.CreateICmpNE(res, zero32, "pool.removed");
    }

    if (e.text == METHOD_VALID) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::valid() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_VALID);
        if (!h) return nullptr;
        llvm::Value* idx = unpack_handle_index(cg, h);
        llvm::Value* gen = unpack_handle_gen(cg, h);
        llvm::Value* res = cg.builder.CreateCall(cg.rt_pool_valid, {pool_ptr, idx, gen}, "pool.ok");
        return cg.builder.CreateICmpNE(res, zero32, "pool.valid");
    }

    if (e.text == METHOD_GET) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::get() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_GET);
        if (!h) return nullptr;
        llvm::Value* idx = unpack_handle_index(cg, h);
        llvm::Value* gen = unpack_handle_gen(cg, h);
        llvm::Value* elem_ptr = cg.builder.CreateCall(cg.rt_pool_get, {pool_ptr, idx, gen}, "pool.slot");
        return cg.builder.CreateLoad(elem_ty, elem_ptr, "pool.elem");
    }

    if (e.text == METHOD_REF) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::ref() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_REF);
        if (!h) return nullptr;
        llvm::Value* idx = unpack_handle_index(cg, h);
        llvm::Value* gen = unpack_handle_gen(cg, h);
        llvm::Value* elem_ptr = cg.builder.CreateCall(cg.rt_pool_get, {pool_ptr, idx, gen}, "pool.slot");
        return pack_ref(cg, get_ref_type_for(cg, elem_ty), elem_ptr);
    }

    if (e.text == METHOD_SET) {
        if (e.args.size() != 2) {
            add_error(cg, e.line, "Pool::set() expects (Handle<T>, T)");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_SET);
        if (!h) return nullptr;
        llvm::Value* val = emit_expr(cg, e.args[1]);
        if (!val) return nullptr;
        val = coerce_to_type(cg, val, elem_ty, &e.args[1]);
        if (val->getType() != elem_ty) {
            add_error(cg, e.args[1].line, "element type mismatch in Pool::set()");
            return nullptr;
        }
        llvm::Value* idx = unpack_handle_index(cg, h);
        llvm::Value* gen = unpack_handle_gen(cg, h);
        llvm::Value* elem_ptr = cg.builder.CreateCall(cg.rt_pool_get, {pool_ptr, idx, gen}, "pool.slot");
        return cg.builder.CreateStore(val, elem_ptr);
    }

    if (e.text == METHOD_RESET) {
        if (!e.args.empty()) {
            add_error(cg, e.line, "Pool::reset() takes no arguments");
            return nullptr;
        }
        return cg.builder.CreateCall(cg.rt_pool_reset, {pool_ptr});
    }

    if (e.text == METHOD_FREE) {
        if (!e.args.empty()) {
            add_error(cg, e.line, "Pool::free() takes no arguments");
            return nullptr;
        }
        llvm::Value* call = cg.builder.CreateCall(cg.rt_pool_free, {pool_ptr});
        cg.builder.CreateStore(llvm::Constant::getNullValue(slot->type), slot->ptr);
        return call;
    }

    add_error(cg, e.line, "Pool has no method '" + e.text + "'");
    return nullptr;
}

static llvm::Value* emit_static_call(CpuCodegen& cg, const Expr& e) {
    if (e.type.kind == TypeKind::Buffer && e.text == METHOD_FROM) {
        return emit_buffer_from(cg, e);
    }
    if (e.type.kind == TypeKind::Arena && e.text == METHOD_NEW) {
        return emit_arena_new(cg, e);
    }
    if (e.type.kind == TypeKind::Pool && e.text == METHOD_NEW) {
        return emit_pool_new(cg, e);
    }
    if (const VarSlot* slot = lookup_var(cg, e.type.name)) {
        VarSlot target_slot = *slot;
        if (llvm::Type* ref_elem = get_ref_elem_type(cg, slot->type)) {
            llvm::Value* ref_val = cg.builder.CreateLoad(slot->type, slot->ptr, e.type.name);
            target_slot = {unpack_ref(cg, ref_val), ref_elem};
        }
        if (target_slot.type == get_arena_type(cg)) {
            return emit_arena_instance_call(cg, &target_slot, e);
        }
        if (llvm::Type* elem_ty = get_pool_elem_type(cg, target_slot.type)) {
            return emit_pool_instance_call(cg, &target_slot, elem_ty, e);
        }
    } else if (e.type.name == FRAME_ARENA_NAME) {
        return emit_frame_call(cg, e);
    }
    return emit_module_call(cg, e);
}

static llvm::Value* emit_struct_lit(CpuCodegen& cg, const Expr& e) {
    auto sit = cg.structs.find(e.text);
    auto dit = cg.struct_decls.find(e.text);
    if (sit == cg.structs.end() || dit == cg.struct_decls.end()) {
        add_error(cg, e.line, "unknown struct '" + e.text + "'");
        return nullptr;
    }

    llvm::Value* agg = llvm::PoisonValue::get(sit->second);
    for (size_t i = 0; i < e.field_names.size() && i < e.args.size(); i++) {
        int field_idx = find_field_index(*dit->second, e.field_names[i]);
        if (field_idx < 0) {
            add_error(cg, e.args[i].line, "struct '" + e.text + "' has no field '" + e.field_names[i] + "'");
            return nullptr;
        }
        llvm::Type* field_ty = sit->second->getElementType(static_cast<unsigned>(field_idx));
        llvm::Value* val = emit_expr_for_type(cg, e.args[i], field_ty);
        if (!val) return nullptr;
        if (val->getType() != field_ty) {
            add_error(cg, e.args[i].line, "type mismatch for field '" + e.field_names[i] + "' in struct '" + e.text + "'");
            return nullptr;
        }
        agg = cg.builder.CreateInsertValue(agg, val, {static_cast<unsigned>(field_idx)});
    }
    return agg;
}

static llvm::Value* emit_field_access(CpuCodegen& cg, const Expr& e) {
    if (can_attempt_lvalue(e.args[0]) && !(e.args[0].kind == ExprKind::Ident && e.args[0].text == FRAME_ARENA_NAME)) {
        size_t err_before = cg.errors->size();
        LValue base_lv = emit_lvalue(cg, e.args[0], false);
        if (base_lv.ptr) {
            base_lv = unwrap_ref_lvalue(cg, base_lv);
            if (auto* st = llvm::dyn_cast<llvm::StructType>(base_lv.type)) {
                if (get_handle_elem_type(cg, st)) {
                    llvm::Value* h = cg.builder.CreateLoad(st, base_lv.ptr, "handle");
                    if (e.text == "index") return unpack_handle_index(cg, h);
                    if (e.text == "gen")   return unpack_handle_gen(cg, h);
                }
                auto dit = cg.struct_decls.find(st->getName().str());
                int idx = (dit != cg.struct_decls.end()) ? find_field_index(*dit->second, e.text) : -1;
                if (idx >= 0) {
                    llvm::Value* field_ptr = cg.builder.CreateStructGEP(
                        st, base_lv.ptr, static_cast<unsigned>(idx), e.text + ".ptr");
                    llvm::Type* field_ty = st->getElementType(static_cast<unsigned>(idx));
                    return cg.builder.CreateLoad(field_ty, field_ptr, e.text);
                }
            }
            if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(base_lv.type)) {
                if (e.text.size() == 1) {
                    int idx = swizzle_index(e.text[0]);
                    if (idx >= 0 && static_cast<uint64_t>(idx) < arr_ty->getNumElements()) {
                        llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
                        llvm::Value* comp_ptr = cg.builder.CreateInBoundsGEP(
                            arr_ty, base_lv.ptr,
                            {llvm::ConstantInt::get(i32_ty, 0), llvm::ConstantInt::get(i32_ty, idx)},
                            e.text + ".ptr");
                        return cg.builder.CreateLoad(arr_ty->getElementType(), comp_ptr, e.text);
                    }
                }
            }
        }
        cg.errors->resize(err_before);
    }

    llvm::Value* base = emit_expr(cg, e.args[0]);
    if (!base) return nullptr;

    if (llvm::Type* ref_elem = get_ref_elem_type(cg, base->getType())) {
        llvm::Value* base_ptr = unpack_ref(cg, base);
        if (auto* st = llvm::dyn_cast<llvm::StructType>(ref_elem)) {
            if (get_handle_elem_type(cg, st)) {
                llvm::Value* h = cg.builder.CreateLoad(st, base_ptr, "handle");
                if (e.text == "index") return unpack_handle_index(cg, h);
                if (e.text == "gen")   return unpack_handle_gen(cg, h);
            }
            auto dit = cg.struct_decls.find(st->getName().str());
            int idx = (dit != cg.struct_decls.end()) ? find_field_index(*dit->second, e.text) : -1;
            if (idx >= 0) {
                llvm::Value* field_ptr = cg.builder.CreateStructGEP(
                    st, base_ptr, static_cast<unsigned>(idx), e.text + ".ptr");
                return cg.builder.CreateLoad(st->getElementType(static_cast<unsigned>(idx)), field_ptr, e.text);
            }
        }
        base = cg.builder.CreateLoad(ref_elem, base_ptr, "ref.load");
    }

    if (auto* st = llvm::dyn_cast<llvm::StructType>(base->getType())) {
        if (get_handle_elem_type(cg, st)) {
            if (e.text == "index") return unpack_handle_index(cg, base);
            if (e.text == "gen")   return unpack_handle_gen(cg, base);
        }
        auto dit = cg.struct_decls.find(st->getName().str());
        int idx = (dit != cg.struct_decls.end()) ? find_field_index(*dit->second, e.text) : -1;
        if (idx >= 0) return cg.builder.CreateExtractValue(base, {static_cast<unsigned>(idx)});
    }

    if (llvm::isa<llvm::ArrayType>(base->getType()) && e.text.size() == 1) {
        int idx = swizzle_index(e.text[0]);
        if (idx >= 0) return cg.builder.CreateExtractValue(base, {static_cast<unsigned>(idx)});
    }

    add_error(cg, e.line, "cannot access field '." + e.text + "'");
    return nullptr;
}

static llvm::Value* emit_binary(CpuCodegen& cg, const Expr& e) {
    llvm::Value* lhs = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Value* rhs = deref_if_ref(cg, emit_expr(cg, e.args[1]));
    if (!lhs || !rhs) return nullptr;

    switch (e.op) {
        case BinOp::Add:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFAdd(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateAdd(lhs, rhs);
            break;
        case BinOp::Sub:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFSub(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateSub(lhs, rhs);
            break;
        case BinOp::Mul:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFMul(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateMul(lhs, rhs);
            break;
        case BinOp::Div:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFDiv(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateSDiv(lhs, rhs);
            break;
        case BinOp::Mod:
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateSRem(lhs, rhs);
            break;
        case BinOp::Eq: {
            if (lhs->getType() == get_null_type(cg) && rhs->getType() == get_null_type(cg)) {
                return llvm::ConstantInt::getTrue(cg.ctx);
            }
            if (lhs->getType() == get_null_type(cg)) lhs = coerce_to_type(cg, lhs, rhs->getType(), &e.args[0]);
            if (rhs->getType() == get_null_type(cg)) rhs = coerce_to_type(cg, rhs, lhs->getType(), &e.args[1]);
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOEQ(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpEQ(lhs, rhs);
            if (lhs->getType()->isPointerTy() && rhs->getType()->isPointerTy()) {
                return cg.builder.CreateICmpEQ(lhs, rhs);
            }
            if (get_handle_elem_type(cg, lhs->getType()) && lhs->getType() == rhs->getType()) {
                llvm::Value* eq_idx = cg.builder.CreateICmpEQ(
                    unpack_handle_index(cg, lhs), unpack_handle_index(cg, rhs));
                llvm::Value* eq_gen = cg.builder.CreateICmpEQ(
                    unpack_handle_gen(cg, lhs), unpack_handle_gen(cg, rhs));
                return cg.builder.CreateAnd(eq_idx, eq_gen, "handle.eq");
            }
            break;
        }
        case BinOp::NotEq: {
            if (lhs->getType() == get_null_type(cg) && rhs->getType() == get_null_type(cg)) {
                return llvm::ConstantInt::getFalse(cg.ctx);
            }
            if (lhs->getType() == get_null_type(cg)) lhs = coerce_to_type(cg, lhs, rhs->getType(), &e.args[0]);
            if (rhs->getType() == get_null_type(cg)) rhs = coerce_to_type(cg, rhs, lhs->getType(), &e.args[1]);
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpONE(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpNE(lhs, rhs);
            if (lhs->getType()->isPointerTy() && rhs->getType()->isPointerTy()) {
                return cg.builder.CreateICmpNE(lhs, rhs);
            }
            if (get_handle_elem_type(cg, lhs->getType()) && lhs->getType() == rhs->getType()) {
                llvm::Value* ne_idx = cg.builder.CreateICmpNE(
                    unpack_handle_index(cg, lhs), unpack_handle_index(cg, rhs));
                llvm::Value* ne_gen = cg.builder.CreateICmpNE(
                    unpack_handle_gen(cg, lhs), unpack_handle_gen(cg, rhs));
                return cg.builder.CreateOr(ne_idx, ne_gen, "handle.ne");
            }
            break;
        }
        case BinOp::Lt:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOLT(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpSLT(lhs, rhs);
            break;
        case BinOp::LtEq:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOLE(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpSLE(lhs, rhs);
            break;
        case BinOp::Gt:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOGT(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpSGT(lhs, rhs);
            break;
        case BinOp::GtEq:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOGE(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpSGE(lhs, rhs);
            break;  
        case BinOp::And:
            if (lhs->getType()->isIntegerTy(1)) return cg.builder.CreateAnd(lhs, rhs);
            break;
        case BinOp::Or:
            if (lhs->getType()->isIntegerTy(1)) return cg.builder.CreateOr(lhs, rhs);
            break;  
        default:
            break;
    }

    add_error(cg, e.line, "unsupported binary operation");
    return nullptr;
}

static llvm::Value* emit_not(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;
    if (v->getType()->isIntegerTy(1)) return cg.builder.CreateNot(v);
    add_error(cg, e.line, "unary '!' only supported on bool");
    return nullptr;
}

static llvm::Value* emit_cast(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v || !dst) return nullptr;

    llvm::Type* src = v->getType();
    if (src == dst) return v;

    // To bool (i1)
    if (dst->isIntegerTy(1)) {
        if (src->isIntegerTy()) return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(src, 0));
        if (src->isFloatTy())   return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(src, 0.0));
        if (src->isPointerTy()) return cg.builder.CreateIsNotNull(v);
        if (get_handle_elem_type(cg, src)) {
            llvm::Value* gen = unpack_handle_gen(cg, v);
            return cg.builder.CreateICmpNE(gen, llvm::ConstantInt::get(gen->getType(), 0));
        }
    }

    // From bool (i1)
    if (src->isIntegerTy(1)) {
        if (dst->isIntegerTy()) return cg.builder.CreateZExt(v, dst);
        if (dst->isFloatTy())   return cg.builder.CreateUIToFP(v, dst);
    }

    if (src->isIntegerTy() && dst->isIntegerTy())           return cg.builder.CreateIntCast(v, dst, true);
    if (src->isIntegerTy() && dst->isFloatTy())             return cg.builder.CreateSIToFP(v, dst);
    if (src->isFloatTy() && dst->isIntegerTy())             return cg.builder.CreateFPToSI(v, dst);
    if (src->isFloatingPointTy() && dst->isFloatingPointTy()) return cg.builder.CreateFPCast(v, dst);
    if (src->isPointerTy() && dst->isIntegerTy())           return cg.builder.CreatePtrToInt(v, dst);
    if (src->isIntegerTy() && dst->isPointerTy())           return cg.builder.CreateIntToPtr(v, dst);

    add_error(cg, e.line, "cannot cast to '" + e.type.name + "'");
    return nullptr;
}

static llvm::Value* emit_bitcast(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v || !dst) return nullptr;

    llvm::Type* src = v->getType();
    if (src == dst) return v;

    const llvm::DataLayout& dl = cg.mod.getDataLayout();
    uint64_t src_bits = dl.getTypeSizeInBits(src);
    uint64_t dst_bits = dl.getTypeSizeInBits(dst);
    if (src_bits != dst_bits) {
        add_error(cg, e.line, "bitcast size mismatch: " + std::to_string(src_bits) +
                              " bits -> " + std::to_string(dst_bits) + " bits");
        return nullptr;
    }

    if (src->isAggregateType() || dst->isAggregateType()) {
        llvm::Value* tmp = cg.builder.CreateAlloca(src, nullptr, "bitcast.tmp");
        cg.builder.CreateStore(v, tmp);
        return cg.builder.CreateLoad(dst, tmp, "bitcast");
    }

    return cg.builder.CreateBitCast(v, dst, "bitcast");
}

static llvm::Value* emit_len(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v || !dst) return nullptr;
    llvm::Type* t = v->getType();

    if (get_dyn_array_elem_type(cg, t)) {
        return cg.builder.CreateExtractValue(v, {1}, "arr.len");
    }
    if (get_pool_elem_type(cg, t)) {
        llvm::Value* pool_ptr = unpack_pool(cg, v);
        return cg.builder.CreateCall(cg.rt_pool_count, {pool_ptr}, "pool.len");
    }
    if (t->isArrayTy()) {
        return llvm::ConstantInt::get(dst, t->getArrayNumElements());
    }

    add_error(cg, e.line, "len() expects an Array or Pool");
    return nullptr;
}
static llvm::Value* emit_array(CpuCodegen& cg, const Expr& e) {
    if (e.args.empty()) {
        add_error(cg, e.line, "empty array literal is not supported");
        return nullptr;
    }
    std::vector<llvm::Value*> elems;
    llvm::Type* elem_ty = nullptr;
    for (const Expr& item : e.args) {
        llvm::Value* v = deref_if_ref(cg, emit_expr(cg, item));
        if (!v) return nullptr;
        if (!elem_ty) {
            elem_ty = v->getType();
        } else if (v->getType() != elem_ty) {
            add_error(cg, item.line, "array element type mismatch");
            return nullptr;
        }
        elems.push_back(v);
    }

    auto* arr_ty = llvm::ArrayType::get(elem_ty, elems.size());
    llvm::Value* agg = llvm::PoisonValue::get(arr_ty);
    for (unsigned i = 0; i < elems.size(); i++) {
        agg = cg.builder.CreateInsertValue(agg, elems[i], {i});
    }
    return agg;
}

static llvm::Value* emit_index(CpuCodegen& cg, const Expr& e) {
    if (can_attempt_lvalue(e)) {
        LValue lv = emit_lvalue(cg, e, true);
        if (!lv.ptr) return nullptr;
        return cg.builder.CreateLoad(lv.type, lv.ptr, "elem");
    }

    llvm::Value* idx = deref_if_ref(cg, emit_expr(cg, e.args[1]));
    if (!idx) return nullptr;
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Value* zero = llvm::ConstantInt::get(i32_ty, 0);

    llvm::Value* base = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    if (!base) return nullptr;
    if (llvm::Type* elem_ty = get_dyn_array_elem_type(cg, base->getType())) {
        llvm::Value* data_ptr = cg.builder.CreateExtractValue(base, {0}, "arr.ptr");
        llvm::Value* ptr = cg.builder.CreateInBoundsGEP(elem_ty, data_ptr, {idx});
        return cg.builder.CreateLoad(elem_ty, ptr, "elem");
    }
    if (llvm::Type* elem_ty = get_pool_elem_type(cg, base->getType())) {
        llvm::StructType* handle_ty = get_handle_type_for(cg, elem_ty);
        idx = coerce_to_type(cg, idx, handle_ty, &e.args[1]);
        if (idx->getType() != handle_ty) {
            add_error(cg, e.args[1].line, "Pool index must be a matching Handle<T>");
            return nullptr;
        }
        llvm::Value* pool_ptr = unpack_pool(cg, base);
        llvm::Value* elem_ptr = cg.builder.CreateCall(
            cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, idx), unpack_handle_gen(cg, idx)}, "pool.slot");
        return cg.builder.CreateLoad(elem_ty, elem_ptr, "pool.elem");
    }
    auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(base->getType());
    if (!arr_ty) {
        add_error(cg, e.line, "cannot index non-array expression");
        return nullptr;
    }
    llvm::Value* tmp = cg.builder.CreateAlloca(arr_ty, nullptr, "idx.tmp");
    cg.builder.CreateStore(base, tmp);
    llvm::Value* ptr = cg.builder.CreateInBoundsGEP(arr_ty, tmp, {zero, idx});
    return cg.builder.CreateLoad(arr_ty->getElementType(), ptr, "elem");
}

static llvm::Value* emit_expr(CpuCodegen& cg, const Expr& e) {
    switch (e.kind) {
        case ExprKind::IntLit:      return llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), std::stoi(e.text));
        case ExprKind::FloatLit:    return llvm::ConstantFP::get(llvm::Type::getFloatTy(cg.ctx), std::stof(e.text));
        case ExprKind::StringLit:   return cg.builder.CreateGlobalString(e.text);
        case ExprKind::NullLit:     return llvm::Constant::getNullValue(get_null_type(cg));
        case ExprKind::Ident:       return emit_ident(cg, e);
        case ExprKind::UnaryPlus:   return emit_expr(cg, e.args[0]);
        case ExprKind::UnaryMinus:  return emit_unary_minus(cg, e);
        case ExprKind::UnaryNot:    return emit_not(cg, e);
        case ExprKind::FieldAccess: return emit_field_access(cg, e);
        case ExprKind::Index:       return emit_index(cg, e);
        case ExprKind::Call:        return emit_call(cg, e);
        case ExprKind::StaticCall:  return emit_static_call(cg, e);
        case ExprKind::Cast:        return emit_cast(cg, e);
        case ExprKind::Bitcast:     return emit_bitcast(cg, e);
        case ExprKind::Len:         return emit_len(cg, e);
        case ExprKind::StructLit:   return emit_struct_lit(cg, e);
        case ExprKind::Binary:      return emit_binary(cg, e);
        case ExprKind::Array:       return emit_array(cg, e);
        case ExprKind::Tuple:
            add_error(cg, e.line, "standalone tuple expressions are not supported in CPU codegen yet");
            return nullptr;
    }
    return nullptr;
}

// --- Statements ---

static void emit_return(CpuCodegen& cg, const Stmt& st) {
    if (!st.has_expr) {
        cg.builder.CreateRetVoid();
        return;
    }
    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    bool from_local_stack = false;
    llvm::Value* v = emit_expr_for_type(cg, st.expr, fn->getReturnType(), &from_local_stack);
    if (!v) return;
    if (get_ref_elem_type(cg, fn->getReturnType()) && from_local_stack) {
        add_error(cg, st.line, "cannot return Ref<T> referencing a local variable");
        return;
    }
    if (v->getType() != fn->getReturnType()) {
        add_error(cg, st.line, "return value type mismatch");
        return;
    }
    cg.builder.CreateRet(v);
}

static void emit_let(CpuCodegen& cg, const Stmt& st) {
    llvm::Type* ty = nullptr;
    llvm::Value* init_val = nullptr;

    if (st.has_type) {
        ty = lower_type(cg, st.type, st.line);
        if (!ty) return;
        if (!st.has_expr && get_ref_elem_type(cg, ty)) {
            add_error(cg, st.line, "Ref<T> variable '" + st.name + "' must be initialized");
            return;
        }
        if (st.has_expr) {
            init_val = emit_expr_for_type(cg, st.expr, ty);
            if (!init_val) return;
            if (init_val->getType() != ty) {
                add_error(cg, st.line, "initializer type mismatch for local '" + st.name + "'");
                return;
            }
        }
    } else if (st.has_expr) {
        init_val = emit_expr(cg, st.expr);
        if (!init_val) return;
        if (init_val->getType() == get_null_type(cg)) {
            add_error(cg, st.line, "cannot infer type for 'null' in local '" + st.name + "'; add an explicit type");
            return;
        }
        if (st.expr.kind == ExprKind::Ident) {
            init_val = deref_if_ref(cg, init_val);
        }
        ty = init_val->getType();
    }

    if (!ty) {
        add_error(cg, st.line, "cannot determine type for local '" + st.name + "'");
        return;
    }
    llvm::Value* slot = cg.builder.CreateAlloca(ty, nullptr, st.name);
    if (init_val) {
        cg.builder.CreateStore(init_val, slot);
    } else {
        cg.builder.CreateStore(llvm::Constant::getNullValue(ty), slot);
    }
    cg.locals[st.name] = {slot, ty};
}

static void emit_assign(CpuCodegen& cg, const Stmt& st) {
    const VarSlot* slot = lookup_var(cg, st.name);
    if (!slot) {
        add_error(cg, st.line, "assignment to undeclared variable '" + st.name + "'");
        return;
    }
    if (llvm::Type* ref_elem = get_ref_elem_type(cg, slot->type)) {
        llvm::Value* rhs = emit_expr(cg, st.expr);
        if (!rhs) return;
        rhs = coerce_to_type(cg, rhs, ref_elem, &st.expr);
        if (rhs->getType() != ref_elem) {
            add_error(cg, st.line, "type mismatch in assignment through Ref '" + st.name + "'");
            return;
        }
        llvm::Value* ref_val = cg.builder.CreateLoad(slot->type, slot->ptr, st.name);
        llvm::Value* target_ptr = unpack_ref(cg, ref_val);
        cg.builder.CreateStore(rhs, target_ptr);
        return;
    }
    llvm::Value* rhs = emit_expr(cg, st.expr);
    if (!rhs) return;
    rhs = coerce_to_type(cg, rhs, slot->type, &st.expr);
    if (rhs->getType() != slot->type) {
        add_error(cg, st.line, "type mismatch in assignment to '" + st.name + "'");
        return;
    }
    cg.builder.CreateStore(rhs, slot->ptr);
}

static void emit_lvalue_assign(CpuCodegen& cg, const Stmt& st) {
    if (st.args.empty()) return;
    LValue lv = emit_lvalue(cg, st.args[0], true);
    if (!lv.ptr) return;

    llvm::Value* rhs = emit_expr(cg, st.expr);
    if (!rhs) return;
    rhs = coerce_to_type(cg, rhs, lv.type, &st.expr);
    if (rhs->getType() != lv.type) {
        add_error(cg, st.line, "type mismatch in assignment");
        return;
    }
    cg.builder.CreateStore(rhs, lv.ptr);
}

static void emit_index_assign(CpuCodegen& cg, const Stmt& st) {
    const VarSlot* slot = lookup_var(cg, st.name);
    if (!slot) {
        add_error(cg, st.line, "assignment to undeclared variable '" + st.name + "'");
        return;
    }
    llvm::Value* idx = emit_expr(cg, st.args[0]);
    llvm::Value* rhs = emit_expr(cg, st.expr);
    if (!idx || !rhs) return;

    if (llvm::Type* elem_ty = get_dyn_array_elem_type(cg, slot->type)) {
        rhs = coerce_to_type(cg, rhs, elem_ty, &st.expr);
        if (rhs->getType() != elem_ty) {
            add_error(cg, st.line, "element type mismatch in array assignment to '" + st.name + "'");
            return;
        }
        llvm::Value* arr = cg.builder.CreateLoad(slot->type, slot->ptr, st.name);
        llvm::Value* data_ptr = cg.builder.CreateExtractValue(arr, {0}, "arr.ptr");
        llvm::Value* ptr = cg.builder.CreateInBoundsGEP(elem_ty, data_ptr, {idx});
        cg.builder.CreateStore(rhs, ptr);
        return;
    }

    if (llvm::Type* elem_ty = get_pool_elem_type(cg, slot->type)) {
        llvm::StructType* handle_ty = get_handle_type_for(cg, elem_ty);
        idx = coerce_to_type(cg, idx, handle_ty, &st.args[0]);
        if (idx->getType() != handle_ty) {
            add_error(cg, st.args[0].line, "Pool index must be a matching Handle<T>");
            return;
        }
        rhs = coerce_to_type(cg, rhs, elem_ty, &st.expr);
        if (rhs->getType() != elem_ty) {
            add_error(cg, st.line, "element type mismatch in Pool assignment to '" + st.name + "'");
            return;
        }
        llvm::Value* pool_val = cg.builder.CreateLoad(slot->type, slot->ptr, st.name);
        llvm::Value* pool_ptr = unpack_pool(cg, pool_val);
        llvm::Value* elem_ptr = cg.builder.CreateCall(
            cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, idx), unpack_handle_gen(cg, idx)}, "pool.slot");
        cg.builder.CreateStore(rhs, elem_ptr);
        return;
    }

    auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(slot->type);
    if (!arr_ty) {
        add_error(cg, st.line, "cannot index-assign non-array variable '" + st.name + "'");
        return;
    }
    rhs = coerce_to_type(cg, rhs, arr_ty->getElementType(), &st.expr);
    llvm::Value* zero = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), 0);
    llvm::Value* ptr = cg.builder.CreateInBoundsGEP(arr_ty, slot->ptr, {zero, idx});
    cg.builder.CreateStore(rhs, ptr);
}

static void emit_draw(CpuCodegen& cg, const Stmt& st) {
    if (st.args.empty()) {
        add_error(cg, st.line, "draw " + st.name + " expects at least 1 buffer argument");
        return;
    }
    llvm::Value* pipe_name = cg.builder.CreateGlobalString(st.name);
    llvm::Value* mesh = emit_expr(cg, st.args[0]);
    if (mesh) cg.builder.CreateCall(cg.rt_draw, {pipe_name, mesh});
}

static void emit_stmt(CpuCodegen& cg, const Stmt& st);

static llvm::Value* emit_cond_i1(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = deref_if_ref(cg, emit_expr(cg, e));
    if (!v) return nullptr;
    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy(1)) return v;
    if (ty->isIntegerTy())  return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(ty, 0), "cond");
    if (ty->isFloatTy())    return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(ty, 0.0), "cond");
    if (get_handle_elem_type(cg, ty)) {
        llvm::Value* gen = unpack_handle_gen(cg, v);
        return cg.builder.CreateICmpNE(gen, llvm::ConstantInt::get(gen->getType(), 0), "cond");
    }
    add_error(cg, e.line, "if condition must be bool, int, or float");
    return nullptr;
}

static void emit_block_stmts(CpuCodegen& cg, const std::vector<Stmt>& body) {
    for (const Stmt& s : body) {
        if (cg.builder.GetInsertBlock()->hasTerminator()) break;
        emit_stmt(cg, s);
    }
}

static void emit_if(CpuCodegen& cg, const Stmt& st) {
    llvm::Value* cond = emit_cond_i1(cg, st.expr);
    if (!cond) return;

    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    bool has_else = !st.else_body.empty();

    llvm::BasicBlock* then_bb  = llvm::BasicBlock::Create(cg.ctx, "if.then", fn);
    llvm::BasicBlock* else_bb  = has_else ? llvm::BasicBlock::Create(cg.ctx, "if.else", fn) : nullptr;
    llvm::BasicBlock* merge_bb = llvm::BasicBlock::Create(cg.ctx, "if.end");

    cg.builder.CreateCondBr(cond, then_bb, has_else ? else_bb : merge_bb);

    cg.builder.SetInsertPoint(then_bb);
    emit_block_stmts(cg, st.then_body);
    if (!cg.builder.GetInsertBlock()->hasTerminator()) {
        cg.builder.CreateBr(merge_bb);
    }

    if (has_else) {
        cg.builder.SetInsertPoint(else_bb);
        emit_block_stmts(cg, st.else_body);
        if (!cg.builder.GetInsertBlock()->hasTerminator()) {
            cg.builder.CreateBr(merge_bb);
        }
    }

    if (!merge_bb->use_empty()) {
        merge_bb->insertInto(fn);
        cg.builder.SetInsertPoint(merge_bb);
    } else {
        delete merge_bb;
    }
}
static void emit_for(CpuCodegen& cg, const Stmt& st) {
    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();

    auto saved_locals = cg.locals;
    emit_block_stmts(cg, st.init_stmt);

    llvm::BasicBlock* cond_bb  = llvm::BasicBlock::Create(cg.ctx, "for.cond", fn);
    llvm::BasicBlock* body_bb  = llvm::BasicBlock::Create(cg.ctx, "for.body", fn);
    llvm::BasicBlock* step_bb  = llvm::BasicBlock::Create(cg.ctx, "for.step");
    llvm::BasicBlock* merge_bb = llvm::BasicBlock::Create(cg.ctx, "for.end");

    cg.builder.CreateBr(cond_bb);

    cg.builder.SetInsertPoint(cond_bb);
    if (st.has_expr) {
        llvm::Value* cond = emit_cond_i1(cg, st.expr);
        if (!cond) {
            delete step_bb;
            delete merge_bb;
            cg.locals = saved_locals;
            return;
        }
        cg.builder.CreateCondBr(cond, body_bb, merge_bb);
    } else {
        cg.builder.CreateBr(body_bb);
    }

    cg.builder.SetInsertPoint(body_bb);
    emit_block_stmts(cg, st.then_body);
    if (!cg.builder.GetInsertBlock()->hasTerminator()) {
        cg.builder.CreateBr(step_bb);
    }

    if (!step_bb->use_empty()) {
        step_bb->insertInto(fn);
        cg.builder.SetInsertPoint(step_bb);
        emit_block_stmts(cg, st.step_stmt);
        if (!cg.builder.GetInsertBlock()->hasTerminator()) {
            cg.builder.CreateBr(cond_bb);
        }
    } else {
        delete step_bb;
    }

    cg.locals = saved_locals;

    if (!merge_bb->use_empty()) {
        merge_bb->insertInto(fn);
        cg.builder.SetInsertPoint(merge_bb);
    } else {
        delete merge_bb;
    }
}
static void emit_stmt(CpuCodegen& cg, const Stmt& st) {
    switch (st.kind) {
        case StmtKind::Return: emit_return(cg, st); break;
        case StmtKind::Let:    emit_let(cg, st); break;
        case StmtKind::Assign:       emit_assign(cg, st); break;
        case StmtKind::IndexAssign:  emit_index_assign(cg, st); break;
        case StmtKind::LValueAssign: emit_lvalue_assign(cg, st); break;
        case StmtKind::Draw:        emit_draw(cg, st); break;
        case StmtKind::Expr:   if (st.has_expr) emit_expr(cg, st.expr); break;
        case StmtKind::If:     emit_if(cg, st); break;
        case StmtKind::Else:   break;
        case StmtKind::For:    emit_for(cg, st); break;
    }
}

// --- Functions & target output ---

static void emit_functions(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const FnDecl& fn : m.ast.functions) {
            llvm::Type* ret_ty = fn.has_return_type
                                     ? lower_type(cg, fn.return_type, fn.line)
                                     : llvm::Type::getVoidTy(cg.ctx);
            if (!ret_ty) continue;

            std::vector<llvm::Type*> param_types;
            for (const Field& p : fn.params) {
                llvm::Type* pt = lower_type(cg, p.type, p.line);
                if (!pt) return;
                param_types.push_back(pt);
            }

            std::string llvm_name = fn.is_extenrnal
                                        ? fn.name
                                        : (m.id.empty() ? mangle_fn_name(fn.name, cg.no_gfx) : (m.id + "__" + fn.name));
            llvm::Function* llvm_fn = fn.is_extenrnal ? cg.mod.getFunction(llvm_name) : nullptr;
            if (!llvm_fn) {
                auto* fn_ty = llvm::FunctionType::get(ret_ty, param_types, false);
                llvm_fn = llvm::Function::Create(
                    fn_ty, llvm::Function::ExternalLinkage, llvm_name, cg.mod);
            }
            cg.mod_functions[m.id][fn.name] = llvm_fn;
        }
    }

    for (const LoadedModule& m : modules) {
        if (m.is_std) continue;
        cg.current_mod = &m;
        for (const FnDecl& fn : m.ast.functions) {
            if (fn.is_extenrnal) continue;
            auto it = cg.mod_functions[m.id].find(fn.name);
            if (it == cg.mod_functions[m.id].end()) continue;
            llvm::Function* llvm_fn = it->second;

            llvm::BasicBlock* entry = llvm::BasicBlock::Create(cg.ctx, "entry", llvm_fn);
            cg.builder.SetInsertPoint(entry);
            cg.locals.clear();

            unsigned idx = 0;
            for (llvm::Argument& arg : llvm_fn->args()) {
                const std::string& pname = fn.params[idx].name;
                arg.setName(pname);
                llvm::Value* slot = cg.builder.CreateAlloca(arg.getType(), nullptr, pname + ".addr");
                cg.builder.CreateStore(&arg, slot);
                cg.locals[pname] = {slot, arg.getType()};
                idx++;
            }

            emit_block_stmts(cg, fn.body);

            if (!cg.builder.GetInsertBlock()->hasTerminator()) {
                if (llvm_fn->getReturnType()->isVoidTy()) {
                    cg.builder.CreateRetVoid();
                } else {
                    add_error(cg, fn.line, "non-void function '" + fn.name + "' missing return");
                }
            }
        }
    }
}

static llvm::TargetMachine* setup_native_target(CpuCodegen& cg) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();

    llvm::Triple triple(llvm::sys::getDefaultTargetTriple());
    cg.mod.setTargetTriple(triple);

    std::string lookup_err;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, lookup_err);
    if (!target) {
        cg.errors->push_back("LLVM target error: " + lookup_err);
        return nullptr;
    }

    llvm::TargetOptions opt;
    llvm::TargetMachine* tm = target->createTargetMachine(
        triple, "generic", "", opt, llvm::Reloc::PIC_);
    if (!tm) {
        cg.errors->push_back("LLVM error: failed to create TargetMachine");
        return nullptr;
    }

    cg.mod.setDataLayout(tm->createDataLayout());
    return tm;
}

static bool emit_object_file(llvm::Module& mod, llvm::TargetMachine* tm,
                             const std::string& path, std::vector<std::string>& errors) {
    std::error_code ec;
    llvm::raw_fd_ostream dest(path, ec, llvm::sys::fs::OF_None);
    if (ec) {
        errors.push_back("cannot open output file '" + path + "': " + ec.message());
        return false;
    }

    llvm::legacy::PassManager pass;
    if (tm->addPassesToEmitFile(pass, dest, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        errors.push_back("LLVM TargetMachine cannot emit object file");
        return false;
    }

    pass.run(mod);
    dest.flush();
    return true;
}

bool codegen_cpu(const std::vector<LoadedModule>& modules,
                 std::string& ir_out,
                 const std::string& obj_path,
                 std::vector<std::string>& errors, 
                 bool no_gfx) {
    CpuCodegen cg;
    cg.errors = &errors;
    cg.no_gfx = no_gfx;
    llvm::TargetMachine* tm = setup_native_target(cg);
    if (!tm) return false;

    declare_arena_runtime(cg);
    declare_pool_runtime(cg);
    if(!cg.no_gfx) {
        declare_runtime(cg);
    }
    emit_structs(cg, modules);
    emit_globals(cg, modules);
    emit_functions(cg, modules);

    if (!errors.empty()) {
        delete tm;
        return false;
    }

    std::string verify_err;
    llvm::raw_string_ostream verify_os(verify_err);
    if (llvm::verifyModule(cg.mod, &verify_os)) {
        errors.push_back("LLVM verifyModule failed:\n" + verify_err);
        delete tm;
        return false;
    }

    llvm::raw_string_ostream ir_os(ir_out);
    cg.mod.print(ir_os, nullptr);

    bool ok = true;
    if (!obj_path.empty()) {
        ok = emit_object_file(cg.mod, tm, obj_path, errors);
    }

    delete tm;
    return ok;
}
