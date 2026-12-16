#include "tokenizer.h"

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
    if (argc < 2) {
        std::cerr << "Usage: gfxc <file.gfx>\n";
        return 1;
    }

    std::string source;
    if (!read_file(argv[1], source)) {
        std::cerr << "Error: cannot open file '" << argv[1] << "'\n";
        return 1;
    }

    std::vector<Token> tokens = tokenize(source);
    for (const Token& tok : tokens) {
        std::cout << tok.line << ":" << tok.col << "\t"
                  << token_kind_name(tok.kind) << "\t"
                  << tok.text << "\n";
    }

    return 0;
}
