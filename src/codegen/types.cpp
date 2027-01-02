#include "context.h"

llvm::StructType* TaggedTypeCache::get_or_create(llvm::LLVMContext& ctx,
                                                 llvm::Type* elem_ty,
                                                 llvm::ArrayRef<llvm::Type*> body,
                                                 const char* name) {
    auto it = by_elem.find(elem_ty);
    if (it != by_elem.end()) return it->second;

    llvm::StructType* st = llvm::StructType::create(ctx, body, name);
    by_elem[elem_ty] = st;
    elem_of[st] = elem_ty;
    return st;
}

llvm::Type* TaggedTypeCache::elem(llvm::Type* ty) const {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = elem_of.find(st);
    return (it != elem_of.end()) ? it->second : nullptr;
}

void add_error(Codegen& cg, int line, const std::string& msg) {
    cg.errors->push_back("line " + std::to_string(line) + ": " + msg);
}

const VarSlot* lookup_var(const Codegen& cg, const std::string& name) {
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

int find_field_index(const StructDecl& decl, const std::string& name) {
    for (size_t i = 0; i < decl.fields.size(); i++) {
        if (decl.fields[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

int swizzle_index(char c) {
    switch (c) {
        case 'x': case 'r': return 0;
        case 'y': case 'g': return 1;
        case 'z': case 'b': return 2;
        case 'w': case 'a': return 3;
        default:            return -1;
    }
}

llvm::AllocaInst* create_entry_alloca(Codegen& cg, llvm::Type* ty, const std::string& name) {
    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    llvm::IRBuilder<> tmp_builder(&fn->getEntryBlock(), fn->getEntryBlock().begin());
    return tmp_builder.CreateAlloca(ty, nullptr, name);
}

// --- Vector Helpers: [N x float] on CPU, <N x float> on GPU ---

llvm::Type* make_vec_type(Codegen& cg, unsigned dim) {
    llvm::Type* f32 = llvm::Type::getFloatTy(cg.ctx);
    if (is_gpu(cg)) {
        return llvm::FixedVectorType::get(f32, dim);
    }
    return llvm::ArrayType::get(f32, dim);
}

unsigned get_vec_dim(const Codegen& cg, llvm::Type* ty) {
    if (!ty) return 0;
    if (is_gpu(cg)) {
        if (auto* vt = llvm::dyn_cast<llvm::FixedVectorType>(ty)) {
            if (vt->getElementType()->isFloatTy()) {
                return vt->getNumElements();
            }
        }
        return 0;
    }
    if (auto* at = llvm::dyn_cast<llvm::ArrayType>(ty)) {
        if (at->getElementType()->isFloatTy()) {
            return static_cast<unsigned>(at->getNumElements());
        }
    }
    return 0;
}

llvm::Value* vec_extract(Codegen& cg, llvm::Value* v, unsigned idx) {
    if (llvm::isa<llvm::FixedVectorType>(v->getType())) {
        return cg.builder.CreateExtractElement(
            v, llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), idx));
    }
    return cg.builder.CreateExtractValue(v, {idx});
}

llvm::Value* vec_insert(Codegen& cg, llvm::Value* v, llvm::Value* elem, unsigned idx) {
    if (llvm::isa<llvm::FixedVectorType>(v->getType())) {
        return cg.builder.CreateInsertElement(
            v, elem, llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), idx));
    }
    return cg.builder.CreateInsertValue(v, elem, {idx});
}

bool is_gpu_supported_type(const Type& t) {
    switch (t.kind) {
        case TypeKind::Int:
        case TypeKind::U8:
        case TypeKind::Float:
        case TypeKind::Bool:
        case TypeKind::Void:
        case TypeKind::Vector2:
        case TypeKind::Vector3:
        case TypeKind::Vector4:
        case TypeKind::Matrix2:
        case TypeKind::Matrix3:
        case TypeKind::Matrix4:
        case TypeKind::Struct:
            return true;
        case TypeKind::Array:
            return t.array_size >= 0 && t.params.size() == 1 && is_gpu_supported_type(t.params[0]);
        case TypeKind::Tuple:
            for (const Type& p : t.params) {
                if (!is_gpu_supported_type(p)) return false;
            }
            return true;
        case TypeKind::String:
        case TypeKind::CString:
        case TypeKind::Buffer:
        case TypeKind::Arena:
        case TypeKind::Pool:
        case TypeKind::Handle:
        case TypeKind::Ref:
        case TypeKind::Ptr:
            return false;
    }
    return false;
}

llvm::StructType* get_arena_type(Codegen& cg) {
    if (!cg.arena_ty) {
        llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
        cg.arena_ty = llvm::StructType::create(cg.ctx, {ptr_ty}, "gfx.Arena");
    }
    return cg.arena_ty;
}

llvm::StructType* get_null_type(Codegen& cg) {
    if (!cg.null_ty) {
        cg.null_ty = llvm::StructType::create(cg.ctx, {}, "gfx.Null");
    }
    return cg.null_ty;
}

llvm::StructType* get_string_type(Codegen& cg) {
    if (!cg.string_ty) {
        llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
        llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
        cg.string_ty = llvm::StructType::create(cg.ctx, {ptr_ty, i32_ty}, "gfx.String");
    }
    return cg.string_ty;
}

bool is_string_type(const Codegen& cg, llvm::Type* ty) {
    return cg.string_ty && ty == cg.string_ty;
}

llvm::StructType* get_dyn_array_type(Codegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    return cg.dyn_arrays.get_or_create(cg.ctx, elem_ty, {ptr_ty, i32_ty}, "gfx.Array");
}

llvm::Type* get_dyn_array_elem_type(const Codegen& cg, llvm::Type* ty) {
    return cg.dyn_arrays.elem(ty);
}

llvm::StructType* get_pool_type_for(Codegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    return cg.pools.get_or_create(cg.ctx, elem_ty, {ptr_ty}, "gfx.Pool");
}

llvm::Type* get_pool_elem_type(const Codegen& cg, llvm::Type* ty) {
    return cg.pools.elem(ty);
}

llvm::StructType* get_handle_type_for(Codegen& cg, llvm::Type* elem_ty) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    return cg.handles.get_or_create(cg.ctx, elem_ty, {i32_ty, i32_ty}, "gfx.Handle");
}

llvm::Type* get_handle_elem_type(const Codegen& cg, llvm::Type* ty) {
    return cg.handles.elem(ty);
}

llvm::StructType* get_ref_type_for(Codegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    return cg.refs.get_or_create(cg.ctx, elem_ty, {ptr_ty}, "gfx.Ref");
}

llvm::Type* get_ref_elem_type(const Codegen& cg, llvm::Type* ty) {
    return cg.refs.elem(ty);
}

const EnumDecl* get_enum_decl(const Codegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.enum_by_type.find(st);
    return (it != cg.enum_by_type.end()) ? it->second : nullptr;
}

const ConstDecl* get_const_decl(const Codegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.const_by_type.find(st);
    return (it != cg.const_by_type.end()) ? it->second : nullptr;
}

llvm::Value* pack_arena(Codegen& cg, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(get_arena_type(cg));
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "arena");
}

llvm::Value* unpack_arena(Codegen& cg, llvm::Value* arena_val) {
    return cg.builder.CreateExtractValue(arena_val, {0}, "arena.ptr");
}

llvm::Value* pack_string(Codegen& cg, llvm::Value* ptr_val, llvm::Value* len_val) {
    llvm::Value* agg = llvm::PoisonValue::get(get_string_type(cg));
    agg = cg.builder.CreateInsertValue(agg, ptr_val, {0});
    return cg.builder.CreateInsertValue(agg, len_val, {1}, "str");
}

llvm::Value* unpack_string_ptr(Codegen& cg, llvm::Value* str_val) {
    return cg.builder.CreateExtractValue(str_val, {0}, "str.ptr");
}

llvm::Value* unpack_string_len(Codegen& cg, llvm::Value* str_val) {
    return cg.builder.CreateExtractValue(str_val, {1}, "str.len");
}

llvm::Value* pack_pool(Codegen& cg, llvm::StructType* pool_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(pool_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "pool");
}

llvm::Value* unpack_pool(Codegen& cg, llvm::Value* pool_val) {
    return cg.builder.CreateExtractValue(pool_val, {0}, "pool.ptr");
}

llvm::Value* pack_handle(Codegen& cg, llvm::StructType* handle_ty,
                         llvm::Value* idx_val, llvm::Value* gen_val) {
    llvm::Value* agg = llvm::PoisonValue::get(handle_ty);
    agg = cg.builder.CreateInsertValue(agg, idx_val, {0});
    return cg.builder.CreateInsertValue(agg, gen_val, {1}, "handle");
}

llvm::Value* unpack_handle_index(Codegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {0}, "handle.idx");
}

llvm::Value* unpack_handle_gen(Codegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {1}, "handle.gen");
}

llvm::Value* pack_ref(Codegen& cg, llvm::StructType* ref_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(ref_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "ref");
}

llvm::Value* unpack_ref(Codegen& cg, llvm::Value* ref_val) {
    return cg.builder.CreateExtractValue(ref_val, {0}, "ref.ptr");
}

llvm::Value* pack_enum(Codegen& cg, llvm::StructType* enum_ty, llvm::Value* tag_i32) {
    llvm::Value* agg = llvm::PoisonValue::get(enum_ty);
    return cg.builder.CreateInsertValue(agg, tag_i32, {0}, "enum");
}

llvm::Value* unpack_enum(Codegen& cg, llvm::Value* enum_val) {
    return cg.builder.CreateExtractValue(enum_val, {0}, "enum.tag");
}

llvm::Value* pack_const(Codegen& cg, llvm::StructType* const_ty,
                        llvm::Value* tag_i32, llvm::Value* val) {
    llvm::Value* agg = llvm::PoisonValue::get(const_ty);
    agg = cg.builder.CreateInsertValue(agg, tag_i32, {0});
    return cg.builder.CreateInsertValue(agg, val, {1}, "const");
}

llvm::Value* unpack_const_tag(Codegen& cg, llvm::Value* const_val) {
    return cg.builder.CreateExtractValue(const_val, {0}, "const.tag");
}

llvm::Value* unpack_const_val(Codegen& cg, llvm::Value* const_val) {
    return cg.builder.CreateExtractValue(const_val, {1}, "const.val");
}

llvm::Value* deref_if_ref(Codegen& cg, llvm::Value* val) {
    if (!val) return nullptr;
    if (llvm::Type* elem_ty = get_ref_elem_type(cg, val->getType())) {
        return cg.builder.CreateLoad(elem_ty, unpack_ref(cg, val), "ref.load");
    }
    return val;
}

llvm::Value* unwrap_const(Codegen& cg, llvm::Value* val) {
    if (!val) return nullptr;
    if (get_const_decl(cg, val->getType())) {
        return unpack_const_val(cg, val);
    }
    return val;
}

llvm::Value* eval_rvalue(Codegen& cg, llvm::Value* val) {
    return unwrap_const(cg, deref_if_ref(cg, val));
}

llvm::Value* coerce_to_type(Codegen& cg, llvm::Value* val, llvm::Type* dst_ty,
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
        if (get_const_decl(cg, ref_elem)) {
            val = cg.builder.CreateLoad(ref_elem, unpack_ref(cg, val), "ref.load");
        } else {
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
    }

    if (get_const_decl(cg, val->getType())) {
        val = unpack_const_val(cg, val);
        if (val->getType() == dst_ty) return val;
    }

    if (dst_ty->isIntegerTy(8) && val->getType()->isIntegerTy(32) &&
        src_expr && src_expr->kind == ExprKind::IntLit) {
        if (auto* ci = llvm::dyn_cast<llvm::ConstantInt>(val)) {
            int64_t raw = ci->getSExtValue();
            if (raw >= 0 && raw <= 255) {
                return llvm::ConstantInt::get(dst_ty, static_cast<uint64_t>(raw));
            }
        }
    }

    if (src_expr && src_expr->kind == ExprKind::Array) {
        if (auto* src_arr = llvm::dyn_cast<llvm::ArrayType>(val->getType())) {
            llvm::Type* want_elem = nullptr;
            if (auto* dst_arr = llvm::dyn_cast<llvm::ArrayType>(dst_ty)) {
                want_elem = dst_arr->getElementType();
            } else {
                want_elem = get_dyn_array_elem_type(cg, dst_ty);
            }
            if (want_elem && want_elem->isIntegerTy(8) && src_arr->getElementType()->isIntegerTy(32)) {
                bool all_u8_lits = (src_expr->args.size() == src_arr->getNumElements());
                for (const Expr& item : src_expr->args) {
                    if (item.kind != ExprKind::IntLit) { all_u8_lits = false; break; }
                    int v_int = std::stoi(item.text);
                    if (v_int < 0 || v_int > 255) { all_u8_lits = false; break; }
                }
                if (all_u8_lits) {
                    auto* u8_arr_ty = llvm::ArrayType::get(want_elem, src_arr->getNumElements());
                    llvm::Value* agg = llvm::PoisonValue::get(u8_arr_ty);
                    for (unsigned i = 0; i < src_expr->args.size(); i++) {
                        int v_int = std::stoi(src_expr->args[i].text);
                        agg = cg.builder.CreateInsertValue(
                            agg, llvm::ConstantInt::get(want_elem, static_cast<uint64_t>(v_int)), {i});
                    }
                    if (u8_arr_ty == dst_ty) return agg;
                    val = agg;
                }
            }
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

static llvm::Type* lower_tuple_type(Codegen& cg, const Type& t, int line) {
    std::vector<llvm::Type*> elems;
    for (const Type& elem : t.params) {
        llvm::Type* lt = lower_type(cg, elem, line);
        if (!lt) return nullptr;
        elems.push_back(lt);
    }
    return llvm::StructType::get(cg.ctx, elems);
}

static llvm::Type* lower_struct_type(Codegen& cg, const Type& t, int line) {
    if (t.name.empty()) return llvm::Type::getVoidTy(cg.ctx);
    auto it = cg.structs.find(t.name);
    if (it != cg.structs.end()) return it->second;
    auto eit = cg.enums.find(t.name);
    if (eit != cg.enums.end()) return eit->second;
    auto cit = cg.consts.find(t.name);
    if (cit != cg.consts.end()) {
        if (!t.params.empty()) {
            const ConstDecl* cd = cg.const_decls.at(t.name);
            if (t.params.size() != 1) {
                add_error(cg, line, "consts type '" + t.name + "' expects a single type argument");
                return nullptr;
            }
            llvm::Type* arg_ty = lower_type(cg, t.params[0], line);
            llvm::Type* expected_ty = lower_type(cg, cd->type, cd->line);
            if (!arg_ty || !expected_ty) return nullptr;
            if (arg_ty != expected_ty) {
                add_error(cg, line, "type argument mismatch for consts '" + t.name + "'");
                return nullptr;
            }
        }
        return cit->second;
    }
    add_error(cg, line, "unknown type '" + t.name + "'");
    return nullptr;
}

static llvm::Type* lower_array_type(Codegen& cg, const Type& t, int line) {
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

llvm::Type* get_pool_type(Codegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Pool expects a single type argument: Pool<T>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return get_pool_type_for(cg, elem_ty);
}

static llvm::Type* get_handle_type(Codegen& cg, const Type& t, int line) {
    if (t.params.size() != 1) {
        add_error(cg, line, "Handle expects a single type argument: Handle<T>");
        return nullptr;
    }
    llvm::Type* elem_ty = lower_type(cg, t.params[0], line);
    if (!elem_ty) return nullptr;
    return get_handle_type_for(cg, elem_ty);
}

static llvm::Type* get_ref_type(Codegen& cg, const Type& t, int line) {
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

llvm::Type* lower_type(Codegen& cg, const Type& t, int line) {
    if (is_gpu(cg) && !is_gpu_supported_type(t)) {
        add_error(cg, line, "type '" + t.name + "' is not supported in GPU shaders");
        return nullptr;
    }
    llvm::Type* f32 = llvm::Type::getFloatTy(cg.ctx);
    switch (t.kind) {
        case TypeKind::Int:     return llvm::Type::getInt32Ty(cg.ctx);
        case TypeKind::U8:      return llvm::Type::getInt8Ty(cg.ctx);
        case TypeKind::Float:   return f32;
        case TypeKind::Bool:    return llvm::Type::getInt1Ty(cg.ctx);
        case TypeKind::String:  return get_string_type(cg);
        case TypeKind::CString: return llvm::PointerType::getUnqual(cg.ctx);
        case TypeKind::Void:    return llvm::Type::getVoidTy(cg.ctx);
        case TypeKind::Vector2: return make_vec_type(cg, 2);
        case TypeKind::Vector3: return make_vec_type(cg, 3);
        case TypeKind::Vector4: return make_vec_type(cg, 4);
        case TypeKind::Matrix2: return llvm::ArrayType::get(make_vec_type(cg, 2), 2);
        case TypeKind::Matrix3: return llvm::ArrayType::get(make_vec_type(cg, 3), 3);
        case TypeKind::Matrix4: return llvm::ArrayType::get(make_vec_type(cg, 4), 4);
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

// --- Shared Type/Decl Registration ---

static bool type_contains_struct(llvm::Type* ty, llvm::StructType* target) {
    if (ty == target) return true;
    if (auto* arr = llvm::dyn_cast<llvm::ArrayType>(ty)) {
        return type_contains_struct(arr->getElementType(), target);
    }
    if (auto* st = llvm::dyn_cast<llvm::StructType>(ty)) {
        if (st->isOpaque()) return false;
        for (llvm::Type* elem : st->elements()) {
            if (type_contains_struct(elem, target)) return true;
        }
    }
    return false;
}

void emit_enums(Codegen& cg, const std::vector<LoadedModule>& modules) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    for (const LoadedModule& m : modules) {
        for (const EnumDecl& en : m.ast.enums) {
            if (cg.enums.count(en.name)) {
                add_error(cg, en.line, "redefinition of enum '" + en.name + "'");
                continue;
            }
            for (size_t i = 0; i < en.values.size(); i++) {
                for (size_t j = 0; j < i; j++) {
                    if (en.values[i] == en.values[j]) {
                        add_error(cg, en.line, "duplicate variant '" + en.values[i] + "' in enum '" + en.name + "'");
                    }
                }
            }
            llvm::StructType* st = llvm::StructType::create(cg.ctx, {i32_ty}, "enum." + en.name);
            cg.enums[en.name] = st;
            cg.enum_decls[en.name] = &en;
            cg.enum_by_type[st] = &en;
        }
    }
}

void declare_consts(Codegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const ConstDecl& c : m.ast.consts) {
            if (is_gpu(cg) && !is_gpu_supported_type(c.type)) continue;
            if (cg.consts.count(c.name)) {
                add_error(cg, c.line, "redefinition of consts '" + c.name + "'");
                continue;
            }
            if (cg.enums.count(c.name)) {
                add_error(cg, c.line, "consts '" + c.name + "' conflicts with enum of the same name");
                continue;
            }
            for (size_t i = 0; i < c.values.size(); i++) {
                for (size_t j = 0; j < i; j++) {
                    if (c.values[i].first == c.values[j].first) {
                        add_error(cg, c.line, "duplicate constant '" + c.values[i].first + "' in consts '" + c.name + "'");
                    }
                }
            }
            llvm::StructType* st = llvm::StructType::create(cg.ctx, "consts." + c.name);
            cg.consts[c.name] = st;
            cg.const_decls[c.name] = &c;
            cg.const_by_type[st] = &c;
        }
    }
}

void emit_structs(Codegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const StructDecl& st : m.ast.structs) {
            if (is_gpu(cg)) {
                bool ok = true;
                for (const Field& f : st.fields) {
                    if (!is_gpu_supported_type(f.type)) { ok = false; break; }
                }
                if (!ok) continue;
            }
            if (cg.enums.count(st.name)) {
                add_error(cg, st.line, "struct '" + st.name + "' conflicts with enum of the same name");
                continue;
            }
            if (cg.consts.count(st.name)) {
                add_error(cg, st.line, "struct '" + st.name + "' conflicts with consts of the same name");
                continue;
            }
            cg.structs[st.name] = llvm::StructType::create(cg.ctx, st.name);
            cg.struct_decls[st.name] = &st;
        }
    }

    for (const LoadedModule& m : modules) {
        for (const StructDecl& st : m.ast.structs) {
            auto sit = cg.structs.find(st.name);
            if (sit == cg.structs.end() || cg.struct_decls[st.name] != &st) continue;
            std::vector<llvm::Type*> field_types;
            bool ok = true;
            for (const Field& f : st.fields) {
                size_t err_before = cg.errors->size();
                llvm::Type* ft = lower_type(cg, f.type, f.line);
                if (!ft) {
                    if (is_gpu(cg)) {
                        cg.errors->resize(err_before);
                        ok = false;
                        break;
                    }
                    return;
                }
                field_types.push_back(ft);
            }
            if (ok) {
                sit->second->setBody(field_types, false);
            } else {
                cg.structs.erase(st.name);
                cg.struct_decls.erase(st.name);
            }
        }
    }
}

void define_consts(Codegen& cg, const std::vector<LoadedModule>& modules) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    for (const LoadedModule& m : modules) {
        for (const ConstDecl& c : m.ast.consts) {
            auto cit = cg.consts.find(c.name);
            if (cit == cg.consts.end() || cg.const_decls[c.name] != &c) continue;
            size_t err_before = cg.errors->size();
            llvm::Type* val_ty = lower_type(cg, c.type, c.line);
            if (!val_ty) {
                if (is_gpu(cg)) cg.errors->resize(err_before);
                continue;
            }
            if (val_ty->isVoidTy()) {
                add_error(cg, c.line, "consts '" + c.name + "' cannot have type 'void'");
                continue;
            }
            if (get_ref_elem_type(cg, val_ty)) {
                add_error(cg, c.line, "consts '" + c.name + "' cannot have type Ref<T>");
                continue;
            }
            if (type_contains_struct(val_ty, cit->second)) {
                add_error(cg, c.line, "recursive value type in consts '" + c.name + "'");
                continue;
            }
            cit->second->setBody({i32_ty, val_ty}, false);
        }
    }
}

void validate_consts(Codegen& cg, const std::vector<LoadedModule>& modules) {
    auto* void_fn_ty = llvm::FunctionType::get(llvm::Type::getVoidTy(cg.ctx), false);
    llvm::Function* tmp_fn = llvm::Function::Create(
        void_fn_ty, llvm::Function::PrivateLinkage, "__gfxlang_const_check", cg.mod);
    llvm::BasicBlock* tmp_bb = llvm::BasicBlock::Create(cg.ctx, "entry", tmp_fn);
    cg.builder.SetInsertPoint(tmp_bb);
    cg.locals.clear();

    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    for (const LoadedModule& m : modules) {
        cg.current_mod = &m;
        for (const ConstDecl& c : m.ast.consts) {
            auto cit = cg.consts.find(c.name);
            if (cit == cg.consts.end() || cg.const_decls[c.name] != &c || cit->second->isOpaque()) continue;
            llvm::StructType* st = cit->second;
            llvm::Type* val_ty = st->getElementType(1);

            std::vector<llvm::Constant*>& cached = cg.const_values[c.name];
            cached.resize(c.values.size(), nullptr);

            for (size_t i = 0; i < c.values.size(); i++) {
                const auto& [vname, vexpr] = c.values[i];
                std::string key = c.name + "::" + vname;
                cg.evaluating_consts.insert(key);
                llvm::Value* val = emit_expr_for_type(cg, vexpr, val_ty);
                cg.evaluating_consts.erase(key);
                if (!val) continue;
                if (val->getType() != val_ty) {
                    add_error(cg, vexpr.line,
                              "type mismatch for constant '" + vname + "' in consts '" + c.name + "'");
                    continue;
                }
                if (auto* cv = llvm::dyn_cast<llvm::Constant>(val)) {
                    llvm::Constant* tag = llvm::ConstantInt::get(i32_ty, static_cast<uint64_t>(i));
                    cached[i] = llvm::ConstantStruct::get(st, {tag, cv});
                }
            }
        }
    }

    cg.builder.ClearInsertionPoint();
    tmp_fn->eraseFromParent();
}
