#include "context.h"

#include <llvm/ADT/SmallVector.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Metadata.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Triple.h>

#include <cstring>

constexpr unsigned SPIRV_AS_INPUT          = 7;
constexpr unsigned SPIRV_AS_OUTPUT         = 8;
constexpr uint32_t SPIRV_DEC_BUILTIN       = 11;
constexpr uint32_t SPIRV_DEC_LOCATION      = 30;
constexpr uint32_t SPIRV_BUILTIN_POSITION  = 0;
constexpr uint32_t SPIRV_VERSION_1_0       = 0x00010000u;

static void init_spirv_target() {
    static bool initialized = false;
    if (initialized) return;
    LLVMInitializeSPIRVTargetInfo();
    LLVMInitializeSPIRVTarget();
    LLVMInitializeSPIRVTargetMC();
    LLVMInitializeSPIRVAsmPrinter();
    initialized = true;
}

static void add_spirv_decoration(llvm::LLVMContext& ctx, llvm::GlobalVariable* gv,
                                 uint32_t dec, uint32_t arg) {
    llvm::Type* i32_ty = llvm::Type::getInt32Ty(ctx);
    llvm::Metadata* pair[] = {
        llvm::ConstantAsMetadata::get(llvm::ConstantInt::get(i32_ty, dec)),
        llvm::ConstantAsMetadata::get(llvm::ConstantInt::get(i32_ty, arg)),
    };
    llvm::MDNode* entry = llvm::MDNode::get(ctx, pair);
    llvm::MDNode* list = llvm::MDNode::get(ctx, {entry});
    gv->setMetadata("spirv.Decorations", list);
}

static llvm::GlobalVariable* create_spirv_io_global(Codegen& cg, llvm::Type* ty,
                                                    unsigned addr_space,
                                                    const std::string& name,
                                                    uint32_t dec, uint32_t arg) {
    auto* gv = new llvm::GlobalVariable(
        cg.mod, ty, false, llvm::GlobalValue::ExternalLinkage, nullptr, name,
        nullptr, llvm::GlobalValue::NotThreadLocal, addr_space);
    add_spirv_decoration(cg.ctx, gv, dec, arg);
    return gv;
}

static bool emit_spirv_bytes(llvm::Module& mod, llvm::TargetMachine* tm,
                             std::vector<uint8_t>& out,
                             std::vector<std::string>& errors) {
    llvm::SmallVector<char, 0> buf;
    llvm::raw_svector_ostream os(buf);

    llvm::legacy::PassManager pass;
    if (tm->addPassesToEmitFile(pass, os, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        errors.push_back("LLVM SPIR-V TargetMachine cannot emit binary");
        return false;
    }

    pass.run(mod);

    out.assign(reinterpret_cast<const uint8_t*>(buf.begin()),
               reinterpret_cast<const uint8_t*>(buf.end()));

    // Patch SPIR-V version word (header word 1) from 1.4 to 1.0 for OpenGL 4.6 compatibility
    if (out.size() >= 8) {
        uint32_t ver = SPIRV_VERSION_1_0;
        std::memcpy(out.data() + 4, &ver, sizeof(ver));
    }
    return true;
}

static void bind_vertex_io(Codegen& cg, const PipelineDecl& pipe) {
    cg.gpu_pos_out = create_spirv_io_global(
        cg, make_vec_type(cg, 4), SPIRV_AS_OUTPUT,
        "__gfxlang_pos", SPIRV_DEC_BUILTIN, SPIRV_BUILTIN_POSITION);

    uint32_t next_in_loc = 0;
    for (const Field& f : pipe.vertex_inputs) {
        if (f.type.kind == TypeKind::Struct) {
            auto sit = cg.structs.find(f.type.name);
            auto dit = cg.struct_decls.find(f.type.name);
            if (sit == cg.structs.end() || dit == cg.struct_decls.end()) {
                add_error(cg, f.line, "unknown vertex input struct '" + f.type.name + "'");
                continue;
            }
            llvm::StructType* st = sit->second;
            const StructDecl& sdecl = *dit->second;

            llvm::Value* agg = llvm::PoisonValue::get(st);
            for (unsigned i = 0; i < sdecl.fields.size(); i++) {
                const Field& sf = sdecl.fields[i];
                llvm::Type* fty = st->getElementType(i);
                llvm::GlobalVariable* gv = create_spirv_io_global(
                    cg, fty, SPIRV_AS_INPUT,
                    "in_" + f.name + "_" + sf.name, SPIRV_DEC_LOCATION, next_in_loc++);
                llvm::Value* val = cg.builder.CreateLoad(fty, gv, sf.name);
                agg = cg.builder.CreateInsertValue(agg, val, {i});
            }

            llvm::Value* slot = cg.builder.CreateAlloca(st, nullptr, f.name);
            cg.builder.CreateStore(agg, slot);
            cg.locals[f.name] = {slot, st};
        } else {
            llvm::Type* fty = lower_type(cg, f.type, f.line);
            if (!fty) continue;
            llvm::GlobalVariable* gv = create_spirv_io_global(
                cg, fty, SPIRV_AS_INPUT,
                "in_" + f.name, SPIRV_DEC_LOCATION, next_in_loc++);
            cg.locals[f.name] = {gv, fty};
        }
    }

    uint32_t next_out_loc = 0;
    for (const Field& f : pipe.inouts) {
        llvm::Type* fty = lower_type(cg, f.type, f.line);
        if (!fty) continue;
        llvm::GlobalVariable* gv = create_spirv_io_global(
            cg, fty, SPIRV_AS_OUTPUT,
            "out_" + f.name, SPIRV_DEC_LOCATION, next_out_loc++);
        cg.locals[f.name] = {gv, fty};
    }
}

static void bind_fragment_io(Codegen& cg, const PipelineDecl& pipe) {
    uint32_t next_in_loc = 0;
    for (const Field& f : pipe.inouts) {
        llvm::Type* fty = lower_type(cg, f.type, f.line);
        if (!fty) continue;
        llvm::GlobalVariable* gv = create_spirv_io_global(
            cg, fty, SPIRV_AS_INPUT,
            "in_" + f.name, SPIRV_DEC_LOCATION, next_in_loc++);
        cg.locals[f.name] = {gv, fty};
    }

    uint32_t next_out_loc = 0;
    for (const Field& f : pipe.fragment_outputs) {
        llvm::Type* fty = lower_type(cg, f.type, f.line);
        if (!fty) continue;
        llvm::GlobalVariable* gv = create_spirv_io_global(
            cg, fty, SPIRV_AS_OUTPUT,
            "out_" + f.name, SPIRV_DEC_LOCATION, next_out_loc++);
        cg.locals[f.name] = {gv, fty};
    }
}

static bool compile_shader_stage(const std::vector<LoadedModule>& modules,
                                 const LoadedModule& owner_mod,
                                 const PipelineDecl& pipe,
                                 const FnDecl& stage_fn,
                                 CodegenTarget target,
                                 std::string& out_ll,
                                 std::vector<uint8_t>& out_spv,
                                 std::vector<std::string>& errors) {
    init_spirv_target();

    const char* triple_str = (target == CodegenTarget::GpuVertex)
                                 ? "spirv-unknown-vulkan1.3-vertex"
                                 : "spirv-unknown-vulkan1.3-pixel";
    const char* hlsl_stage = (target == CodegenTarget::GpuVertex) ? "vertex" : "pixel";

    Codegen cg(pipe.name.c_str(), target);
    cg.errors = &errors;
    cg.current_mod = &owner_mod;

    llvm::Triple triple(triple_str);
    cg.mod.setTargetTriple(triple);

    std::string lookup_err;
    const llvm::Target* llvm_target = llvm::TargetRegistry::lookupTarget(triple, lookup_err);
    if (!llvm_target) {
        errors.push_back("LLVM SPIR-V target error: " + lookup_err);
        return false;
    }

    llvm::TargetOptions opt;
    llvm::TargetMachine* tm = llvm_target->createTargetMachine(
        triple, "", "", opt, std::nullopt);
    if (!tm) {
        errors.push_back("LLVM SPIR-V error: failed to create TargetMachine");
        return false;
    }
    cg.mod.setDataLayout(tm->createDataLayout());

    // Register shared types & constants using GPU vector representation
    emit_enums(cg, modules);
    declare_consts(cg, modules);
    emit_structs(cg, modules);
    define_consts(cg, modules);
    validate_consts(cg, modules);

    // Create SPIR-V entry point: void @main()
    auto* main_ty = llvm::FunctionType::get(llvm::Type::getVoidTy(cg.ctx), false);
    llvm::Function* main_fn = llvm::Function::Create(
        main_ty, llvm::Function::ExternalLinkage, "main", cg.mod);
    main_fn->addFnAttr("hlsl.shader", hlsl_stage);

    llvm::BasicBlock* entry = llvm::BasicBlock::Create(cg.ctx, "entry", main_fn);
    cg.builder.SetInsertPoint(entry);
    cg.locals.clear();
    cg.current_mod = &owner_mod;

    if (target == CodegenTarget::GpuVertex) {
        bind_vertex_io(cg, pipe);
    } else {
        bind_fragment_io(cg, pipe);
    }

    emit_block_stmts(cg, stage_fn.body);

    if (!cg.builder.GetInsertBlock()->hasTerminator()) {
        if (target == CodegenTarget::GpuVertex) {
            add_error(cg, stage_fn.line, "vertex shader in pipeline '" + pipe.name + "' missing return vec4");
        } else {
            cg.builder.CreateRetVoid();
        }
    }

    if (!errors.empty()) {
        delete tm;
        return false;
    }

    std::string verify_err;
    llvm::raw_string_ostream verify_os(verify_err);
    if (llvm::verifyModule(cg.mod, &verify_os)) {
        errors.push_back("GPU LLVM verifyModule failed for pipeline '" + pipe.name + "':\n" + verify_err);
        delete tm;
        return false;
    }

    llvm::raw_string_ostream ir_os(out_ll);
    cg.mod.print(ir_os, nullptr);

    bool ok = emit_spirv_bytes(cg.mod, tm, out_spv, errors);
    delete tm;
    return ok;
}

bool compile_pipeline_to_spirv(const std::vector<LoadedModule>& modules,
                               const LoadedModule& owner_mod,
                               const PipelineDecl& pipe,
                               CompiledPipeline& out,
                               std::vector<std::string>& errors) {
    const FnDecl* vert_stage = nullptr;
    const FnDecl* frag_stage = nullptr;

    for (const FnDecl& fn : pipe.stages) {
        if (fn.name == STAGE_VERTEX) {
            vert_stage = &fn;
        } else if (fn.name == STAGE_FRAGMENT) {
            frag_stage = &fn;
        } else {
            errors.push_back("line " + std::to_string(fn.line) +
                             ": unknown shader stage '" + fn.name + "' in pipeline '" + pipe.name + "'");
            return false;
        }
    }

    if (!vert_stage) {
        errors.push_back("line " + std::to_string(pipe.line) +
                         ": pipeline '" + pipe.name + "' missing 'fn vertex'");
        return false;
    }
    if (!frag_stage) {
        errors.push_back("line " + std::to_string(pipe.line) +
                         ": pipeline '" + pipe.name + "' missing 'fn fragment'");
        return false;
    }

    out.name = pipe.name;
    if (!compile_shader_stage(modules, owner_mod, pipe, *vert_stage,
                              CodegenTarget::GpuVertex, out.vert_ll, out.vert_spv, errors)) {
        return false;
    }
    if (!compile_shader_stage(modules, owner_mod, pipe, *frag_stage,
                              CodegenTarget::GpuFragment, out.frag_ll, out.frag_spv, errors)) {
        return false;
    }
    return true;
}
