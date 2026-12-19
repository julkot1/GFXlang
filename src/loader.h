#pragma once

#include "ast.h"

#include <string>
#include <unordered_map>
#include <vector>

struct LoadedModule {
    std::string id;       // "" for root module, unique id ("io", "local", ...) for imports
    std::string filepath;
    Program ast;
    std::unordered_map<std::string, std::string> imports; // local alias -> target module id
};

bool load_modules(const std::string& entry_path,
                  const std::string& std_dir,
                  std::vector<LoadedModule>& out,
                  std::vector<std::string>& errors);
