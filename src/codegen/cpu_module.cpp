#include "context.h"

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

static void emit_globals(Codegen& cg, const std::vector<LoadedModule>& modules) {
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

static void compile_all_pipelines(Codegen& cg, const std::vector<LoadedModule>& modules,
                                  std::vector<CompiledPipeline>& out) {
    if (cg.no_gfx) return;
    for (const LoadedModule& m : modules) {
        if (m.is_std) continue;
        for (const PipelineDecl& pipe : m.ast.pipelines) {
            CompiledPipeline cp;
            if (compile_pipeline_to_spirv(modules, m, pipe, cp, *cg.errors)) {
                out.push_back(std::move(cp));
            }
        }
    }
}

static void emit_pipeline_registrations(Codegen& cg,
                                        const std::vector<CompiledPipeline>& pipelines) {
    if (pipelines.empty() || !cg.rt_register_pipeline) return;
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(cg.ctx);

    for (const CompiledPipeline& cp : pipelines) {
        llvm::Constant* vert_data = llvm::ConstantDataArray::get(
            cg.ctx, llvm::ArrayRef<uint8_t>(cp.vert_spv));
        auto* vert_gv = new llvm::GlobalVariable(
            cg.mod, vert_data->getType(), true,
            llvm::GlobalValue::PrivateLinkage, vert_data, "__spv_" + cp.name + "_vert");

        llvm::Constant* frag_data = llvm::ConstantDataArray::get(
            cg.ctx, llvm::ArrayRef<uint8_t>(cp.frag_spv));
        auto* frag_gv = new llvm::GlobalVariable(
            cg.mod, frag_data->getType(), true,
            llvm::GlobalValue::PrivateLinkage, frag_data, "__spv_" + cp.name + "_frag");

        llvm::Value* name_ptr = cg.builder.CreateGlobalString(cp.name);
        llvm::Value* vert_len = llvm::ConstantInt::get(i32_ty, static_cast<uint64_t>(cp.vert_spv.size()));
        llvm::Value* frag_len = llvm::ConstantInt::get(i32_ty, static_cast<uint64_t>(cp.frag_spv.size()));

        cg.builder.CreateCall(cg.rt_register_pipeline, {
            name_ptr, vert_gv, vert_len, frag_gv, frag_len
        });
    }
}

static void emit_functions(Codegen& cg, const std::vector<LoadedModule>& modules,
                           const std::vector<CompiledPipeline>& pipelines) {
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

            // Register compiled SPIR-V pipelines at the start of __gfxlang_init
            if (!cg.no_gfx && m.id.empty() && fn.name == INIT_FUNC_NAME_CODE) {
                emit_pipeline_registrations(cg, pipelines);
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

static llvm::TargetMachine* setup_native_target(Codegen& cg) {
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

bool codegen_program(const std::vector<LoadedModule>& modules,
                     std::string& ir_out,
                     std::vector<CompiledPipeline>& pipelines_out,
                     const std::string& obj_path,
                     std::vector<std::string>& errors,
                     bool no_gfx) {
    Codegen cg("gfxlang_cpu", CodegenTarget::Cpu);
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

    pipelines_out.clear();
    compile_all_pipelines(cg, modules, pipelines_out);

    emit_functions(cg, modules, pipelines_out);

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
