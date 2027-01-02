#include "context.h"

void declare_gfx_runtime(Codegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i32_ty  = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty  = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Type* f32_ty  = llvm::Type::getFloatTy(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_window = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty, i32_ty, ptr_ty, i32_ty}, false),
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

    cg.rt_register_pipeline = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty, ptr_ty, i32_ty, ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, REGISTER_PIPELINE_FUNC_NAME, cg.mod);
}

void declare_print_runtime(Codegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i32_ty  = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* f32_ty  = llvm::Type::getFloatTy(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_print_i32 = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_I32_FUNC_NAME, cg.mod);

    cg.rt_print_f32 = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {f32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_F32_FUNC_NAME, cg.mod);

    cg.rt_print_str = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_STR_FUNC_NAME, cg.mod);

    cg.rt_print_cstr = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_CSTR_FUNC_NAME, cg.mod);

    cg.rt_print_vec = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, PRINT_VEC_FUNC_NAME, cg.mod);
}

void declare_string_runtime(Codegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i32_ty  = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_index_check = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, INDEX_CHECK_FUNC_NAME, cg.mod);

    cg.rt_slice_check = llvm::Function::Create(
        llvm::FunctionType::get(void_ty, {i32_ty, i32_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, SLICE_CHECK_FUNC_NAME, cg.mod);

    cg.rt_str_eq = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty, i32_ty, ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, STR_EQ_FUNC_NAME, cg.mod);

    cg.rt_str_cmp = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty, i32_ty, ptr_ty, i32_ty}, false),
        llvm::Function::ExternalLinkage, STR_CMP_FUNC_NAME, cg.mod);

    cg.rt_cstr_len = llvm::Function::Create(
        llvm::FunctionType::get(i32_ty, {ptr_ty}, false),
        llvm::Function::ExternalLinkage, CSTR_LEN_FUNC_NAME, cg.mod);
}

void declare_arena_runtime(Codegen& cg) {
    llvm::Type* void_ty = llvm::Type::getVoidTy(cg.ctx);
    llvm::Type* i64_ty  = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Type* ptr_ty  = llvm::PointerType::getUnqual(cg.ctx);

    cg.rt_arena_new = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {i64_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_NEW_FUNC_NAME, cg.mod);

    cg.rt_arena_alloc = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {ptr_ty, i64_ty, i64_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_ALLOC_FUNC_NAME, cg.mod);

    cg.rt_arena_copy = llvm::Function::Create(
        llvm::FunctionType::get(ptr_ty, {ptr_ty, ptr_ty, i64_ty, i64_ty}, false),
        llvm::Function::ExternalLinkage, ARENA_COPY_FUNC_NAME, cg.mod);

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

void declare_pool_runtime(Codegen& cg) {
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

// --- Built-in function calls ---

static llvm::Value* emit_vec_ctor(Codegen& cg, const Expr& e, unsigned dim) {
    std::vector<llvm::Value*> comps;
    for (const Expr& arg : e.args) {
        llvm::Value* v = eval_rvalue(cg, emit_expr(cg, arg));
        if (!v) return nullptr;
        if (v->getType()->isFloatTy()) {
            comps.push_back(v);
        } else if (unsigned vdim = get_vec_dim(cg, v->getType())) {
            for (unsigned i = 0; i < vdim; i++) {
                comps.push_back(vec_extract(cg, v, i));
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

    llvm::Type* vec_ty = make_vec_type(cg, dim);
    llvm::Value* agg = llvm::PoisonValue::get(vec_ty);
    for (unsigned i = 0; i < dim; i++) {
        agg = vec_insert(cg, agg, comps[i], i);
    }
    return agg;
}

static llvm::Value* emit_window_call(Codegen& cg, const Expr& e) {
    if (e.args.size() != 3) {
        add_error(cg, e.line, "window() expects 3 arguments");
        return nullptr;
    }
    llvm::Value* w = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    llvm::Value* h = eval_rvalue(cg, emit_expr(cg, e.args[1]));
    llvm::Value* title = emit_expr_for_type(cg, e.args[2], get_string_type(cg));
    if (!w || !h || !title) return nullptr;
    if (!w->getType()->isIntegerTy(32) || !h->getType()->isIntegerTy(32)) {
        add_error(cg, e.line, "window() width and height must be int");
        return nullptr;
    }
    if (!is_string_type(cg, title->getType())) {
        add_error(cg, e.args[2].line, "window() title must be string");
        return nullptr;
    }
    return cg.builder.CreateCall(
        cg.rt_window, {w, h, unpack_string_ptr(cg, title), unpack_string_len(cg, title)});
}

static llvm::Value* emit_clear_call(Codegen& cg, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "clear() expects 1 vec4 argument");
        return nullptr;
    }
    llvm::Value* col = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!col) return nullptr;
    llvm::Value* r = cg.builder.CreateExtractValue(col, {0});
    llvm::Value* g = cg.builder.CreateExtractValue(col, {1});
    llvm::Value* b = cg.builder.CreateExtractValue(col, {2});
    llvm::Value* a = cg.builder.CreateExtractValue(col, {3});
    return cg.builder.CreateCall(cg.rt_clear, {r, g, b, a});
}

static llvm::Value* emit_print_call(Codegen& cg, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "print() expects 1 argument");
        return nullptr;
    }
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;

    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy(32)) return cg.builder.CreateCall(cg.rt_print_i32, {v});
    if (ty->isIntegerTy(8)) {
        llvm::Value* wide = cg.builder.CreateZExt(v, llvm::Type::getInt32Ty(cg.ctx));
        return cg.builder.CreateCall(cg.rt_print_i32, {wide});
    }
    if (ty->isFloatTy())     return cg.builder.CreateCall(cg.rt_print_f32, {v});
    if (is_string_type(cg, ty)) {
        return cg.builder.CreateCall(
            cg.rt_print_str, {unpack_string_ptr(cg, v), unpack_string_len(cg, v)});
    }
    if (ty->isPointerTy())   return cg.builder.CreateCall(cg.rt_print_cstr, {v});
    if (ty->isIntegerTy(1)) {
        llvm::Value* s = cg.builder.CreateSelect(
            v, cg.builder.CreateGlobalString("true"), cg.builder.CreateGlobalString("false"));
        return cg.builder.CreateCall(cg.rt_print_cstr, {s});
    }
    if (auto* arr = llvm::dyn_cast<llvm::ArrayType>(ty)) {
        if (arr->getElementType()->isFloatTy()) {
            llvm::Value* tmp = cg.builder.CreateAlloca(arr, nullptr, "print_vec");
            cg.builder.CreateStore(v, tmp);
            llvm::Value* n = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), arr->getNumElements());
            return cg.builder.CreateCall(cg.rt_print_vec, {tmp, n});
        }
    }
    if (const EnumDecl* en = get_enum_decl(cg, ty)) {
        llvm::Value* tag = unpack_enum(cg, v);
        llvm::Value* label = cg.builder.CreateGlobalString(en->name + "::<invalid>");
        llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
        for (size_t i = 0; i < en->values.size(); i++) {
            llvm::Value* match = cg.builder.CreateICmpEQ(tag, llvm::ConstantInt::get(i32_ty, i));
            llvm::Value* name_str = cg.builder.CreateGlobalString(en->name + "::" + en->values[i]);
            label = cg.builder.CreateSelect(match, name_str, label);
        }
        return cg.builder.CreateCall(cg.rt_print_cstr, {label});
    }

    add_error(cg, e.line, "print() does not support this type");
    return nullptr;
}

bool try_emit_builtin_call(Codegen& cg, const Expr& e, llvm::Value*& out) {
    if (e.text == TYPE_VEC2)             { out = emit_vec_ctor(cg, e, 2); return true; }
    if (e.text == TYPE_VEC3)             { out = emit_vec_ctor(cg, e, 3); return true; }
    if (e.text == TYPE_VEC4)             { out = emit_vec_ctor(cg, e, 4); return true; }
    if (e.text == WINDOW_FUNC_NAME_CODE || e.text == CLEAR_FUNC_NAME_CODE) {
        if (is_gpu(cg) || cg.no_gfx) {
            add_error(cg, e.line, "'" + e.text + "()' is not available in this mode");
            out = nullptr;
            return true;
        }
    }
    if (e.text == PRINT_FUNC_NAME_CODE && is_gpu(cg)) {
        add_error(cg, e.line, "'print()' is not supported in GPU shaders");
        out = nullptr;
        return true;
    }
    if (e.text == WINDOW_FUNC_NAME_CODE) { out = emit_window_call(cg, e); return true; }
    if (e.text == CLEAR_FUNC_NAME_CODE)  { out = emit_clear_call(cg, e);  return true; }
    if (e.text == PRINT_FUNC_NAME_CODE)  { out = emit_print_call(cg, e);  return true; }
    return false;
}

// --- Buffer<T>, Arena, frame, and Pool<T> ---

static llvm::Value* emit_buffer_from(Codegen& cg, const Expr& e) {
    if (cg.no_gfx) {
        add_error(cg, e.line, "Buffer<T>::from() is not available with --no-gfx");
        return nullptr;
    }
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
            llvm::Value* elem_val = eval_rvalue(cg, emit_expr(cg, arr_expr.args[i]));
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

static llvm::Value* emit_arena_alloc_array(Codegen& cg, llvm::Value* arena_ptr, const Expr& e) {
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

    llvm::Value* count_val = eval_rvalue(cg, emit_expr(cg, e.args[0]));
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

static llvm::Value* emit_arena_alloc_one(Codegen& cg, llvm::Value* arena_ptr, const Expr& e) {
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

static llvm::Value* emit_arena_new(Codegen& cg, const Expr& e) {
    if (e.args.size() > 1) {
        add_error(cg, e.line, "Arena::new() expects 0 or 1 (initial_bytes) argument");
        return nullptr;
    }
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* cap_val = llvm::ConstantInt::get(i64_ty, 0);
    if (e.args.size() == 1) {
        llvm::Value* arg = eval_rvalue(cg, emit_expr(cg, e.args[0]));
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

static llvm::Value* emit_arena_copy_array(Codegen& cg, llvm::Value* arena_ptr, const Expr& e) {
    if (e.args.size() != 1) {
        add_error(cg, e.line, "copy expects 1 array argument: arena::copy<T>(arr)");
        return nullptr;
    }
    if (e.type_args.size() > 1) {
        add_error(cg, e.line, "copy expects at most 1 type argument: arena::copy<T>(arr)");
        return nullptr;
    }

    llvm::Type* elem_ty = nullptr;
    llvm::StructType* dyn_ty = nullptr;
    llvm::Value* src_view = nullptr;

    if (e.type_args.size() == 1) {
        if (e.type_args[0].kind == TypeKind::Void || e.type_args[0].kind == TypeKind::Ref) {
            add_error(cg, e.line, "cannot copy '" + e.type_args[0].name + "' array in Arena");
            return nullptr;
        }
        elem_ty = lower_type(cg, e.type_args[0], e.line);
        if (!elem_ty) return nullptr;
        dyn_ty = get_dyn_array_type(cg, elem_ty);
        src_view = emit_expr_for_type(cg, e.args[0], dyn_ty);
        if (!src_view) return nullptr;
        if (src_view->getType() != dyn_ty) {
            add_error(cg, e.args[0].line, "copy<T>(arr) expects an Array<T> or Array<T, N>");
            return nullptr;
        }
    } else {
        llvm::Value* raw = emit_expr(cg, e.args[0]);
        if (!raw) return nullptr;
        llvm::Type* probe_ty = raw->getType();
        if (llvm::Type* ref_elem = get_ref_elem_type(cg, probe_ty)) {
            probe_ty = ref_elem;
        }
        if (const ConstDecl* cd = get_const_decl(cg, probe_ty)) {
            (void)cd;
            probe_ty = llvm::cast<llvm::StructType>(probe_ty)->getElementType(1);
        }
        if (llvm::Type* dyn_elem = get_dyn_array_elem_type(cg, probe_ty)) {
            elem_ty = dyn_elem;
        } else if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(probe_ty)) {
            elem_ty = arr_ty->getElementType();
        }
        if (!elem_ty) {
            add_error(cg, e.args[0].line, "copy(arr) expects an Array<T> or Array<T, N>");
            return nullptr;
        }
        dyn_ty = get_dyn_array_type(cg, elem_ty);
        src_view = coerce_to_type(cg, raw, dyn_ty, &e.args[0]);
        if (!src_view || src_view->getType() != dyn_ty) {
            add_error(cg, e.args[0].line, "copy(arr) expects an Array<T> or Array<T, N>");
            return nullptr;
        }
    }

    llvm::Value* src_ptr = cg.builder.CreateExtractValue(src_view, {0}, "copy.src");
    llvm::Value* count_val = cg.builder.CreateExtractValue(src_view, {1}, "copy.len");

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Type* i64_ty = llvm::Type::getInt64Ty(cg.ctx);
    llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);
    llvm::Value* is_neg = cg.builder.CreateICmpSLT(count_val, zero32);
    llvm::Value* safe_count = cg.builder.CreateSelect(is_neg, zero32, count_val, "copy.count");

    const llvm::DataLayout& dl = cg.mod.getDataLayout();
    uint64_t elem_size = dl.getTypeAllocSize(elem_ty);
    uint64_t elem_align = dl.getABITypeAlign(elem_ty).value();

    llvm::Value* count_i64 = cg.builder.CreateZExt(safe_count, i64_ty);
    llvm::Value* total_bytes = cg.builder.CreateMul(
        count_i64, llvm::ConstantInt::get(i64_ty, elem_size), "copy.bytes");
    llvm::Value* align_val = llvm::ConstantInt::get(i64_ty, elem_align);

    llvm::Value* raw_ptr = cg.builder.CreateCall(
        cg.rt_arena_copy, {arena_ptr, src_ptr, total_bytes, align_val}, "arena.copy");

    llvm::Value* arr = llvm::PoisonValue::get(dyn_ty);
    arr = cg.builder.CreateInsertValue(arr, raw_ptr, {0});
    return cg.builder.CreateInsertValue(arr, safe_count, {1}, "arr.copy");
}

static llvm::Value* emit_arena_instance_call(Codegen& cg, const VarSlot* slot, const Expr& e) {
    llvm::Value* arena_val = cg.builder.CreateLoad(slot->type, slot->ptr, e.type.name);
    llvm::Value* arena_ptr = unpack_arena(cg, arena_val);

    if (e.text == METHOD_ALLOC)     return emit_arena_alloc_array(cg, arena_ptr, e);
    if (e.text == METHOD_ALLOC_ONE) return emit_arena_alloc_one(cg, arena_ptr, e);
    if (e.text == METHOD_COPY)      return emit_arena_copy_array(cg, arena_ptr, e);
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

static llvm::Value* emit_frame_call(Codegen& cg, const Expr& e) {
    if (e.text == METHOD_ALLOC) {
        llvm::Value* arena_ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
        return emit_arena_alloc_array(cg, arena_ptr, e);
    }
    if (e.text == METHOD_ALLOC_ONE) {
        llvm::Value* arena_ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
        return emit_arena_alloc_one(cg, arena_ptr, e);
    }
    if (e.text == METHOD_COPY) {
        llvm::Value* arena_ptr = cg.builder.CreateCall(cg.rt_frame_arena, {}, "frame.arena");
        return emit_arena_copy_array(cg, arena_ptr, e);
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

static llvm::Value* emit_pool_new(Codegen& cg, const Expr& e) {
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
        llvm::Value* arg = eval_rvalue(cg, emit_expr(cg, e.args[cap_arg_idx]));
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

    llvm::Value* raw_ptr = cg.builder.CreateCall(
        cg.rt_pool_new,
        {llvm::ConstantInt::get(i64_ty, elem_size), llvm::ConstantInt::get(i64_ty, elem_align), cap_val},
        "pool.new");
    return pack_pool(cg, pool_ty, raw_ptr);
}

static llvm::Value* emit_pool_handle_arg(Codegen& cg, llvm::Type* elem_ty,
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

static llvm::Value* emit_pool_instance_call(Codegen& cg, const VarSlot* slot,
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
        llvm::Value* res = cg.builder.CreateCall(
            cg.rt_pool_remove, {pool_ptr, unpack_handle_index(cg, h), unpack_handle_gen(cg, h)}, "pool.rm");
        return cg.builder.CreateICmpNE(res, zero32, "pool.removed");
    }

    if (e.text == METHOD_VALID) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::valid() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], METHOD_VALID);
        if (!h) return nullptr;
        llvm::Value* res = cg.builder.CreateCall(
            cg.rt_pool_valid, {pool_ptr, unpack_handle_index(cg, h), unpack_handle_gen(cg, h)}, "pool.ok");
        return cg.builder.CreateICmpNE(res, zero32, "pool.valid");
    }

    if (e.text == METHOD_GET || e.text == METHOD_REF) {
        if (e.args.size() != 1) {
            add_error(cg, e.line, "Pool::" + e.text + "() expects 1 Handle<T> argument");
            return nullptr;
        }
        llvm::Value* h = emit_pool_handle_arg(cg, elem_ty, e.args[0], e.text);
        if (!h) return nullptr;
        llvm::Value* elem_ptr = cg.builder.CreateCall(
            cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, h), unpack_handle_gen(cg, h)}, "pool.slot");
        if (e.text == METHOD_REF) {
            return pack_ref(cg, get_ref_type_for(cg, elem_ty), elem_ptr);
        }
        return cg.builder.CreateLoad(elem_ty, elem_ptr, "pool.elem");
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
        llvm::Value* elem_ptr = cg.builder.CreateCall(
            cg.rt_pool_get, {pool_ptr, unpack_handle_index(cg, h), unpack_handle_gen(cg, h)}, "pool.slot");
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

llvm::Value* emit_static_call(Codegen& cg, const Expr& e) {
    if (is_gpu(cg)) {
        add_error(cg, e.line, "CPU runtime/module call '" + e.type.name + "::" + e.text + "' is not supported in GPU shaders");
        return nullptr;
    }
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
