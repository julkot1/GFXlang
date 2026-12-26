#include "cpu_context.h"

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

void add_error(CpuCodegen& cg, int line, const std::string& msg) {
    cg.errors->push_back("line " + std::to_string(line) + ": " + msg);
}

const VarSlot* lookup_var(const CpuCodegen& cg, const std::string& name) {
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

llvm::AllocaInst* create_entry_alloca(CpuCodegen& cg, llvm::Type* ty, const std::string& name) {
    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    llvm::IRBuilder<> tmp_builder(&fn->getEntryBlock(), fn->getEntryBlock().begin());
    return tmp_builder.CreateAlloca(ty, nullptr, name);
}

llvm::StructType* get_arena_type(CpuCodegen& cg) {
    if (!cg.arena_ty) {
        llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
        cg.arena_ty = llvm::StructType::create(cg.ctx, {ptr_ty}, "gfx.Arena");
    }
    return cg.arena_ty;
}

llvm::StructType* get_null_type(CpuCodegen& cg) {
    if (!cg.null_ty) {
        cg.null_ty = llvm::StructType::create(cg.ctx, {}, "gfx.Null");
    }
    return cg.null_ty;
}

llvm::StructType* get_string_type(CpuCodegen& cg) {
    if (!cg.string_ty) {
        llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
        llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
        cg.string_ty = llvm::StructType::create(cg.ctx, {ptr_ty, i32_ty}, "gfx.String");
    }
    return cg.string_ty;
}

bool is_string_type(const CpuCodegen& cg, llvm::Type* ty) {
    return cg.string_ty && ty == cg.string_ty;
}

llvm::StructType* get_dyn_array_type(CpuCodegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    return cg.dyn_arrays.get_or_create(cg.ctx, elem_ty, {ptr_ty, i32_ty}, "gfx.Array");
}

llvm::Type* get_dyn_array_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    return cg.dyn_arrays.elem(ty);
}

llvm::StructType* get_pool_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    return cg.pools.get_or_create(cg.ctx, elem_ty, {ptr_ty}, "gfx.Pool");
}

llvm::Type* get_pool_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    return cg.pools.elem(ty);
}

llvm::StructType* get_handle_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    return cg.handles.get_or_create(cg.ctx, elem_ty, {i32_ty, i32_ty}, "gfx.Handle");
}

llvm::Type* get_handle_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    return cg.handles.elem(ty);
}

llvm::StructType* get_ref_type_for(CpuCodegen& cg, llvm::Type* elem_ty) {
    llvm::Type* ptr_ty = llvm::PointerType::getUnqual(cg.ctx);
    return cg.refs.get_or_create(cg.ctx, elem_ty, {ptr_ty}, "gfx.Ref");
}

llvm::Type* get_ref_elem_type(const CpuCodegen& cg, llvm::Type* ty) {
    return cg.refs.elem(ty);
}

const EnumDecl* get_enum_decl(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.enum_by_type.find(st);
    return (it != cg.enum_by_type.end()) ? it->second : nullptr;
}

const ConstDecl* get_const_decl(const CpuCodegen& cg, llvm::Type* ty) {
    auto* st = llvm::dyn_cast<llvm::StructType>(ty);
    if (!st) return nullptr;
    auto it = cg.const_by_type.find(st);
    return (it != cg.const_by_type.end()) ? it->second : nullptr;
}

llvm::Value* pack_arena(CpuCodegen& cg, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(get_arena_type(cg));
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "arena");
}

llvm::Value* unpack_arena(CpuCodegen& cg, llvm::Value* arena_val) {
    return cg.builder.CreateExtractValue(arena_val, {0}, "arena.ptr");
}

llvm::Value* pack_string(CpuCodegen& cg, llvm::Value* ptr_val, llvm::Value* len_val) {
    llvm::Value* agg = llvm::PoisonValue::get(get_string_type(cg));
    agg = cg.builder.CreateInsertValue(agg, ptr_val, {0});
    return cg.builder.CreateInsertValue(agg, len_val, {1}, "str");
}

llvm::Value* unpack_string_ptr(CpuCodegen& cg, llvm::Value* str_val) {
    return cg.builder.CreateExtractValue(str_val, {0}, "str.ptr");
}

llvm::Value* unpack_string_len(CpuCodegen& cg, llvm::Value* str_val) {
    return cg.builder.CreateExtractValue(str_val, {1}, "str.len");
}

llvm::Value* pack_pool(CpuCodegen& cg, llvm::StructType* pool_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(pool_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "pool");
}

llvm::Value* unpack_pool(CpuCodegen& cg, llvm::Value* pool_val) {
    return cg.builder.CreateExtractValue(pool_val, {0}, "pool.ptr");
}

llvm::Value* pack_handle(CpuCodegen& cg, llvm::StructType* handle_ty,
                         llvm::Value* idx_val, llvm::Value* gen_val) {
    llvm::Value* agg = llvm::PoisonValue::get(handle_ty);
    agg = cg.builder.CreateInsertValue(agg, idx_val, {0});
    return cg.builder.CreateInsertValue(agg, gen_val, {1}, "handle");
}

llvm::Value* unpack_handle_index(CpuCodegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {0}, "handle.idx");
}

llvm::Value* unpack_handle_gen(CpuCodegen& cg, llvm::Value* handle_val) {
    return cg.builder.CreateExtractValue(handle_val, {1}, "handle.gen");
}

llvm::Value* pack_ref(CpuCodegen& cg, llvm::StructType* ref_ty, llvm::Value* raw_ptr) {
    llvm::Value* agg = llvm::PoisonValue::get(ref_ty);
    return cg.builder.CreateInsertValue(agg, raw_ptr, {0}, "ref");
}

llvm::Value* unpack_ref(CpuCodegen& cg, llvm::Value* ref_val) {
    return cg.builder.CreateExtractValue(ref_val, {0}, "ref.ptr");
}

llvm::Value* pack_enum(CpuCodegen& cg, llvm::StructType* enum_ty, llvm::Value* tag_i32) {
    llvm::Value* agg = llvm::PoisonValue::get(enum_ty);
    return cg.builder.CreateInsertValue(agg, tag_i32, {0}, "enum");
}

llvm::Value* unpack_enum(CpuCodegen& cg, llvm::Value* enum_val) {
    return cg.builder.CreateExtractValue(enum_val, {0}, "enum.tag");
}

llvm::Value* pack_const(CpuCodegen& cg, llvm::StructType* const_ty,
                        llvm::Value* tag_i32, llvm::Value* val) {
    llvm::Value* agg = llvm::PoisonValue::get(const_ty);
    agg = cg.builder.CreateInsertValue(agg, tag_i32, {0});
    return cg.builder.CreateInsertValue(agg, val, {1}, "const");
}

llvm::Value* unpack_const_tag(CpuCodegen& cg, llvm::Value* const_val) {
    return cg.builder.CreateExtractValue(const_val, {0}, "const.tag");
}

llvm::Value* unpack_const_val(CpuCodegen& cg, llvm::Value* const_val) {
    return cg.builder.CreateExtractValue(const_val, {1}, "const.val");
}

llvm::Value* deref_if_ref(CpuCodegen& cg, llvm::Value* val) {
    if (!val) return nullptr;
    if (llvm::Type* elem_ty = get_ref_elem_type(cg, val->getType())) {
        return cg.builder.CreateLoad(elem_ty, unpack_ref(cg, val), "ref.load");
    }
    return val;
}

llvm::Value* unwrap_const(CpuCodegen& cg, llvm::Value* val) {
    if (!val) return nullptr;
    if (get_const_decl(cg, val->getType())) {
        return unpack_const_val(cg, val);
    }
    return val;
}

llvm::Value* eval_rvalue(CpuCodegen& cg, llvm::Value* val) {
    return unwrap_const(cg, deref_if_ref(cg, val));
}

llvm::Value* coerce_to_type(CpuCodegen& cg, llvm::Value* val, llvm::Type* dst_ty,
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

llvm::Type* get_pool_type(CpuCodegen& cg, const Type& t, int line) {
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

llvm::Type* lower_type(CpuCodegen& cg, const Type& t, int line) {
    llvm::Type* f32 = llvm::Type::getFloatTy(cg.ctx);
    switch (t.kind) {
        case TypeKind::Int:     return llvm::Type::getInt32Ty(cg.ctx);
        case TypeKind::U8:      return llvm::Type::getInt8Ty(cg.ctx);
        case TypeKind::Float:   return f32;
        case TypeKind::Bool:    return llvm::Type::getInt1Ty(cg.ctx);
        case TypeKind::String:  return get_string_type(cg);
        case TypeKind::CString: return llvm::PointerType::getUnqual(cg.ctx);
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
