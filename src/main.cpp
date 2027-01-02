#include "ast.h"
#include "codegen.h"
#include "loader.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

enum class OutputKind {
    Executable,
    Object,
    SharedLib,
};

static bool write_file(const std::string& path, const std::string& data) {
    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }
    file << data;
    return file.good();
}

static bool write_binary_file(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }
    file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return file.good();
}

static bool run_cc(const std::vector<const char*>& args) {
    pid_t pid = fork();
    if (pid < 0) {
        std::cerr << "Link error: fork failed\n";
        return false;
    }
    if (pid == 0) {
        execvp("cc", const_cast<char* const*>(args.data()));
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        std::cerr << "Link error: waitpid failed\n";
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static bool link_executable(const std::string& obj_path, const std::string& out_path, bool link_std) {
    std::vector<const char*> args = {
        "cc",
        obj_path.c_str(),
    };
    if (link_std) {
        args.push_back(GFXC_STD_LIB);
        args.push_back("-Wl,-rpath," GFXC_STD_LIB_DIR);
    }
    args.push_back(GFXC_RUNTIME_LIB);
    args.push_back("-lX11");
    args.push_back("-lepoxy");
    args.push_back("-o");
    args.push_back(out_path.c_str());
    args.push_back(nullptr);
    return run_cc(args);
}

static bool link_shared(const std::string& obj_path, const std::string& out_path, bool link_std) {
    std::vector<const char*> args = {
        "cc",
        "-shared",
        obj_path.c_str(),
    };
    if (link_std) {
        args.push_back(GFXC_STD_LIB);
        args.push_back("-Wl,-rpath," GFXC_STD_LIB_DIR);
    }
    args.push_back("-o");
    args.push_back(out_path.c_str());
    args.push_back(nullptr);
    return run_cc(args);
}

static std::string default_output_path(OutputKind kind) {
    switch (kind) {
        case OutputKind::Executable: return "a.out";
        case OutputKind::Object:     return "a.o";
        case OutputKind::SharedLib:  return "a.so";
    }
    return "a.out";
}

int main(int argc, char** argv) {
    const char* input_path = nullptr;
    std::string out_path;
    std::string root_mod_id;
    OutputKind out_kind = OutputKind::Executable;
    bool no_gfx = false;

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (std::strcmp(argv[i], "--module") == 0 && i + 1 < argc) {
            root_mod_id = argv[++i];
        } else if (std::strcmp(argv[i], "-c") == 0) {
            out_kind = OutputKind::Object;
        } else if (std::strcmp(argv[i], "-shared") == 0) {
            out_kind = OutputKind::SharedLib;
        }
        else if (std::strcmp(argv[i], "--no-gfx") == 0) {
            no_gfx = true;
        } else if (argv[i][0] == '-') {
            std::cerr << "Unknown option: " << argv[i] << "\n";
            return 1;
        } 
        else {
            input_path = argv[i];
        }
    }

    if (!input_path) {
        std::cerr << "Usage: gfxc [-c|-shared] [--module name] [-o out] <file.gfx>\n";
        return 1;
    }
    if (out_path.empty()) {
        out_path = default_output_path(out_kind);
    }

    std::vector<LoadedModule> modules;
    std::vector<std::string> errors;
    if (!load_modules(input_path, GFXC_STD_DIR, root_mod_id, modules, errors)) {
        for (const std::string& err : errors) {
            std::cerr << "Load/Parse error: " << err << "\n";
        }
        return 1;
    }

    if (!modules.empty()) {
       // print_ast(modules.back().ast);
    }

    bool uses_std = false;
    for (const LoadedModule& m : modules) {
        if (m.is_std) {
            uses_std = true;
            break;
        }
    }

    std::string obj_path = (out_kind == OutputKind::Object) ? out_path : (out_path + ".o");
    std::string ir;
    std::vector<CompiledPipeline> pipelines;
    if (!codegen_program(modules, ir, pipelines, obj_path, errors, no_gfx)) {
        for (const std::string& err : errors) {
            std::cerr << "Codegen error: " << err << "\n";
        }
        return 1;
    }

    std::string ir_path = out_path + ".ll";
    if (!write_file(ir_path, ir)) {
        std::cerr << "Error: cannot write IR file '" << ir_path << "'\n";
        return 1;
    }

    for (const CompiledPipeline& cp : pipelines) {
        std::string prefix = out_path + "." + cp.name;
        if (!write_file(prefix + ".vert.ll", cp.vert_ll) ||
            !write_file(prefix + ".frag.ll", cp.frag_ll) ||
            !write_binary_file(prefix + ".vert.spv", cp.vert_spv) ||
            !write_binary_file(prefix + ".frag.spv", cp.frag_spv)) {
            std::cerr << "Error: cannot write shader dump files for pipeline '" << cp.name << "'\n";
            return 1;
        }
    }

    if (out_kind == OutputKind::Object) {
        std::cout << "Built " << out_path << "\n";
        return 0;
    }

    bool linked = (out_kind == OutputKind::SharedLib)
                      ? link_shared(obj_path, out_path, uses_std)
                      : link_executable(obj_path, out_path, uses_std);
    std::remove(obj_path.c_str());
    if (!linked) {
        std::cerr << "Error: linking failed\n";
        return 1;
    }

    std::cout << "Built " << out_path << "\n";
    return 0;
}
