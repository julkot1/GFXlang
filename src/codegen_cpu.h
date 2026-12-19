#pragma once

#include "loader.h"

#include <string>
#include <vector>

bool codegen_cpu(const std::vector<LoadedModule>& modules,
                 std::string& ir_out,
                 const std::string& obj_path,
                 std::vector<std::string>& errors,
                 bool no_gfx);
