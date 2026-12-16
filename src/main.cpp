#include "ast.h"
#include "parser.h"
#include "tokenizer.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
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

int main(int argc, char** argv) {
    bool dump_tokens = false;
    const char* input_path = nullptr;

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--tokens") == 0) {
            dump_tokens = true;
        } else {
            input_path = argv[i];
        }
    }

    if (!input_path) {
        std::cerr << "Usage: gfxc [--tokens] <file.gfx>\n";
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

    print_ast(program);
    return 0;
}
