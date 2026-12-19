#include "ast.h"
#include "codegen_cpu.h"
#include "parser.h"
#include "tokenizer.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

static bool read_file(const char* path, std::string& out) {
    std::ifstream file(path);
    if (!file.is_open()) {
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    out = ss.str();
    return true;
}

static bool link_executable(const std::string& obj_path, const std::string& out_path) {
    const char* args[] = {
        "cc",
        obj_path.c_str(),
        GFXC_RUNTIME_LIB,
        "-lX11",
        "-lepoxy",
        "-o",
        out_path.c_str(),
        nullptr
    };

    pid_t pid = fork();
    if (pid < 0) {
        std::cerr << "Link error: fork failed\n";
        return false;
    }
    if (pid == 0) {
        execvp("cc", const_cast<char* const*>(args));
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        std::cerr << "Link error: waitpid failed\n";
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int main(int argc, char** argv) {
    bool dump_tokens = false;
    bool dump_ast = false;
    bool dump_ir = false;
    bool compile_only = false;
    const char* input_path = nullptr;
    std::string out_path;

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--tokens") == 0) {
            dump_tokens = true;
        } else if (std::strcmp(argv[i], "--ast") == 0) {
            dump_ast = true;
        } else if (std::strcmp(argv[i], "--ir") == 0) {
            dump_ir = true;
        } else if (std::strcmp(argv[i], "-c") == 0) {
            compile_only = true;
        } else if (std::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else {
            input_path = argv[i];
        }
    }

    if (!input_path) {
        std::cerr << "Usage: gfxc [--tokens|--ast|--ir|-c] [-o out] <file.gfx>\n";
        return 1;
    }

    std::string source;
    if (!read_file(input_path, source)) {
        std::cerr << "Error: cannot open file '" << input_path << "'\n";
        return 1;
    }

    std::vector<Token> tokens = tokenize(source);
    if (dump_tokens) {
        for (const Token& tok : tokens) {
            std::cout << tok.line << ":" << tok.col << "\t"
                      << token_kind_name(tok.kind) << "\t"
                      << tok.text << "\n";
        }
        return 0;
    }

    Program program;
    std::vector<std::string> errors;
    if (!parse(tokens, program, errors)) {
        for (const std::string& err : errors) {
            std::cerr << "Parse error: " << err << "\n";
        }
        return 1;
    }

    if (dump_ast) {
        print_ast(program);
        return 0;
    }

    if (out_path.empty()) {
        out_path = compile_only ? "a.o" : "a.out";
    }
    std::string obj_path = dump_ir ? "" : (compile_only ? out_path : out_path + ".o");

    std::string ir;
    if (!codegen_cpu(program, ir, obj_path, errors)) {
        for (const std::string& err : errors) {
            std::cerr << "Codegen error: " << err << "\n";
        }
        return 1;
    }

    if (dump_ir) {
        std::cout << ir;
        return 0;
    }
    if (compile_only) {
        std::cout << "Emitted " << obj_path << "\n";
        return 0;
    }

    bool linked = link_executable(obj_path, out_path);
    std::remove(obj_path.c_str());
    if (!linked) {
        std::cerr << "Error: linking failed\n";
        return 1;
    }

    std::cout << "Built " << out_path << "\n";
    return 0;
}
