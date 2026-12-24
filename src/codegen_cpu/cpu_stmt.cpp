#include "cpu_context.h"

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

static void emit_draw(CpuCodegen& cg, const Stmt& st) {
    if (st.args.empty()) {
        add_error(cg, st.line, "draw " + st.name + " expects at least 1 buffer argument");
        return;
    }
    llvm::Value* pipe_name = cg.builder.CreateGlobalString(st.name);
    llvm::Value* mesh = deref_if_ref(cg, emit_expr(cg, st.args[0]));
    if (mesh) cg.builder.CreateCall(cg.rt_draw, {pipe_name, mesh});
}

llvm::Value* emit_cond_i1(CpuCodegen& cg, const Expr& e) {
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
    add_error(cg, e.line, "if condition must be bool, int, float, or Handle<T>");
    return nullptr;
}

void emit_block_stmts(CpuCodegen& cg, const std::vector<Stmt>& body) {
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

void emit_stmt(CpuCodegen& cg, const Stmt& st) {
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
    }
}
