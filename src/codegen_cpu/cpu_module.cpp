#include "cpu_context.h"

#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>

static std::string mangle_fn_name(const std::string& name, bool no_gfx) {
    if (name == INIT_FUNC_NAME_CODE) return no_gfx ? "main" : INIT_FUNC_NAME;
    if (name == LOOP_FUNC_NAME_CODE) return LOOP_FUNC_NAME;
    return name;
}

static void emit_enums(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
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

static void declare_consts(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const ConstDecl& c : m.ast.consts) {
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

static void emit_structs(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const StructDecl& st : m.ast.structs) {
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
            for (const Field& f : st.fields) {
                llvm::Type* ft = lower_type(cg, f.type, f.line);
                if (!ft) return;
                field_types.push_back(ft);
            }
            sit->second->setBody(field_types, false);
        }
    }
}

static void define_consts(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);
    for (const LoadedModule& m : modules) {
        for (const ConstDecl& c : m.ast.consts) {
            auto cit = cg.consts.find(c.name);
            if (cit == cg.consts.end() || cg.const_decls[c.name] != &c) continue;
            llvm::Type* val_ty = lower_type(cg, c.type, c.line);
            if (!val_ty) continue;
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

static void validate_consts(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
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

static void emit_functions(CpuCodegen& cg, const std::vector<LoadedModule>& modules) {
    for (const LoadedModule& m : modules) {
        for (const FnDecl& fn : m.ast.functions) {
            llvm::Type* ret_ty = fn.has_return_type
                                     ? lower_type(cg, fn.return_type, fn.line)
                                     : llvm::Type::getVoidTy(cg.ctx);
            if (!ret_ty) continue;

            std::vector<llvm::Type*> param_types;
            bool bad_extern_abi = false;
            if (fn.is_extenrnal && is_string_type(cg, ret_ty)) {
                add_error(cg, fn.line, "extern fn '" + fn.name +
                          "' cannot return fat-slice 'string' in C ABI; use 'cstring'");
                bad_extern_abi = true;
            }
            for (const Field& p : fn.params) {
                llvm::Type* pt = lower_type(cg, p.type, p.line);
                if (!pt) return;
                if (fn.is_extenrnal && is_string_type(cg, pt)) {
                    add_error(cg, p.line, "extern fn '" + fn.name + "' parameter '" + p.name +
                              "' cannot use fat-slice 'string' in C ABI; use 'cstring'");
                    bad_extern_abi = true;
                }
                param_types.push_back(pt);
            }
            if (bad_extern_abi) continue;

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

    validate_consts(cg, modules);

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
    declare_print_runtime(cg);
    declare_string_runtime(cg);
    if (!cg.no_gfx) {
        declare_gfx_runtime(cg);
    }
    emit_enums(cg, modules);
    declare_consts(cg, modules);
    emit_structs(cg, modules);
    define_consts(cg, modules);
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
