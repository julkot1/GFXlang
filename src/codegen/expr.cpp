#include "context.h"

bool can_attempt_lvalue(const Expr& e) {
    return e.kind == ExprKind::Ident ||
           e.kind == ExprKind::FieldAccess ||
           e.kind == ExprKind::Index;
}

LValue unwrap_ref_lvalue(Codegen& cg, LValue lv) {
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

LValue emit_lvalue(Codegen& cg, const Expr& e, bool report_errors) {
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

        if (auto* vec_ty = llvm::dyn_cast<llvm::FixedVectorType>(base_lv.type)) {
            if (e.text.size() == 1) {
                int idx = swizzle_index(e.text[0]);
                if (idx >= 0 && static_cast<unsigned>(idx) < vec_ty->getNumElements()) {
                    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
                    llvm::Value* comp_ptr = cg.builder.CreateInBoundsGEP(
                        vec_ty, base_lv.ptr,
                        {llvm::ConstantInt::get(i32_ty, 0), llvm::ConstantInt::get(i32_ty, idx)},
                        e.text + ".ptr");
                    return {comp_ptr, vec_ty->getElementType(), base_lv.from_local_stack};
                }
            }
        }

        return fail(e.line, "cannot access field '." + e.text + "'");
    }

    if (e.kind == ExprKind::Index) {
        llvm::Value* idx = eval_rvalue(cg, emit_expr(cg, e.args[1]));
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
                if (!idx->getType()->isIntegerTy(32)) {
                    return fail(e.args[1].line, "array index must be int");
                }
                llvm::Value* zero = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), 0);
                llvm::Value* elem_ptr = cg.builder.CreateInBoundsGEP(arr_ty, base_lv.ptr, {zero, idx}, "elem.ptr");
                return unwrap_ref_lvalue(cg, {elem_ptr, arr_ty->getElementType(), base_lv.from_local_stack});
            }
            if (is_string_type(cg, base_lv.type)) {
                return fail(e.line, "cannot assign or take reference to string index; strings are immutable (use Array<u8> for mutable bytes)");
            }
            return fail(e.line, "cannot index non-array/non-pool expression");
        }

        llvm::Value* base_val = eval_rvalue(cg, emit_expr(cg, e.args[0]));
        if (!base_val) return {};
        if (is_string_type(cg, base_val->getType())) {
            return fail(e.line, "cannot assign or take reference to string index; strings are immutable (use Array<u8> for mutable bytes)");
        }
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

llvm::Value* emit_expr_for_type(Codegen& cg, const Expr& expr,
                                llvm::Type* dst_ty, bool* out_from_local_stack) {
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

static llvm::Value* emit_ident(Codegen& cg, const Expr& e) {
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

static llvm::Value* emit_scoped_ident(Codegen& cg, const Expr& e) {
    auto eit = cg.enums.find(e.type.name);
    auto dit = cg.enum_decls.find(e.type.name);
    if (eit != cg.enums.end() && dit != cg.enum_decls.end()) {
        if (!e.type.params.empty()) {
            add_error(cg, e.line, "enum '" + e.type.name + "' does not take type arguments");
            return nullptr;
        }
        const EnumDecl& en = *dit->second;
        for (size_t i = 0; i < en.values.size(); i++) {
            if (en.values[i] == e.text) {
                llvm::Constant* tag = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), static_cast<uint64_t>(i));
                return llvm::ConstantStruct::get(eit->second, {tag});
            }
        }
        add_error(cg, e.line, "enum '" + e.type.name + "' has no variant '" + e.text + "'");
        return nullptr;
    }

    auto cit = cg.consts.find(e.type.name);
    auto cdit = cg.const_decls.find(e.type.name);
    if (cit != cg.consts.end() && cdit != cg.const_decls.end()) {
        if (!lower_type(cg, e.type, e.line)) return nullptr;
        llvm::StructType* st = cit->second;
        if (st->isOpaque()) return nullptr;

        const ConstDecl& cd = *cdit->second;
        for (size_t i = 0; i < cd.values.size(); i++) {
            if (cd.values[i].first == e.text) {
                auto vit = cg.const_values.find(cd.name);
                if (vit != cg.const_values.end() && i < vit->second.size() && vit->second[i]) {
                    return vit->second[i];
                }

                std::string key = cd.name + "::" + e.text;
                if (cg.evaluating_consts.count(key)) {
                    add_error(cg, e.line, "circular constant definition involving '" + key + "'");
                    return nullptr;
                }
                cg.evaluating_consts.insert(key);
                llvm::Type* val_ty = st->getElementType(1);
                llvm::Value* val = emit_expr_for_type(cg, cd.values[i].second, val_ty);
                cg.evaluating_consts.erase(key);
                if (!val) return nullptr;
                if (val->getType() != val_ty) {
                    add_error(cg, cd.values[i].second.line,
                              "type mismatch for constant '" + e.text + "' in consts '" + cd.name + "'");
                    return nullptr;
                }

                llvm::Value* tag = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), static_cast<uint64_t>(i));
                return pack_const(cg, st, tag, val);
            }
        }

        add_error(cg, e.line, "consts '" + e.type.name + "' has no constant '" + e.text + "'");
        return nullptr;
    }

    add_error(cg, e.line, "unknown enum or consts '" + e.type.name + "' in '" + e.type.name + "::" + e.text + "'");
    return nullptr;
}

llvm::Value* emit_fn_call(Codegen& cg, llvm::Function* fn, const Expr& e) {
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

llvm::Value* emit_module_call(Codegen& cg, const Expr& e) {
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

static llvm::Value* emit_call(Codegen& cg, const Expr& e) {
    llvm::Value* builtin_out = nullptr;
    if (try_emit_builtin_call(cg, e, builtin_out)) {
        return builtin_out;
    }
    auto& fns = cg.mod_functions[cg.current_mod->id];
    auto it = fns.find(e.text);
    if (it == fns.end()) {
        add_error(cg, e.line, "unknown function '" + e.text + "'");
        return nullptr;
    }
    return emit_fn_call(cg, it->second, e);
}

static llvm::Value* emit_struct_lit(Codegen& cg, const Expr& e) {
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

static llvm::Value* emit_field_access(Codegen& cg, const Expr& e) {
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
                    return cg.builder.CreateLoad(st->getElementType(static_cast<unsigned>(idx)), field_ptr, e.text);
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
            if (auto* vec_ty = llvm::dyn_cast<llvm::FixedVectorType>(base_lv.type)) {
                if (e.text.size() == 1) {
                    int idx = swizzle_index(e.text[0]);
                    if (idx >= 0 && static_cast<unsigned>(idx) < vec_ty->getNumElements()) {
                        llvm::Value* vec_val = cg.builder.CreateLoad(vec_ty, base_lv.ptr, "vec.load");
                        return vec_extract(cg, vec_val, static_cast<unsigned>(idx));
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
    base = unwrap_const(cg, base);

    if (auto* st = llvm::dyn_cast<llvm::StructType>(base->getType())) {
        if (get_handle_elem_type(cg, st)) {
            if (e.text == "index") return unpack_handle_index(cg, base);
            if (e.text == "gen")   return unpack_handle_gen(cg, base);
        }
        auto dit = cg.struct_decls.find(st->getName().str());
        int idx = (dit != cg.struct_decls.end()) ? find_field_index(*dit->second, e.text) : -1;
        if (idx >= 0) return cg.builder.CreateExtractValue(base, {static_cast<unsigned>(idx)});
    }

    if (unsigned dim = get_vec_dim(cg, base->getType())) {
        if (e.text.size() == 1) {
            int idx = swizzle_index(e.text[0]);
            if (idx >= 0 && static_cast<unsigned>(idx) < dim) {
                return vec_extract(cg, base, static_cast<unsigned>(idx));
            }
        } else if (e.text.size() >= 2 && e.text.size() <= 4) {
            bool ok = true;
            std::vector<unsigned> idxs;
            for (char c : e.text) {
                int idx = swizzle_index(c);
                if (idx < 0 || static_cast<unsigned>(idx) >= dim) { ok = false; break; }
                idxs.push_back(static_cast<unsigned>(idx));
            }
            if (ok) {
                llvm::Type* dst_vec_ty = make_vec_type(cg, static_cast<unsigned>(idxs.size()));
                llvm::Value* res = llvm::PoisonValue::get(dst_vec_ty);
                for (unsigned i = 0; i < idxs.size(); i++) {
                    res = vec_insert(cg, res, vec_extract(cg, base, idxs[i]), i);
                }
                return res;
            }
        }
    }

    add_error(cg, e.line, "cannot access field '." + e.text + "'");
    return nullptr;
}

static llvm::Value* emit_index(Codegen& cg, const Expr& e) {
    if (can_attempt_lvalue(e)) {
        size_t err_before = cg.errors->size();
        LValue lv = emit_lvalue(cg, e, false);
        if (lv.ptr) {
            return cg.builder.CreateLoad(lv.type, lv.ptr, "elem");
        }
        cg.errors->resize(err_before);
    }

    llvm::Value* idx = eval_rvalue(cg, emit_expr(cg, e.args[1]));
    if (!idx) return nullptr;
    llvm::Value* base = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!base) return nullptr;

    if (is_string_type(cg, base->getType())) {
        if (!idx->getType()->isIntegerTy(32)) {
            add_error(cg, e.args[1].line, "string index must be int");
            return nullptr;
        }
        llvm::Value* data_ptr = unpack_string_ptr(cg, base);
        llvm::Value* len_val = unpack_string_len(cg, base);
        cg.builder.CreateCall(cg.rt_index_check, {idx, len_val});
        llvm::Type* i8_ty = llvm::Type::getInt8Ty(cg.ctx);
        llvm::Value* byte_ptr = cg.builder.CreateGEP(i8_ty, data_ptr, {idx}, "str.byte.ptr");
        return cg.builder.CreateLoad(i8_ty, byte_ptr, "str.byte");
    }
    if (llvm::Type* elem_ty = get_dyn_array_elem_type(cg, base->getType())) {
        if (!idx->getType()->isIntegerTy(32)) {
            add_error(cg, e.args[1].line, "array index must be int");
            return nullptr;
        }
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
        add_error(cg, e.line, "cannot index non-array/non-string expression");
        return nullptr;
    }
    if (!idx->getType()->isIntegerTy(32)) {
        add_error(cg, e.args[1].line, "array index must be int");
        return nullptr;
    }
    llvm::Value* zero = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), 0);
    llvm::Value* tmp = cg.builder.CreateAlloca(arr_ty, nullptr, "idx.tmp");
    cg.builder.CreateStore(base, tmp);
    llvm::Value* ptr = cg.builder.CreateInBoundsGEP(arr_ty, tmp, {zero, idx});
    return cg.builder.CreateLoad(arr_ty->getElementType(), ptr, "elem");
}

static llvm::Value* emit_slice(Codegen& cg, const Expr& e) {
    llvm::Type* i8_ty = llvm::Type::getInt8Ty(cg.ctx);
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);

    llvm::Value* data_ptr = nullptr;
    llvm::Value* base_len = nullptr;
    llvm::Type* elem_ty = nullptr;
    llvm::StructType* result_ty = nullptr;

    if (can_attempt_lvalue(e.args[0]) && !(e.args[0].kind == ExprKind::Ident && e.args[0].text == FRAME_ARENA_NAME)) {
        size_t err_before = cg.errors->size();
        LValue lv = emit_lvalue(cg, e.args[0], false);
        if (lv.ptr) {
            lv = unwrap_ref_lvalue(cg, lv);
            if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(lv.type)) {
                data_ptr = cg.builder.CreateInBoundsGEP(arr_ty, lv.ptr, {zero32, zero32}, "slice.base");
                base_len = llvm::ConstantInt::get(i32_ty, arr_ty->getNumElements());
                elem_ty = arr_ty->getElementType();
                result_ty = get_dyn_array_type(cg, elem_ty);
            }
        }
        cg.errors->resize(err_before);
    }

    if (!result_ty) {
        llvm::Value* base = eval_rvalue(cg, emit_expr(cg, e.args[0]));
        if (!base) return nullptr;

        if (is_string_type(cg, base->getType())) {
            data_ptr = unpack_string_ptr(cg, base);
            base_len = unpack_string_len(cg, base);
            elem_ty = i8_ty;
            result_ty = get_string_type(cg);
        } else if (llvm::Type* dyn_elem = get_dyn_array_elem_type(cg, base->getType())) {
            data_ptr = cg.builder.CreateExtractValue(base, {0}, "arr.ptr");
            base_len = cg.builder.CreateExtractValue(base, {1}, "arr.len");
            elem_ty = dyn_elem;
            result_ty = llvm::cast<llvm::StructType>(base->getType());
        } else if (auto* arr_ty = llvm::dyn_cast<llvm::ArrayType>(base->getType())) {
            llvm::Value* tmp = create_entry_alloca(cg, arr_ty, "slice.arr");
            cg.builder.CreateStore(base, tmp);
            data_ptr = cg.builder.CreateInBoundsGEP(arr_ty, tmp, {zero32, zero32}, "slice.base");
            base_len = llvm::ConstantInt::get(i32_ty, arr_ty->getNumElements());
            elem_ty = arr_ty->getElementType();
            result_ty = get_dyn_array_type(cg, elem_ty);
        } else {
            add_error(cg, e.line, "cannot slice non-string/non-array expression");
            return nullptr;
        }
    }

    llvm::Value* start_val = zero32;
    if (e.has_slice_start) {
        start_val = eval_rvalue(cg, emit_expr(cg, e.args[1]));
        if (!start_val) return nullptr;
        if (!start_val->getType()->isIntegerTy(32)) {
            add_error(cg, e.args[1].line, "slice start index must be int");
            return nullptr;
        }
    }

    llvm::Value* end_val = base_len;
    if (e.has_slice_end) {
        size_t end_arg_idx = e.has_slice_start ? 2 : 1;
        end_val = eval_rvalue(cg, emit_expr(cg, e.args[end_arg_idx]));
        if (!end_val) return nullptr;
        if (!end_val->getType()->isIntegerTy(32)) {
            add_error(cg, e.args[end_arg_idx].line, "slice end index must be int");
            return nullptr;
        }
    }

    cg.builder.CreateCall(cg.rt_slice_check, {start_val, end_val, base_len});
    llvm::Value* sub_ptr = cg.builder.CreateGEP(elem_ty, data_ptr, {start_val}, "slice.ptr");
    llvm::Value* sub_len = cg.builder.CreateSub(end_val, start_val, "slice.len");

    llvm::Value* out = llvm::PoisonValue::get(result_ty);
    out = cg.builder.CreateInsertValue(out, sub_ptr, {0});
    return cg.builder.CreateInsertValue(out, sub_len, {1}, "slice");
}

static llvm::Value* emit_unary_minus(Codegen& cg, const Expr& e) {
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;
    if (v->getType()->isFloatTy())      return cg.builder.CreateFNeg(v);
    if (v->getType()->isIntegerTy(32))  return cg.builder.CreateNeg(v);
    if (llvm::isa<llvm::FixedVectorType>(v->getType()) && get_vec_dim(cg, v->getType()) > 0) {
        return cg.builder.CreateFNeg(v);
    }
    add_error(cg, e.line, "unary '-' only supported on int/float/vec");
    return nullptr;
}

static llvm::Value* emit_not(Codegen& cg, const Expr& e) {
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;
    if (v->getType()->isIntegerTy(1)) return cg.builder.CreateNot(v);
    add_error(cg, e.line, "unary '!' only supported on bool");
    return nullptr;
}

static llvm::Value* emit_binary(Codegen& cg, const Expr& e) {
    llvm::Value* lhs = deref_if_ref(cg, emit_expr(cg, e.args[0]));
    llvm::Value* rhs = deref_if_ref(cg, emit_expr(cg, e.args[1]));
    if (!lhs || !rhs) return nullptr;

    if ((e.op == BinOp::Eq || e.op == BinOp::NotEq) &&
        get_const_decl(cg, lhs->getType()) && get_const_decl(cg, rhs->getType())) {
        if (lhs->getType() == rhs->getType()) {
            llvm::Value* ltag = unpack_const_tag(cg, lhs);
            llvm::Value* rtag = unpack_const_tag(cg, rhs);
            return (e.op == BinOp::Eq)
                       ? cg.builder.CreateICmpEQ(ltag, rtag, "const.eq")
                       : cg.builder.CreateICmpNE(ltag, rtag, "const.ne");
        }
        add_error(cg, e.line, "cannot compare values of different consts types");
        return nullptr;
    }

    lhs = unwrap_const(cg, lhs);
    rhs = unwrap_const(cg, rhs);

    if (lhs->getType()->isIntegerTy(8) && rhs->getType()->isIntegerTy(32) &&
        e.args[1].kind == ExprKind::IntLit) {
        rhs = coerce_to_type(cg, rhs, lhs->getType(), &e.args[1]);
    } else if (rhs->getType()->isIntegerTy(8) && lhs->getType()->isIntegerTy(32) &&
               e.args[0].kind == ExprKind::IntLit) {
        lhs = coerce_to_type(cg, lhs, rhs->getType(), &e.args[0]);
    }

    bool same_ty = (lhs->getType() == rhs->getType());
    bool is_u8 = same_ty && lhs->getType()->isIntegerTy(8);
    bool is_i32 = same_ty && lhs->getType()->isIntegerTy(32);
    bool is_f32 = same_ty && lhs->getType()->isFloatTy();
    bool is_fvec = same_ty && llvm::isa<llvm::FixedVectorType>(lhs->getType()) && get_vec_dim(cg, lhs->getType()) > 0;
    bool is_str = same_ty && is_string_type(cg, lhs->getType());
    if (!same_ty && is_gpu(cg)) {
        if (auto* lvt = llvm::dyn_cast<llvm::FixedVectorType>(lhs->getType());
            lvt && lvt->getElementType()->isFloatTy() && rhs->getType()->isFloatTy()) {
            rhs = cg.builder.CreateVectorSplat(lvt->getNumElements(), rhs);
            same_ty = true;
            is_fvec = true;
        } else if (auto* rvt = llvm::dyn_cast<llvm::FixedVectorType>(rhs->getType());
                   rvt && rvt->getElementType()->isFloatTy() && lhs->getType()->isFloatTy()) {
            lhs = cg.builder.CreateVectorSplat(rvt->getNumElements(), lhs);
            same_ty = true;
            is_fvec = true;
        }
    }
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    llvm::Value* zero32 = llvm::ConstantInt::get(i32_ty, 0);

    switch (e.op) {
        case BinOp::Add:
            if (is_f32 || is_fvec) return cg.builder.CreateFAdd(lhs, rhs);
            if (is_i32 || is_u8) return cg.builder.CreateAdd(lhs, rhs);
            break;
        case BinOp::Sub:
            if (is_f32 || is_fvec) return cg.builder.CreateFSub(lhs, rhs);
            if (is_i32 || is_u8) return cg.builder.CreateSub(lhs, rhs);
            break;
        case BinOp::Mul:
            if (is_f32 || is_fvec) return cg.builder.CreateFMul(lhs, rhs);
            if (is_i32 || is_u8) return cg.builder.CreateMul(lhs, rhs);
            break;
        case BinOp::Div:
            if (is_f32 || is_fvec) return cg.builder.CreateFDiv(lhs, rhs);
            if (is_i32) return cg.builder.CreateSDiv(lhs, rhs);
            if (is_u8)  return cg.builder.CreateUDiv(lhs, rhs);
            break;
        case BinOp::Mod:
            if (is_i32) return cg.builder.CreateSRem(lhs, rhs);
            if (is_u8)  return cg.builder.CreateURem(lhs, rhs);
            break;
        case BinOp::Eq: {
            if (lhs->getType() == get_null_type(cg) && rhs->getType() == get_null_type(cg)) {
                return llvm::ConstantInt::getTrue(cg.ctx);
            }
            if (lhs->getType() == get_null_type(cg)) lhs = coerce_to_type(cg, lhs, rhs->getType(), &e.args[0]);
            if (rhs->getType() == get_null_type(cg)) rhs = coerce_to_type(cg, rhs, lhs->getType(), &e.args[1]);
            if (lhs->getType() != rhs->getType()) break;
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpOEQ(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpEQ(lhs, rhs);
            if (lhs->getType()->isPointerTy()) return cg.builder.CreateICmpEQ(lhs, rhs);
            if (is_str) {
                llvm::Value* eq = cg.builder.CreateCall(cg.rt_str_eq, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.eq.i32");
                return cg.builder.CreateICmpNE(eq, zero32, "str.eq");
            }
            if (get_handle_elem_type(cg, lhs->getType())) {
                llvm::Value* eq_idx = cg.builder.CreateICmpEQ(
                    unpack_handle_index(cg, lhs), unpack_handle_index(cg, rhs));
                llvm::Value* eq_gen = cg.builder.CreateICmpEQ(
                    unpack_handle_gen(cg, lhs), unpack_handle_gen(cg, rhs));
                return cg.builder.CreateAnd(eq_idx, eq_gen, "handle.eq");
            }
            if (get_enum_decl(cg, lhs->getType())) {
                return cg.builder.CreateICmpEQ(unpack_enum(cg, lhs), unpack_enum(cg, rhs), "enum.eq");
            }
            break;
        }
        case BinOp::NotEq: {
            if (lhs->getType() == get_null_type(cg) && rhs->getType() == get_null_type(cg)) {
                return llvm::ConstantInt::getFalse(cg.ctx);
            }
            if (lhs->getType() == get_null_type(cg)) lhs = coerce_to_type(cg, lhs, rhs->getType(), &e.args[0]);
            if (rhs->getType() == get_null_type(cg)) rhs = coerce_to_type(cg, rhs, lhs->getType(), &e.args[1]);
            if (lhs->getType() != rhs->getType()) break;
            if (lhs->getType()->isFloatTy())   return cg.builder.CreateFCmpONE(lhs, rhs);
            if (lhs->getType()->isIntegerTy()) return cg.builder.CreateICmpNE(lhs, rhs);
            if (lhs->getType()->isPointerTy()) return cg.builder.CreateICmpNE(lhs, rhs);
            if (is_str) {
                llvm::Value* eq = cg.builder.CreateCall(cg.rt_str_eq, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.eq.i32");
                return cg.builder.CreateICmpEQ(eq, zero32, "str.ne");
            }
            if (get_handle_elem_type(cg, lhs->getType())) {
                llvm::Value* ne_idx = cg.builder.CreateICmpNE(
                    unpack_handle_index(cg, lhs), unpack_handle_index(cg, rhs));
                llvm::Value* ne_gen = cg.builder.CreateICmpNE(
                    unpack_handle_gen(cg, lhs), unpack_handle_gen(cg, rhs));
                return cg.builder.CreateOr(ne_idx, ne_gen, "handle.ne");
            }
            if (get_enum_decl(cg, lhs->getType())) {
                return cg.builder.CreateICmpNE(unpack_enum(cg, lhs), unpack_enum(cg, rhs), "enum.ne");
            }
            break;
        }
        case BinOp::Lt:
            if (is_f32) return cg.builder.CreateFCmpOLT(lhs, rhs);
            if (is_i32) return cg.builder.CreateICmpSLT(lhs, rhs);
            if (is_u8)  return cg.builder.CreateICmpULT(lhs, rhs);
            if (is_str) {
                llvm::Value* cmp = cg.builder.CreateCall(cg.rt_str_cmp, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.cmp");
                return cg.builder.CreateICmpSLT(cmp, zero32, "str.lt");
            }
            break;
        case BinOp::LtEq:
            if (is_f32) return cg.builder.CreateFCmpOLE(lhs, rhs);
            if (is_i32) return cg.builder.CreateICmpSLE(lhs, rhs);
            if (is_u8)  return cg.builder.CreateICmpULE(lhs, rhs);
            if (is_str) {
                llvm::Value* cmp = cg.builder.CreateCall(cg.rt_str_cmp, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.cmp");
                return cg.builder.CreateICmpSLE(cmp, zero32, "str.le");
            }
            break;
        case BinOp::Gt:
            if (is_f32) return cg.builder.CreateFCmpOGT(lhs, rhs);
            if (is_i32) return cg.builder.CreateICmpSGT(lhs, rhs);
            if (is_u8)  return cg.builder.CreateICmpUGT(lhs, rhs);
            if (is_str) {
                llvm::Value* cmp = cg.builder.CreateCall(cg.rt_str_cmp, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.cmp");
                return cg.builder.CreateICmpSGT(cmp, zero32, "str.gt");
            }
            break;
        case BinOp::GtEq:
            if (is_f32) return cg.builder.CreateFCmpOGE(lhs, rhs);
            if (is_i32) return cg.builder.CreateICmpSGE(lhs, rhs);
            if (is_u8)  return cg.builder.CreateICmpUGE(lhs, rhs);
            if (is_str) {
                llvm::Value* cmp = cg.builder.CreateCall(cg.rt_str_cmp, {
                    unpack_string_ptr(cg, lhs), unpack_string_len(cg, lhs),
                    unpack_string_ptr(cg, rhs), unpack_string_len(cg, rhs),
                }, "str.cmp");
                return cg.builder.CreateICmpSGE(cmp, zero32, "str.ge");
            }
            break;
        case BinOp::And:
            if (same_ty && lhs->getType()->isIntegerTy(1)) return cg.builder.CreateAnd(lhs, rhs);
            break;
        case BinOp::Or:
            if (same_ty && lhs->getType()->isIntegerTy(1)) return cg.builder.CreateOr(lhs, rhs);
            break;
    }

    add_error(cg, e.line, "unsupported binary operation");
    return nullptr;
}

static llvm::Value* emit_cast(Codegen& cg, const Expr& e) {
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!dst) return nullptr;

    llvm::Type* i8_ty = llvm::Type::getInt8Ty(cg.ctx);
    llvm::StructType* dyn_u8_ty = get_dyn_array_type(cg, i8_ty);

    // Zero-copy Array<u8, N> / Array<u8> -> string cast (preserves variable storage pointer)
    if (is_string_type(cg, dst)) {
        llvm::Value* raw = emit_expr(cg, e.args[0]);
        if (!raw) return nullptr;
        llvm::Value* coerced = coerce_to_type(cg, raw, dyn_u8_ty, &e.args[0]);
        if (coerced && coerced->getType() == dyn_u8_ty) {
            return pack_string(
                cg,
                cg.builder.CreateExtractValue(coerced, {0}, "bytes.ptr"),
                cg.builder.CreateExtractValue(coerced, {1}, "bytes.len"));
        }
        llvm::Value* v = eval_rvalue(cg, raw);
        if (v->getType() == dst) return v;
        if (v->getType() == get_null_type(cg)) {
            return llvm::Constant::getNullValue(dst);
        }
        if (v->getType()->isPointerTy()) {
            llvm::Value* len = cg.builder.CreateCall(cg.rt_cstr_len, {v}, "cstr.len");
            return pack_string(cg, v, len);
        }
        add_error(cg, e.line, "cannot cast to 'string'");
        return nullptr;
    }

    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    if (!v) return nullptr;

    llvm::Type* src = v->getType();
    if (src == dst) return v;

    if (is_string_type(cg, src)) {
        if (dst->isPointerTy()) {
            return unpack_string_ptr(cg, v);
        }
        if (dst == dyn_u8_ty) {
            llvm::Value* out = llvm::PoisonValue::get(dyn_u8_ty);
            out = cg.builder.CreateInsertValue(out, unpack_string_ptr(cg, v), {0});
            return cg.builder.CreateInsertValue(out, unpack_string_len(cg, v), {1}, "str.bytes");
        }
        if (dst->isIntegerTy(1)) {
            llvm::Value* len = unpack_string_len(cg, v);
            return cg.builder.CreateICmpNE(len, llvm::ConstantInt::get(len->getType(), 0), "str.nonempty");
        }
    }

    if (get_enum_decl(cg, src)) {
        llvm::Value* tag = unpack_enum(cg, v);
        if (dst->isIntegerTy(1)) return cg.builder.CreateICmpNE(tag, llvm::ConstantInt::get(tag->getType(), 0));
        if (dst->isIntegerTy())  return cg.builder.CreateIntCast(tag, dst, !dst->isIntegerTy(8));
    }
    if (get_enum_decl(cg, dst) && src->isIntegerTy()) {
        llvm::Value* tag = cg.builder.CreateIntCast(v, llvm::Type::getInt32Ty(cg.ctx), !src->isIntegerTy(8));
        return pack_enum(cg, llvm::cast<llvm::StructType>(dst), tag);
    }

    if (dst->isIntegerTy(1)) {
        if (src->isIntegerTy()) return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(src, 0));
        if (src->isFloatTy())   return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(src, 0.0));
        if (src->isPointerTy()) return cg.builder.CreateIsNotNull(v);
        if (get_handle_elem_type(cg, src)) {
            llvm::Value* gen = unpack_handle_gen(cg, v);
            return cg.builder.CreateICmpNE(gen, llvm::ConstantInt::get(gen->getType(), 0));
        }
    }

    if (src->isIntegerTy(1) || src->isIntegerTy(8)) {
        if (dst->isIntegerTy()) return cg.builder.CreateIntCast(v, dst, false);
        if (dst->isFloatTy())   return cg.builder.CreateUIToFP(v, dst);
    }

    if (src->isIntegerTy() && dst->isIntegerTy())             return cg.builder.CreateIntCast(v, dst, true);
    if (src->isIntegerTy() && dst->isFloatTy())               return cg.builder.CreateSIToFP(v, dst);
    if (src->isFloatTy() && dst->isIntegerTy(8))              return cg.builder.CreateFPToUI(v, dst);
    if (src->isFloatTy() && dst->isIntegerTy())               return cg.builder.CreateFPToSI(v, dst);
    if (src->isFloatingPointTy() && dst->isFloatingPointTy()) return cg.builder.CreateFPCast(v, dst);
    if (src->isPointerTy() && dst->isIntegerTy())             return cg.builder.CreatePtrToInt(v, dst);
    if (src->isIntegerTy() && dst->isPointerTy())             return cg.builder.CreateIntToPtr(v, dst);
    if (src == get_null_type(cg) && dst->isPointerTy())       return llvm::Constant::getNullValue(dst);

    add_error(cg, e.line, "cannot cast to '" + e.type.name + "'");
    return nullptr;
}

static llvm::Value* emit_bitcast(Codegen& cg, const Expr& e) {
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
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

static llvm::Value* emit_len(Codegen& cg, const Expr& e) {
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e.args[0]));
    llvm::Type* dst = lower_type(cg, e.type, e.line);
    if (!v || !dst) return nullptr;
    llvm::Type* t = v->getType();

    if (is_string_type(cg, t)) {
        return unpack_string_len(cg, v);
    }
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

    add_error(cg, e.line, "len() expects a string, Array, or Pool");
    return nullptr;
}

static llvm::Value* emit_array(Codegen& cg, const Expr& e) {
    if (e.args.empty()) {
        add_error(cg, e.line, "empty array literal is not supported");
        return nullptr;
    }
    std::vector<llvm::Value*> elems;
    llvm::Type* elem_ty = nullptr;
    for (const Expr& item : e.args) {
        llvm::Value* v = eval_rvalue(cg, emit_expr(cg, item));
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

llvm::Value* emit_expr(Codegen& cg, const Expr& e) {
    switch (e.kind) {
        case ExprKind::IntLit:      return llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), std::stoi(e.text));
        case ExprKind::ByteLit:     return llvm::ConstantInt::get(llvm::Type::getInt8Ty(cg.ctx), static_cast<uint64_t>(std::stoul(e.text)));
        case ExprKind::FloatLit:    return llvm::ConstantFP::get(llvm::Type::getFloatTy(cg.ctx), std::stof(e.text));
        case ExprKind::StringLit: {
            if (is_gpu(cg)) {
                add_error(cg, e.line, "string literals are not supported in GPU shaders");
                return nullptr;
            }
            llvm::Constant* ptr = cg.builder.CreateGlobalString(llvm::StringRef(e.text.data(), e.text.size()));
            llvm::Constant* len = llvm::ConstantInt::get(llvm::Type::getInt32Ty(cg.ctx), static_cast<uint64_t>(e.text.size()));
            return llvm::ConstantStruct::get(get_string_type(cg), {ptr, len});
        }
        case ExprKind::NullLit:
            if (is_gpu(cg)) {
                add_error(cg, e.line, "'null' is not supported in GPU shaders");
                return nullptr;
            }
            return llvm::Constant::getNullValue(get_null_type(cg));
        case ExprKind::Ident:       return emit_ident(cg, e);
        case ExprKind::UnaryPlus:   return eval_rvalue(cg, emit_expr(cg, e.args[0]));
        case ExprKind::UnaryMinus:  return emit_unary_minus(cg, e);
        case ExprKind::UnaryNot:    return emit_not(cg, e);
        case ExprKind::FieldAccess: return emit_field_access(cg, e);
        case ExprKind::Index:       return emit_index(cg, e);
        case ExprKind::Slice:
            if (is_gpu(cg)) {
                add_error(cg, e.line, "slicing is not supported in GPU shaders");
                return nullptr;
            }
            return emit_slice(cg, e);
        case ExprKind::Call:        return emit_call(cg, e);
        case ExprKind::StaticCall:  return emit_static_call(cg, e);
        case ExprKind::ScopedIdent: return emit_scoped_ident(cg, e);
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
