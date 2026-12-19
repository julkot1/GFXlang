#pragma once

#include "ast.h"

#include <string>
#include <unordered_map>
#include <vector>

struct LoadedModule {
    std::string id;       // "" for root executable, or module id ("io", "math", ...)
    std::string filepath;
    bool is_std = false;  // true for imported stdlib modules (provided by libgfx_std.so)
    Program ast;
    std::unordered_map<std::string, std::string> imports; // local alias -> target module id
};

bool load_modules(const std::string& entry_path,
                  const std::string& std_dir,
                  const std::string& root_mod_id,
                  std::vector<LoadedModule>& out,
                  std::vector<std::string>& errors);
