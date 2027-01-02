#include "context.h"

static void emit_return(Codegen& cg, const Stmt& st) {
    if (cg.target == CodegenTarget::GpuVertex) {
        if (!st.has_expr) {
            add_error(cg, st.line, "vertex shader must return vec4");
            return;
        }
        llvm::Type* vec4_ty = make_vec_type(cg, 4);
        llvm::Value* v = emit_expr_for_type(cg, st.expr, vec4_ty);
        if (!v) return;
        if (v->getType() != vec4_ty) {
            add_error(cg, st.line, "vertex shader return value must be vec4");
            return;
        }
        cg.builder.CreateStore(v, cg.gpu_pos_out);
        cg.builder.CreateRetVoid();
        return;
    }
    if (cg.target == CodegenTarget::GpuFragment) {
        if (st.has_expr) {
            add_error(cg, st.line, "fragment shader cannot return a value");
            return;
        }
        cg.builder.CreateRetVoid();
        return;
    }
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

static void emit_let(Codegen& cg, const Stmt& st) {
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

static void emit_assign(Codegen& cg, const Stmt& st) {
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
        cg.builder.CreateStore(rhs, unpack_ref(cg, ref_val));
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

static void emit_lvalue_assign(Codegen& cg, const Stmt& st) {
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

static void emit_draw(Codegen& cg, const Stmt& st) {
    if (is_gpu(cg) || cg.no_gfx) {
        add_error(cg, st.line, "draw is not available in this mode");
        return;
    }
    if (st.args.empty()) {
        add_error(cg, st.line, "draw " + st.name + " expects at least 1 buffer argument");
        return;
    }
    llvm::Value* pipe_name = cg.builder.CreateGlobalString(st.name);
    llvm::Value* mesh = eval_rvalue(cg, emit_expr(cg, st.args[0]));
    if (mesh) cg.builder.CreateCall(cg.rt_draw, {pipe_name, mesh});
}

llvm::Value* emit_cond_i1(Codegen& cg, const Expr& e) {
    llvm::Value* v = eval_rvalue(cg, emit_expr(cg, e));
    if (!v) return nullptr;
    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy(1)) return v;
    if (ty->isIntegerTy())  return cg.builder.CreateICmpNE(v, llvm::ConstantInt::get(ty, 0), "cond");
    if (ty->isFloatTy())    return cg.builder.CreateFCmpONE(v, llvm::ConstantFP::get(ty, 0.0), "cond");
    if (ty->isPointerTy())  return cg.builder.CreateIsNotNull(v, "cond");
    if (get_handle_elem_type(cg, ty)) {
        llvm::Value* gen = unpack_handle_gen(cg, v);
        return cg.builder.CreateICmpNE(gen, llvm::ConstantInt::get(gen->getType(), 0), "cond");
    }
    add_error(cg, e.line, "if condition must be bool, int, u8, float, cstring, or Handle<T>");
    return nullptr;
}

void emit_block_stmts(Codegen& cg, const std::vector<Stmt>& body) {
    for (const Stmt& s : body) {
        if (cg.builder.GetInsertBlock()->hasTerminator()) break;
        emit_stmt(cg, s);
    }
}

static void emit_if(Codegen& cg, const Stmt& st) {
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

static void emit_for(Codegen& cg, const Stmt& st) {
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
static llvm::Value* extract_switch_key(Codegen& cg, llvm::Value* v) {
    llvm::Type* ty = v->getType();
    if (ty->isIntegerTy())         return v;
    if (get_enum_decl(cg, ty))     return unpack_enum(cg, v);
    if (get_const_decl(cg, ty))    return unpack_const_tag(cg, v);
    return nullptr;
}

static bool is_wildcard_case(const Expr& e) {
    return e.kind == ExprKind::Ident && e.text == "_";
}

static void emit_switch(Codegen& cg, const Stmt& st) {
    llvm::Value* subj = deref_if_ref(cg, emit_expr(cg, st.expr));
    if (!subj) return;

    llvm::Type* subj_ty = subj->getType();
    llvm::Value* subj_key = extract_switch_key(cg, subj);
    if (!subj_key) {
        add_error(cg, st.line, "switch expression must be int, u8, bool, enum, or consts");
        return;
    }

    llvm::Function* fn = cg.builder.GetInsertBlock()->getParent();
    llvm::BasicBlock* entry_bb = cg.builder.GetInsertBlock();
    llvm::BasicBlock* merge_bb = llvm::BasicBlock::Create(cg.ctx, "switch.end");
    llvm::BasicBlock* default_bb = nullptr;

    struct PendingCase {
        llvm::ConstantInt* key;
        llvm::BasicBlock* bb;
        const SwitchCase* ast;
    };
    std::vector<PendingCase> cases;
    const SwitchCase* default_ast = nullptr;
    std::unordered_set<int64_t> seen_keys;

    // 1. Validate case values in the current block before creating the SwitchInst
    for (const SwitchCase& sc : st.switch_cases) {
        if (is_wildcard_case(sc.cond_value)) {
            if (default_bb) {
                add_error(cg, sc.cond_value.line, "duplicate '_' default case in switch");
                delete merge_bb;
                return;
            }
            default_bb = llvm::BasicBlock::Create(cg.ctx, "switch.default");
            default_ast = &sc;
            continue;
        }

        llvm::Value* cv = deref_if_ref(cg, emit_expr(cg, sc.cond_value));
        if (!cv) { delete merge_bb; delete default_bb; return; }
        cv = coerce_to_type(cg, cv, subj_ty, &sc.cond_value);
        if (cv->getType() != subj_ty) {
            add_error(cg, sc.cond_value.line, "switch case type mismatch");
            delete merge_bb; delete default_bb;
            return;
        }


        llvm::Value* key_val = extract_switch_key(cg, cv);
        auto* ci = llvm::dyn_cast_or_null<llvm::ConstantInt>(key_val);
        if (!ci) {
            add_error(cg, sc.cond_value.line, "switch case value must be a compile-time constant");
            delete merge_bb; delete default_bb;
            return;
        }

        int64_t raw = ci->getSExtValue();
        if (!seen_keys.insert(raw).second) {
            add_error(cg, sc.cond_value.line, "duplicate case value in switch");
            delete merge_bb; delete default_bb;
            return;
        }

        cases.push_back({ci, llvm::BasicBlock::Create(cg.ctx, "switch.case"), &sc});
    }

    // 2. Emit SwitchInst in entry_bb
    cg.builder.SetInsertPoint(entry_bb);
    llvm::BasicBlock* fallback_bb = default_bb ? default_bb : merge_bb;
    llvm::SwitchInst* sw = cg.builder.CreateSwitch(subj_key, fallback_bb, static_cast<unsigned>(cases.size()));

    // 3. Emit each arm body
    auto emit_arm = [&](llvm::BasicBlock* bb, const std::vector<Stmt>& body) {
        bb->insertInto(fn);
        cg.builder.SetInsertPoint(bb);
        auto saved_locals = cg.locals;
        emit_block_stmts(cg, body);
        cg.locals = saved_locals;
        if (!cg.builder.GetInsertBlock()->hasTerminator()) {
            cg.builder.CreateBr(merge_bb);
        }
    };

    for (const PendingCase& pc : cases) {
        sw->addCase(pc.key, pc.bb);
        emit_arm(pc.bb, pc.ast->body);
    }

    if (default_bb) {
        emit_arm(default_bb, default_ast->body);
    }

    // 4. Attach or clean up merge_bb
    if (!merge_bb->use_empty()) {
        merge_bb->insertInto(fn);
        cg.builder.SetInsertPoint(merge_bb);
    } else {
        delete merge_bb;
	}
}
void emit_stmt(Codegen& cg, const Stmt& st) {
    switch (st.kind) {
        case StmtKind::Return:       emit_return(cg, st); break;
        case StmtKind::Let:          emit_let(cg, st); break;
        case StmtKind::Assign:       emit_assign(cg, st); break;
        case StmtKind::LValueAssign: emit_lvalue_assign(cg, st); break;
        case StmtKind::Draw:         emit_draw(cg, st); break;
        case StmtKind::Expr:         if (st.has_expr) emit_expr(cg, st.expr); break;
        case StmtKind::If:           emit_if(cg, st); break;
        case StmtKind::Else:         break;
        case StmtKind::For:          emit_for(cg, st); break;
        case StmtKind::Switch:       emit_switch(cg, st); break;
    }
}
