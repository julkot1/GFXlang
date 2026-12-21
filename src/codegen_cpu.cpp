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

    llvm::Function* rt_window = nullptr;
    llvm::Function* rt_clear = nullptr;
    llvm::Function* rt_create_buffer = nullptr;
    llvm::Function* rt_draw = nullptr;
    llvm::Function* rt_print_i32 = nullptr;
    llvm::Function* rt_print_f32 = nullptr;
    llvm::Function* rt_print_str = nullptr;
    llvm::Function* rt_print_vec = nullptr;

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

static llvm::Type* lower_array_type(CpuCodegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Array expects an element type: Array<type, size>");
        return nullptr;
    }
    if (t.array_size < 0) {
        add_error(cg, line, "uninitialized Array requires a size: Array<type, size>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return llvm::ArrayType::get(elem_ty, static_cast<uint64_t>(t.array_size));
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
        case TypeKind::Tuple:   return lower_tuple_type(cg, t, line);
        case TypeKind::Struct:  return lower_struct_type(cg, t, line);
        case TypeKind::Array:   return lower_array_type(cg, t, line);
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

            std::string sym_name = m.id.empty() ? g.name : (m.id + "__" + g.name);
            llvm::Constant* init_val = llvm::Constant::getNullValue(ty);
            auto* gv = new llvm::GlobalVariable(
                cg.mod, ty, false, llvm::GlobalValue::InternalLinkage, init_val, sym_name);
            cg.mod_globals[m.id][g.name] = {gv, ty};
        }
    }
}

// --- Expressions ---

static llvm::Value* emit_expr(CpuCodegen& cg, const Expr& e);

static llvm::Value* emit_ident(CpuCodegen& cg, const Expr& e) {
    const VarSlot* slot = lookup_var(cg, e.text);
    if (!slot) {
        add_error(cg, e.line, "undeclared variable '" + e.text + "'");
        return nullptr;
    }
    return cg.builder.CreateLoad(slot->type, slot->ptr, e.text);
}

static llvm::Value* emit_unary_minus(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = emit_expr(cg, e.args[0]);
    if (!v) return nullptr;
    if (v->getType()->isFloatTy())   return cg.builder.CreateFNeg(v);
    if (v->getType()->isIntegerTy()) return cg.builder.CreateNeg(v);
    add_error(cg, e.line, "unary '-' only supported on int/float");
    return nullptr;
}

static llvm::Value* emit_vec_ctor(CpuCodegen& cg, const Expr& e, unsigned dim) {
    std::vector<llvm::Value*> comps;
    for (const Expr& arg : e.args) {
        llvm::Value* v = emit_expr(cg, arg);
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
    llvm::Value* w = emit_expr(cg, e.args[0]);
    llvm::Value* h = emit_expr(cg, e.args[1]);
    llvm::Value* title = emit_expr(cg, e.args[2]);
    if (!w || !h || !title) return nullptr;
    return cg.builder.CreateCall(cg.rt_window, {w, h, title});
}

static llvm::Value* emit_clear_call(CpuCodegen& cg, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "clear() expects 1 vec4 argument");
        return nullptr;
    }
    llvm::Value* col = emit_expr(cg, e.args[0]);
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
    llvm::Value* v = emit_expr(cg, e.args[0]);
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
    std::vector<llvm::Value*> args;
    for (const Expr& arg : e.args) {
        llvm::Value* v = emit_expr(cg, arg);
        if (!v) return nullptr;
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
    if (e.type.params.size() != 1 || e.args.size() != 1 || e.args[0].kind != ExprKind::Array) {
        add_error(cg, e.line, "Buffer<T>::from() expects a single array literal");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, e.type.params[0], e.line);
    if (!elem_ty) return nullptr;

    const Expr& arr_expr = e.args[0];
    uint64_t count = arr_expr.args.size();
    llvm::ArrayType* arr_ty = llvm::ArrayType::get(elem_ty, count);
    llvm::Value* buf_ptr = cg.builder.CreateAlloca(arr_ty, nullptr, "buf_data");

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Value* zero = llvm::ConstantInt::get(i32_ty, 0);
    for (uint64_t i = 0; i < count; i++) {
        llvm::Value* elem_val = emit_expr(cg, arr_expr.args[i]);
        if (!elem_val) return nullptr;
        llvm::Value* idx = llvm::ConstantInt::get(i32_ty, i);
        llvm::Value* slot = cg.builder.CreateInBoundsGEP(arr_ty, buf_ptr, {zero, idx});
        cg.builder.CreateStore(elem_val, slot);
    }

    uint64_t byte_size = cg.mod.getDataLayout().getTypeAllocSize(arr_ty);
    llvm::Value* size_val = llvm::ConstantInt::get(llvm::Type::getInt64Ty(cg.ctx), byte_size);
    llvm::Value* count_val = llvm::ConstantInt::get(i32_ty, count);
    return cg.builder.CreateCall(cg.rt_create_buffer, {buf_ptr, size_val, count_val}, "buf_handle");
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

static llvm::Value* emit_static_call(CpuCodegen& cg, const Expr& e) {
    if (e.type.kind == TypeKind::Buffer && e.text == METHOD_FROM) {
        return emit_buffer_from(cg, e);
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
        llvm::Value* val = emit_expr(cg, e.args[i]);
        if (!val) return nullptr;
        agg = cg.builder.CreateInsertValue(agg, val, {static_cast<unsigned>(field_idx)});
    }
    return agg;
}

static llvm::Value* emit_field_access(CpuCodegen& cg, const Expr& e) {
    llvm::Value* base = emit_expr(cg, e.args[0]);
    if (!base) return nullptr;

    if (auto* st = llvm::dyn_cast<llvm::StructType>(base->getType())) {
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
    llvm::Value* lhs = emit_expr(cg, e.args[0]);
    llvm::Value* rhs = emit_expr(cg, e.args[1]);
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
        case BinOp::Eq:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOEQ(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpEQ(lhs, rhs);
            break;
        case BinOp::NotEq:
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpONE(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpNE(lhs, rhs);
            break;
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
    llvm::Value* v = emit_expr(cg, e.args[0]);
    if (!v) return nullptr;
    if (v->getType()->isIntegerTy(1)) return cg.builder.CreateNot(v);
    add_error(cg, e.line, "unary '!' only supported on bool");
    return nullptr;
}

static llvm::Value* emit_cast(CpuCodegen& cg, const Expr& e) {
    llvm::Value* v = emit_expr(cg, e.args[0]);
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v || !dst) return nullptr;

    llvm::Type* src = v->getType();
    if (src == dst) return v;

    // To bool (i1)
    if (dst->isIntegerTy(1)) {
        if (src->isIntegerTy()) return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(src, 0));
        if (src->isFloatTy())   return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(src, 0.0));
        if (src->isPointerTy()) return cg.builder.CreateIsNotNull(v);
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
    llvm::Value* v = emit_expr(cg, e.args[0]);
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
    llvm::Value* v = emit_expr(cg, e.args[0]);
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v) return nullptr;
    llvm::Type* t = v->getType();

    // TO-DO for types string, dynamic arrays

    auto size = t->isArrayTy() ? llvm::ConstantInt::get(dst, v->getType()->getArrayNumElements()) : nullptr;
    return size;

}
static llvm::Value* emit_array(CpuCodegen& cg, const Expr& e) {
    if (e.args.empty()) {
        add_error(cg, e.line, "empty array literal is not supported");
        return nullptr;
    }
    std::vector<llvm::Value*> elems;
    llvm::Type* elem_ty = nullptr;
    for (const Expr& item : e.args) {
        llvm::Value* v = emit_expr(cg, item);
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
    llvm::Value* idx = emit_expr(cg, e.args[1]);
    if (!idx) return nullptr;
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Value* zero = llvm::ConstantInt::get(i32_ty, 0);

    if (e.args[0].kind == ExprKind::Ident) {
        const VarSlot* slot = lookup_var(cg, e.args[0].text);
        if (!slot) {
            add_error(cg, e.args[0].line, "undeclared variable '" + e.args[0].text + "'");
            return nullptr;
        }
        auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(slot->type);
        if (!arr_ty) {
            add_error(cg, e.line, "cannot index non-array variable '" + e.args[0].text + "'");
            return nullptr;
        }
        llvm::Value* ptr = cg.builder.CreateInBoundsGEP(arr_ty, slot->ptr, {zero, idx});
        return cg.builder.CreateLoad(arr_ty->getElementType(), ptr, "elem");
    }

    llvm::Value* base = emit_expr(cg, e.args[0]);
    if (!base) return nullptr;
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
    llvm::Value* v = emit_expr(cg, st.expr);
    if (v) cg.builder.CreateRet(v);
}

static void emit_let(CpuCodegen& cg, const Stmt& st) {
    llvm::Value* init_val = st.has_expr ? emit_expr(cg, st.expr) : nullptr;
    if (st.has_expr && !init_val) return;

    llvm::Type* ty = nullptr;
    if (st.has_type && st.type.kind == TypeKind::Array && st.type.array_size < 0 && init_val) {
        auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(init_val->getType());
        llvm::Type* expected_elem = (st.type.params.size() == 1)
                                        ? lower_type(cg, st.type.params[0], st.line)
                                        : nullptr;
        if (!arr_ty || !expected_elem || arr_ty->getElementType() != expected_elem) {
            add_error(cg, st.line, "Array initializer type does not match Array<" +
                                   (st.type.params.empty() ? "" : st.type.params[0].name) + ">");
            return;
        }
        ty = arr_ty;
    } else if (st.has_type) {
        ty = lower_type(cg, st.type, st.line);
        if (!ty) return;
        if (init_val && init_val->getType() != ty) {
            add_error(cg, st.line, "initializer type mismatch for local '" + st.name + "'");
            return;
        }
    } else if (init_val) {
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
    llvm::Value* rhs = emit_expr(cg, st.expr);
    if (rhs) cg.builder.CreateStore(rhs, slot->ptr);
}

static void emit_index_assign(CpuCodegen& cg, const Stmt& st) {
    const VarSlot* slot = lookup_var(cg, st.name);
    if (!slot) {
        add_error(cg, st.line, "assignment to undeclared variable '" + st.name + "'");
        return;
    }
    auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(slot->type);
    if (!arr_ty) {
        add_error(cg, st.line, "cannot index-assign non-array variable '" + st.name + "'");
        return;
    }
    llvm::Value* idx = emit_expr(cg, st.args[0]);
    llvm::Value* rhs = emit_expr(cg, st.expr);
    if (!idx || !rhs) return;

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
    llvm::Value* v = emit_expr(cg, e);
    if (!v) return nullptr;
    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy(1)) return v;
    if (ty->isIntegerTy())  return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(ty, 0), "cond");
    if (ty->isFloatTy())    return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(ty, 0.0), "cond");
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
        case StmtKind::Assign:      emit_assign(cg, st); break;
        case StmtKind::IndexAssign: emit_index_assign(cg, st); break;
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
