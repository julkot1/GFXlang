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
    const char* input_path = nullptr;
    std::string out_path = "a.out";

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else {
            input_path = argv[i];
        }
    }

    if (!input_path) {
        std::cerr << "Usage: gfxc [-o out] <file.gfx>\n";
        return 1;
    }

    std::string source;
    if (!read_file(input_path, source)) {
        std::cerr << "Error: cannot open file '" << input_path << "'\n";
        return 1;
    }

    std::vector<Token> tokens = tokenize(source);

    Program program;
    std::vector<std::string> errors;
    if (!parse(tokens, program, errors)) {
        for (const std::string& err : errors) {
            std::cerr << "Parse error: " << err << "\n";
        }
        return 1;
    }
    print_ast(program);

    std::string obj_path = out_path + ".o";
    std::string ir;
    if (!codegen_cpu(program, ir, obj_path, errors)) {
        for (const std::string& err : errors) {
            std::cerr << "Codegen error: " << err << "\n";
        }
        return 1;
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
